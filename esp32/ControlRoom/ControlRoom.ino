#include <Arduino.h>
#include <Preferences.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <inttypes.h>
#include "protocol.h"
#include "panel.h"

struct Feed {
    PositionBatch positions;
    struct { Position position; int x, y; } mapped[SITE_TRACK_COUNT];
    int mappedCount;
    Status status;
    Ranges ranges;
    RoomEcho roomEcho;
    bool havePosition, haveStatus, haveRanges, fromMulti;
    bool haveFix, startLeft;
    Position lastFix;               // STM32 millimetres for USB diagnostics
    int64_t lastFixReceived;
    int64_t positionReceived, statusReceived, rangesReceived, roomEchoReceived; // ESP uptime in microseconds
};

static QueueHandle_t newest;
static bool panelAvailable, panelStarted;
static Preferences panelPreferences;
static bool panelPreferencesAvailable, retainedHoldMap;
static constexpr char holdMapKey[] = "hold-v6-room";
enum class DisplayMode { Auto, Hold, Live };
static DisplayMode mode = DisplayMode::Hold;
static bool followFirstFix = true;
static bool redrawHold;
static bool cleanRequested;
static const char *const modeNames[] = {"AUTO", "HOLD", "LIVE"};
static constexpr int64_t staleUs = 2500000; // 5 missed 500 ms heartbeats
static constexpr int64_t refreshIntervalUs = 180000000;
static constexpr int64_t liveIntervalUs = 1000000;

static void formatCm(int mm, char (&text)[8]) {
    const int magnitude = abs(mm);
    snprintf(text, sizeof(text), "%s%d.%d", mm < 0 ? "-" : "", magnitude / 10, magnitude % 10);
}

static bool acceptPositions(Feed &feed, const PositionBatch &batch, bool multi, int64_t now) {
    const uint32_t step = batch.sequence - feed.positions.sequence;
    const bool stale = now - feed.positionReceived >= staleUs;
    if (!multi && feed.fromMulti && !stale) return false;
    const bool newSession = stale && (step != 0 || batch.sampledAt != feed.positions.sampledAt);
    if (feed.havePosition && !newSession && !(multi && !feed.fromMulti && !step) &&
        (!step || step >= 0x80000000UL)) return false;

    if (!feed.havePosition) Serial.println("UART: first STM32 position frame.");
    feed.havePosition = true;
    feed.fromMulti = multi;
    feed.positions = batch;
    feed.positionReceived = now;
    feed.mappedCount = 0;
    bool atStart = false;
    for (int i = 0; i < batch.count; ++i) {
        const Position &p = batch.points[i];
        int x, y;
        if (!locate(p, x, y)) continue;
        feed.mapped[feed.mappedCount++] = {p, x, y};
        const int dx = p.x - SITE_START_X_MM, dy = p.y - SITE_START_Y_MM;
        if (dx * dx + dy * dy <= SITE_START_RADIUS_MM * SITE_START_RADIUS_MM) atStart = true;
    }
    if (feed.mappedCount) {
        feed.haveFix = true;
        feed.lastFix = feed.mapped[0].position;
        feed.lastFixReceived = now;
        if (!atStart) feed.startLeft = true;
    }
    return true;
}

static void readLink(void *) {
    Feed feed = {};
    char line[96];
    size_t used = 0;
    bool discard = false;
    for (;;) {
        while (Serial2.available()) {
            const int ch = Serial2.read();
            if (ch < 0) break;
            if (ch == '\r' || ch == '\n') {
                if (used && !discard) {
                    line[used] = 0;
                    const int64_t now = esp_timer_get_time();
                    PositionBatch batch = {};
                    Position single;
                    if (line[0] == 'M' && parsePositions(line, batch)) {
                        if (acceptPositions(feed, batch, true, now)) xQueueOverwrite(newest, &feed);
                    } else if (line[0] == 'P' && parsePosition(line, single)) {
                        batch.sequence = single.sequence;
                        batch.sampledAt = single.sampledAt;
                        if (single.valid) batch.points[batch.count++] = single;
                        if (acceptPositions(feed, batch, false, now)) xQueueOverwrite(newest, &feed);
                    } else if (line[0] == 'S' && parseStatus(line, feed.status)) {
                        if (!feed.haveStatus) Serial.println("UART: first valid STM32 status frame.");
                        feed.haveStatus = true;
                        feed.statusReceived = now;
                        xQueueOverwrite(newest, &feed);
                    } else if (line[0] == 'R' && parseRanges(line, feed.ranges)) {
                        feed.haveRanges = true;
                        feed.rangesReceived = now;
                        xQueueOverwrite(newest, &feed);
                    } else if (line[0] == 'D' && parseRoomEcho(line, feed.roomEcho)) {
                        feed.roomEchoReceived = now;
                        if (feed.roomEcho.hitMm) feed.startLeft = true;
                        xQueueOverwrite(newest, &feed);
                    }
                }
                used = 0;
                discard = false;
            } else if (ch < 32 || ch > 126 || used + 1 >= sizeof(line)) {
                discard = true;
            } else if (!discard) {
                line[used++] = static_cast<char>(ch);
            }
        }
        vTaskDelay(1);
    }
}

static bool invalidateRetainedMap() {
    if (!retainedHoldMap) return true;
    if (!panelPreferences.putBool(holdMapKey, false)) {
        Serial.println("EPD: could not clear retained map marker; redraw canceled.");
        return false;
    }
    retainedHoldMap = false;
    return true;
}

static void updateDisplay() {
    static Screen previous;
    static bool displayed;
    static int64_t nextFixedAt, nextLiveAt, retryAfter;
    const int64_t now = esp_timer_get_time();
    if (now < retryAfter) return;
    Feed feed = {};
    xQueuePeek(newest, &feed, 0);
    Screen screen = {};
    screen.showStart = !feed.startLeft;
    const bool fresh = feed.havePosition && now - feed.positionReceived < staleUs;
    const int mappedCount = fresh ? feed.mappedCount : 0;
    const bool freshRoomEcho = feed.roomEcho.signal[0] && now - feed.roomEchoReceived < staleUs;
    const int roomHit = freshRoomEcho ? feed.roomEcho.hitMm : 0;
    if (followFirstFix && (feed.haveFix || roomHit)) {
        if (!invalidateRetainedMap()) {
            retryAfter = now + refreshIntervalUs;
            return;
        }
        mode = DisplayMode::Live;
        followFirstFix = false;
        Serial.println("EPD: tracking the first STM32 detection.");
    }
    const bool fixed = mode != DisplayMode::Live;
    const bool automatic = mode == DisplayMode::Auto;
    if (!cleanRequested && ((mode == DisplayMode::Hold && retainedHoldMap) ||
        (fixed && now < nextFixedAt) || (!fixed && now < nextLiveAt))) return;
    screen.roomHitMm = fixed ? 0 : roomHit;
    if (fixed) {
        strcpy(screen.location, "CONTROL ROOM");
    } else if (mappedCount) {
        screen.markerCount = mappedCount;
        for (int i = 0; i < mappedCount; ++i) {
            const auto &mapped = feed.mapped[i];
            Marker &marker = screen.markers[i];
            marker.x = mapped.x;
            marker.y = mapped.y;
            marker.corridor = mapped.position.corridor;
            char x[8], y[8];
            formatCm(mapped.position.x, x);
            formatCm(mapped.position.y, y);
            snprintf(marker.coordinates, sizeof(marker.coordinates), "S%d X %s Y %s cm", marker.corridor, x, y);
            if (mappedCount == 1) {
                snprintf(screen.location, sizeof(screen.location), "POSITION  S%d   X %s cm   Y %s cm",
                         marker.corridor, x, y);
            }
        }
        if (mappedCount > 1) snprintf(screen.location, sizeof(screen.location), "%d POSITIONS", mappedCount);
    } else if (roomHit) {
        int xMm, yMm;
        char x[8], y[8];
        roomObstaclePosition(roomHit, xMm, yMm);
        formatCm(xMm, x);
        formatCm(yMm, y);
        snprintf(screen.location, sizeof(screen.location), "S5 OBSTACLE   X %s cm   Y %s cm", x, y);
    } else if (fresh && feed.positions.count) {
        strcpy(screen.location, "CHECK MAP   POSITION OUTSIDE ROUTE");
    } else if (feed.haveFix) {
        // Hide the current-position dot as soon as the feed loses its fix.
        char x[8], y[8];
        formatCm(feed.lastFix.x, x);
        formatCm(feed.lastFix.y, y);
        snprintf(screen.location, sizeof(screen.location), "NO FIX   LAST S%d   X %s cm   Y %s cm",
                 feed.lastFix.corridor, x, y);
    } else {
        strcpy(screen.location, "POSITION UNKNOWN   NO FIX");
    }
    if (fixed) {
        strcpy(screen.state, automatic ? "MAP AUTO" : "MAP LOCKED");
    } else {
        const bool freshStatus = feed.haveStatus && now - feed.statusReceived < staleUs;
        const char *room = "UNSET";
        if (roomHit) room = "HIT";
        else if (freshStatus && !strcmp(feed.status.door, "OPEN")) room = "CLEAR";
        else if (freshRoomEcho && !strcmp(feed.roomEcho.signal, "NO_RISE")) room = "NO ECHO";
        snprintf(screen.state, sizeof(screen.state), "COUNT %d  ALARM %s  S5 %s  CMD %s",
                 mappedCount + (roomHit != 0), freshStatus ? feed.status.alarm : "UNKNOWN",
                 room, freshStatus ? feed.status.command : "-");
    }
    if (displayed && !cleanRequested && !automatic && !redrawHold && !memcmp(&screen, &previous, sizeof(screen))) return;
    if (!panelStarted) {
        panelStarted = startPanel();
        if (!panelStarted) {
            panelAvailable = false;
            Serial.println("Display buffer allocation failed.");
            Serial2.print("ERROR\r\n");
            return;
        }
    }
    const PanelUpdate result = drawScreen(screen, cleanRequested);
    if (result == PanelUpdate::Cleared) {
        // The glass is white. Fetch the freshest STM32 frame before drawing the map.
        cleanRequested = false;
        displayed = false;
        nextFixedAt = nextLiveAt = 0;
        return;
    }
    if (result == PanelUpdate::Failed) {
        retryAfter = esp_timer_get_time() + refreshIntervalUs;
        Serial.println("EPD: refresh unconfirmed; check power jumper P3 on ESP32-L. Retry in 180 s or restart.");
        Serial2.print("ERROR\r\n");
        displayed = false;
        return;
    }
    const int64_t finished = esp_timer_get_time();
    if (fixed) {
        nextFixedAt = finished + refreshIntervalUs;
    } else {
        // The refresh already consumed this interval on the full waveform.
        nextLiveAt = now + liveIntervalUs;
        nextFixedAt = 0; // H may replace a live frame with the fixed map immediately.
    }
    if (!displayed) Serial2.print("READY\r\n");
    displayed = true;
    redrawHold = false;
    Serial.printf("EPD: shown %s | %s | start=%d\n", screen.location, screen.state, screen.showStart);
    if (automatic) Serial.println("EPD: map auto; panel asleep. Next refresh in 180 s. USB A=auto, H=hold, U=live.");
    if (mode == DisplayMode::Hold) {
        if (panelPreferencesAvailable && screen.showStart) {
            retainedHoldMap = panelPreferences.putBool(holdMapKey, true) != 0;
            if (!retainedHoldMap) Serial.println("EPD: could not save retained map marker.");
        }
        Serial.println("EPD: map locked; panel asleep. USB H=redraw after cooldown, A=auto, U=live.");
    }
    previous = screen;
}

void setup() {
    Serial.begin(115200);
    Serial2.setRxBufferSize(2048);
    // ESP32-L header P6: pin 9 (SDA/GPIO21) is RX; pin 10 (SCL/GPIO22) is TX.
    Serial2.begin(115200, SERIAL_8N1, 21, 22);
    newest = xQueueCreate(1, sizeof(Feed));
    if (!newest || xTaskCreate(readLink, "STM32 RX", 4096, nullptr, 2, nullptr) != pdPASS) {
        Serial.println("UART task allocation failed.");
        Serial2.print("ERROR\r\n");
        return;
    }
    panelAvailable = true;
    panelPreferencesAvailable = panelPreferences.begin("epaper", false);
    if (!panelPreferencesAvailable) {
        Serial.println("EPD: retained map storage unavailable.");
    } else if (panelPreferences.getBool(holdMapKey, false)) {
        retainedHoldMap = true;
        Serial.println("EPD: retaining fixed map until a position arrives. USB H=lock, A=auto, U=live.");
        Serial2.print("READY\r\n");
    }
}

static void printPositionDiagnostic() {
    Feed f = {};
    xQueuePeek(newest, &f, 0);
    const int64_t now = esp_timer_get_time();
    if (f.haveRanges && now - f.rangesReceived < staleUs) {
        Serial.printf("RAW mm S1=%d S2=%d S3=%d S4=%d S5=%d\n",
                      f.ranges.mm[0], f.ranges.mm[1], f.ranges.mm[2], f.ranges.mm[3], f.ranges.mm[4]);
    } else {
        Serial.println("RAW unavailable");
    }
    if (f.roomEcho.signal[0] && now - f.roomEchoReceived < staleUs) {
        Serial.printf("S5 ECHO=%s hit_mm=%d\n", f.roomEcho.signal, f.roomEcho.hitMm);
        if (f.roomEcho.hitMm) {
            int xMm, yMm;
            char x[8], y[8];
            roomObstaclePosition(f.roomEcho.hitMm, xMm, yMm);
            formatCm(xMm, x);
            formatCm(yMm, y);
            Serial.printf("S5 OBSTACLE x_cm=%s y_cm=%s\n", x, y);
        }
    }
    if (f.haveStatus && now - f.statusReceived < staleUs) {
        Serial.printf("STATUS command=%s alarm=%s door=%s\n", f.status.command, f.status.alarm, f.status.door);
    }
    if (!f.havePosition) {
        Serial.println("UART position=NONE last_fix=NONE");
        return;
    }
    const int64_t ageUs = now - f.positionReceived;
    char x[8], y[8];
    char last[88] = "NONE";
    if (f.haveFix) {
        formatCm(f.lastFix.x, x);
        formatCm(f.lastFix.y, y);
        snprintf(last, sizeof(last), "S%d x_cm=%s y_cm=%s age_ms=%" PRId64,
                 f.lastFix.corridor, x, y,
                 (now - f.lastFixReceived) / 1000);
    }
    Serial.printf("UART seq=%" PRIu32 " targets=%d mapped=%d age_ms=%" PRId64 " current=%d start=%d last_fix=%s\n",
                  f.positions.sequence, f.positions.count, f.mappedCount, ageUs / 1000,
                  ageUs < staleUs ? f.mappedCount : 0, !f.startLeft, last);
    if (ageUs < staleUs) {
        for (int i = 0; i < f.mappedCount; ++i) {
            const Position &p = f.mapped[i].position;
            formatCm(p.x, x);
            formatCm(p.y, y);
            Serial.printf("POSITION S%d x_cm=%s y_cm=%s\n", p.corridor, x, y);
        }
    }
}

void loop() {
    while (Serial.available()) {
        const int key = tolower(Serial.read());
        if (key == 'c' && invalidateRetainedMap()) {
            cleanRequested = true;
            Serial.println("EPD: clean and redraw requested; keeping tracking mode.");
        }
        if (key == 'a' || key == 'u' || key == 'h') {
            if (!invalidateRetainedMap()) continue;
            followFirstFix = false;
        }
        if (key == 'a') { mode = DisplayMode::Auto; redrawHold = false; }
        if (key == 'u') { mode = DisplayMode::Live; redrawHold = false; }
        if (key == 'h') {
            mode = DisplayMode::Hold;
            if (!redrawHold) Serial.println("EPD: HOLD redraw requested; full refreshes are at least 180 s apart.");
            redrawHold = true;
        }
        if (key == '?') {
            Serial.printf("EPD: mode=%s completed refreshes=%" PRIu32 " uptime=%lu ms reset=%d retained=%d\n",
                          modeNames[static_cast<unsigned>(mode)], panelRefreshCount(), millis(),
                          static_cast<int>(esp_reset_reason()), retainedHoldMap);
            if (newest) printPositionDiagnostic();
        }
    }
    if (panelAvailable) updateDisplay();
    delay(100);
}

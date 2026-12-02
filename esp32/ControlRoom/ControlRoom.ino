#include <Arduino.h>
#include <Preferences.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <inttypes.h>
#include "protocol.h"
#include "panel.h"

struct Feed {
    Position position;
    Status status;
    bool havePosition, haveStatus;
    bool positionMapped, haveFix;
    int lastX, lastY;
    Position lastFix;               // STM32 millimetres for USB diagnostics
    int64_t lastFixReceived;
    int64_t positionReceived, statusReceived; // ESP uptime in microseconds
};

static QueueHandle_t newest;
static bool panelAvailable, panelStarted;
static Preferences panelPreferences;
static bool panelPreferencesAvailable, retainedHoldMap;
static constexpr char holdMapKey[] = "hold-foam-v6";
enum class DisplayMode { Auto, Hold, Live };
static DisplayMode mode = DisplayMode::Hold;
static bool followFirstFix = true;
static bool redrawHold;
static bool cleanRequested;
static const char *const modeNames[] = {"AUTO", "HOLD", "LIVE"};
static constexpr int64_t staleUs = 2500000; // 5 missed 500 ms heartbeats
static constexpr int64_t refreshIntervalUs = 180000000;
static constexpr int64_t liveIntervalUs = 1000000;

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
                    Position next;
                    if (line[0] == 'P' && parsePosition(line, next)) {
                        // Wrap-aware sequence order within one active UART session.
                        // After a gap a restarted STM32 may begin again at sequence 1.
                        uint32_t step = next.sequence - feed.position.sequence;
                        bool newSession = now - feed.positionReceived >= staleUs &&
                            (step != 0 || next.sampledAt != feed.position.sampledAt);
                        if (!feed.havePosition || newSession || (step != 0 && step < 0x80000000UL)) {
                            if (!feed.havePosition) Serial.println("UART: first STM32 position frame.");
                            feed.havePosition = true;
                            feed.position = next;
                            feed.positionReceived = now;
                            int x, y;
                            feed.positionMapped = next.valid && locate(next, x, y);
                            if (feed.positionMapped) {
                                feed.haveFix = true;
                                feed.lastX = x;
                                feed.lastY = y;
                                feed.lastFix = next;
                                feed.lastFixReceived = now;
                            }
                            xQueueOverwrite(newest, &feed);
                        }
                    } else if (line[0] == 'S' && parseStatus(line, feed.status)) {
                        if (!feed.haveStatus) Serial.println("UART: first valid STM32 status frame.");
                        feed.haveStatus = true;
                        feed.statusReceived = now;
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
    screen.x = -1;
    const bool fresh = feed.havePosition && now - feed.positionReceived < staleUs;
    const bool mapped = fresh && feed.positionMapped;
    if (followFirstFix && feed.haveFix) {
        if (!invalidateRetainedMap()) {
            retryAfter = now + refreshIntervalUs;
            return;
        }
        mode = DisplayMode::Live;
        followFirstFix = false;
        Serial.println("EPD: tracking the first mapped STM32 position.");
    }
    const bool fixed = mode != DisplayMode::Live;
    const bool automatic = mode == DisplayMode::Auto;
    if (!cleanRequested && ((mode == DisplayMode::Hold && retainedHoldMap) ||
        (fixed && now < nextFixedAt) || (!fixed && now < nextLiveAt))) return;
    if (fixed) {
        strcpy(screen.location, "CONTROL ROOM");
    } else if (mapped) {
        screen.x = feed.lastX;
        screen.y = feed.lastY;
        snprintf(screen.location, sizeof(screen.location), "POSITION  S%d   X %d mm   Y %d mm",
                 feed.position.corridor, feed.position.x, feed.position.y);
    } else if (fresh && feed.position.valid) {
        strcpy(screen.location, "CHECK MAP   POSITION OUTSIDE ROUTE");
    } else if (feed.haveFix) {
        // Hide the current-position dot as soon as the feed loses its fix.
        snprintf(screen.location, sizeof(screen.location), "NO FIX   LAST SEEN S%d  X %d  Y %d mm",
                 feed.lastFix.corridor, feed.lastFix.x, feed.lastFix.y);
    } else {
        strcpy(screen.location, "POSITION UNKNOWN   NO FIX");
    }
    if (fixed) {
        strcpy(screen.state, automatic ? "MAP AUTO" : "MAP LOCKED");
    } else if (feed.haveStatus && now - feed.statusReceived < staleUs) {
        snprintf(screen.state, sizeof(screen.state), "CMD %s   S5 %s   DOOR %s",
                 feed.status.command, feed.status.alarm, feed.status.door);
    } else {
        strcpy(screen.state, "STM32 STATUS UNAVAILABLE");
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
    const PanelUpdate result = drawScreen(screen, fixed, cleanRequested);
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
        nextLiveAt = finished + liveIntervalUs;
        nextFixedAt = 0; // H may replace a live frame with the fixed map immediately.
    }
    if (!displayed) Serial2.print("READY\r\n");
    displayed = true;
    redrawHold = false;
    if (automatic) Serial.println("EPD: map auto; panel asleep. Next refresh in 180 s. USB A=auto, H=hold, U=live.");
    if (mode == DisplayMode::Hold) {
        if (panelPreferencesAvailable) {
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
    if (!f.havePosition) {
        Serial.println("UART position=NONE last_fix=NONE");
        return;
    }
    const int64_t now = esp_timer_get_time();
    const int64_t ageUs = now - f.positionReceived;
    char last[88] = "NONE";
    if (f.haveFix) {
        snprintf(last, sizeof(last), "S%d x_mm=%d y_mm=%d age_ms=%" PRId64,
                 f.lastFix.corridor, f.lastFix.x, f.lastFix.y,
                 (now - f.lastFixReceived) / 1000);
    }
    Serial.printf("UART seq=%" PRIu32 " corridor=%d x_mm=%d y_mm=%d valid=%d mapped=%d "
                  "age_ms=%" PRId64 " current=%d last_fix=%s\n",
                  f.position.sequence, f.position.corridor, f.position.x, f.position.y,
                  f.position.valid, f.positionMapped, ageUs / 1000,
                  f.positionMapped && ageUs < staleUs, last);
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

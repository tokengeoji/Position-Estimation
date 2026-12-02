#include "panel.h"
#include "site_profile.h"
#include <ESP32epdx.h>
#include "EPD.h"
#include <math.h>

static unsigned char *blackPlane;
static constexpr int rowBytes = EPD_WIDTH / 8;
static constexpr size_t planeBytes = EPD_HEIGHT * rowBytes;
static_assert(EPD_WIDTH == 800 && EPD_HEIGHT == 480, "v6 map requires the 800x480 panel");
// Approved v6 base: 550 x 400 mm, +x right, +y down. Uniform 0.9 pixel/mm.
static constexpr int mapLeft = 152, mapTop = 56;
static constexpr int mapX(int mm) { return mapLeft + (mm * 9 + 5) / 10; }
static constexpr int mapY(int mm) { return mapTop + (mm * 9 + 5) / 10; }
static constexpr int startX = mapX(SITE_START_X_MM), startY = mapY(SITE_START_Y_MM);

void roomObstaclePosition(int distanceMm, int &xMm, int &yMm) {
    const int dx = SITE_DOOR_X_MM - SITE_DOOR_SENSOR_X_MM;
    const int dy = SITE_DOOR_Y_MM - SITE_DOOR_SENSOR_Y_MM;
    const double length = sqrt(dx * dx + dy * dy);
    const double fraction = length > 0 ? distanceMm / length : 0;
    xMm = SITE_DOOR_SENSOR_X_MM + static_cast<int>(lround(dx * fraction));
    yMm = SITE_DOOR_SENSOR_Y_MM + static_cast<int>(lround(dy * fraction));
}
static constexpr uint32_t busyLimitMs = 30000;
static bool timedOut;
static uint32_t busyLowMs;
static uint32_t completedRefreshes;

uint32_t panelRefreshCount() {
    return completedRefreshes;
}

// Called by the staged panel driver at every manufacturer BUSY wait.
bool panelReady() {
    const uint32_t start = millis();
    busyLowMs = 0;
    while (!isEPD_W21_BUSY) {
        if (millis() - start >= busyLimitMs) {
            // Sample the input with a weak pull-up only after the vendor wait failed.
            pinMode(A14, INPUT_PULLUP);
            delay(1);
            const bool rises = isEPD_W21_BUSY;
            pinMode(A14, INPUT);
            Serial.println(rises
                ? "EPD: BUSY LOW for 30 s, rose with weak pull-up. Check P5 pin 8 / panel power."
                : "EPD: BUSY LOW for 30 s, still LOW with weak pull-up. Check adapter, ribbon and panel model.");
            timedOut = true;
            return false;
        }
        delay(1);
        busyLowMs = millis() - start;
    }
    return true;
}

bool startPanel() {
    blackPlane = static_cast<unsigned char *>(malloc(planeBytes));
    if (!blackPlane) return false;
    // ESP32-L P5 and the two other SPI clients (W25Q16, GT30L32S4W).
    for (int pin : {2, 15, 27}) {
        digitalWrite(pin, HIGH);
        pinMode(pin, OUTPUT);
        digitalWrite(pin, HIGH);
    }
    static_assert(A14 == 13 && A15 == 12 && A16 == 14 && A17 == 27, "Select the classic ESP32 Dev Module");
    pinMode(A14, INPUT);
    pinMode(A15, OUTPUT);
    pinMode(A16, OUTPUT);
    SPI.begin(18, 19, 23, -1);
    Paint_NewImage(blackPlane, EPD_WIDTH, EPD_HEIGHT, ROTATE_0, WHITE);
    return true;
}

// Project STM32 millimetres onto the v6 drawing.
// Bounds are the four nominal v6 corridor interiors (corners intentionally overlap).
static constexpr int corridorBounds[4][4] = {
    {210, 20, 530, 160},
    {390, 20, 530, 380},
    {20, 240, 530, 380},
    {20, 160, 160, 380}
};

bool locate(const Position &p, int &x, int &y) {
    if (!p.valid || p.corridor < 1 || p.corridor > 4) return false;
    const SiteCorridor &c = site_corridors[p.corridor - 1];
    const bool horizontal = p.corridor == 1 || p.corridor == 3;
    const int direction = horizontal ? c.dx : c.dy;
    if (c.length_mm <= 0 || c.length_mm > 32500 || (direction != 1 && direction != -1) ||
        (horizontal ? c.dy : c.dx) != 0) return false;
    if ((horizontal && p.y != c.y_mm) || (!horizontal && p.x != c.x_mm)) return false;
    int64_t distance = horizontal ? (int64_t)p.x - c.x_mm : (int64_t)p.y - c.y_mm;
    distance *= direction;
    if (distance < c.route_min_mm || distance > c.length_mm) return false;
    const int *b = corridorBounds[p.corridor - 1];
    if (p.x <= b[0] || p.x >= b[2] || p.y <= b[1] || p.y >= b[3]) return false;
    x = mapX(p.x);
    y = mapY(p.y);
    return true;
}

static void drawBoldText(int x, int y, const char *text, sFONT *font, uint16_t ink) {
    // The vendor painter treats WHITE as a transparent text background.
    Paint_DrawString_EN(x, y, text, font, ink, WHITE);
    Paint_DrawString_EN(x + 1, y, text, font, ink, WHITE);
}

// All rectangles are derived from docs/foam-v6-geometry.json, converted to mm.
// Order: x_min, y_min, x_max, y_max (top-left origin).
static constexpr int v6Walls[14][4] = {
    {350, 0, 550, 20}, // W01
    {180, 160, 390, 180}, // W02
    {530, 20, 550, 400}, // W03
    {0, 380, 265, 400}, // W04A
    {265, 380, 530, 400}, // W04B
    {0, 160, 20, 380}, // W05
    {160, 220, 390, 240}, // W06
    {370, 180, 390, 220}, // W07
    {160, 160, 180, 220}, // W08
    {0, 0, 210, 20}, // W09
    {0, 20, 20, 160}, // W10
    {190, 20, 210, 160}, // W11
    {20, 140, 40, 160}, // W12
    {140, 140, 190, 160}, // W13
};

static void drawMap(const Screen &s) {
    Paint_SelectImage(blackPlane);
    Paint_Clear(WHITE);
    for (const auto &w : v6Walls) {
        Paint_DrawRectangle(mapX(w[0]), mapY(w[1]), mapX(w[2])-1, mapY(w[3])-1,
                            BLACK, DRAW_FILL_FULL, DOT_PIXEL_1X1);
    }
    // Closed destination door from the v6 plan. Static map, not live door position.
    Paint_DrawRectangle(mapX(43), mapY(118), mapX(137)-1, mapY(138)-1,
                        BLACK, DRAW_FILL_EMPTY, DOT_PIXEL_2X2);
    const int hazardLeft = mapX(SITE_DANGER_LEFT_MM), hazardRight = mapX(SITE_DANGER_RIGHT_MM);
    const int hazardTop = mapY(SITE_DANGER_TOP_MM), hazardBottom = mapY(SITE_DANGER_BOTTOM_MM);
    const int criticalTop = mapY(SITE_CRITICAL_TOP_MM), criticalBottom = mapY(SITE_CRITICAL_BOTTOM_MM);
    for (int x = hazardLeft + 3; x + 6 < hazardRight - 2; x += 12) {
        Paint_DrawRectangle(x, hazardTop, x + 6, hazardTop + 1, BLACK, DRAW_FILL_FULL, DOT_PIXEL_1X1);
        Paint_DrawRectangle(x, hazardBottom - 1, x + 6, hazardBottom, BLACK, DRAW_FILL_FULL, DOT_PIXEL_1X1);
    }
    for (int x = hazardLeft + 3; x + 2 < hazardRight - 2; x += 8) {
        Paint_DrawRectangle(x, criticalTop, x + 2, criticalTop + 1, BLACK, DRAW_FILL_FULL, DOT_PIXEL_1X1);
        Paint_DrawRectangle(x, criticalBottom - 1, x + 2, criticalBottom, BLACK, DRAW_FILL_FULL, DOT_PIXEL_1X1);
    }
    drawBoldText(362, 59, "ENTRY", &Font16, BLACK);
    drawBoldText(263, 105, "ROOM", &Font16, BLACK);
    const int doorSensorX = mapX(SITE_DOOR_SENSOR_X_MM), doorSensorY = mapY(SITE_DOOR_SENSOR_Y_MM);
    const int doorX = mapX(SITE_DOOR_X_MM), doorY = mapY(SITE_DOOR_Y_MM);
    for (int step = 2; step < 11; step += 2) {
        Paint_DrawLine(doorSensorX + (doorX - doorSensorX) * step / 12,
                       doorSensorY + (doorY - doorSensorY) * step / 12,
                       doorSensorX + (doorX - doorSensorX) * (step + 1) / 12,
                       doorSensorY + (doorY - doorSensorY) * (step + 1) / 12,
                       BLACK, LINE_STYLE_SOLID, DOT_PIXEL_1X1);
    }
    Paint_DrawRectangle(doorSensorX - 4, doorSensorY - 4, doorSensorX + 4, doorSensorY + 4,
                        BLACK, DRAW_FILL_FULL, DOT_PIXEL_1X1);
    drawBoldText(doorSensorX + 9, doorSensorY - 3, "S5", &Font16, BLACK);
    drawBoldText(193, 185, "DOOR", &Font16, BLACK);
    drawBoldText(356, 225, "CLOSED", &Font16, BLACK);
    drawBoldText(657, 127, "S1", &Font20, BLACK);
    drawBoldText(657, 216, "HAZARD", &Font16, BLACK);
    drawBoldText(95, 325, "S3", &Font20, BLACK);
    drawBoldText(216, 418, "S4", &Font16, BLACK);
    drawBoldText(549, 418, "S2", &Font16, BLACK);
    if (s.showStart) {
        drawBoldText(366, 104, "START", &Font16, BLACK);
        Paint_DrawCircle(startX, startY, 14, BLACK, DRAW_FILL_FULL, DOT_PIXEL_1X1);
        Paint_DrawCircle(startX, startY, 10, WHITE, DRAW_FILL_FULL, DOT_PIXEL_1X1);
        Paint_DrawCircle(startX, startY, 6, BLACK, DRAW_FILL_FULL, DOT_PIXEL_1X1);
    }
    const int textWidth = EPD_WIDTH - 65;
    if (s.markerCount < 2) {
        drawBoldText(32, 11, s.location, strlen(s.location) * Font24.Width <= textWidth ? &Font24 : &Font20, BLACK);
    }
    drawBoldText(32, 445, s.state, strlen(s.state) * Font24.Width <= textWidth ? &Font24 : &Font20, BLACK);
    for (int i = 0; i < s.markerCount; ++i) {
        const Marker &marker = s.markers[i];
        Paint_DrawCircle(marker.x, marker.y, 12, WHITE, DRAW_FILL_FULL, DOT_PIXEL_1X1);
        Paint_DrawCircle(marker.x, marker.y, 9, BLACK, DRAW_FILL_FULL, DOT_PIXEL_1X1);
        if (s.markerCount > 1) {
            drawBoldText(32 + (i % 2) * 370, 7 + (i / 2) * 22, marker.coordinates, &Font16, BLACK);
            char label[] = {'S', static_cast<char>('0' + marker.corridor), '\0'};
            Paint_DrawRectangle(marker.x + 13, marker.y - 8, marker.x + 36, marker.y + 10,
                                WHITE, DRAW_FILL_FULL, DOT_PIXEL_1X1);
            drawBoldText(marker.x + 14, marker.y - 8, label, &Font16, BLACK);
        }
    }
    if (s.roomHitMm) {
        int xMm, yMm;
        roomObstaclePosition(s.roomHitMm, xMm, yMm);
        const int x = mapX(xMm), y = mapY(yMm);
        Paint_DrawCircle(x, y, 9, WHITE, DRAW_FILL_FULL, DOT_PIXEL_1X1);
        Paint_DrawCircle(x, y, 7, BLACK, DRAW_FILL_EMPTY, DOT_PIXEL_2X2);
        Paint_DrawCircle(x, y, 3, BLACK, DRAW_FILL_FULL, DOT_PIXEL_1X1);
    }
}

// Match the vendor's full refresh planes. Hold CS active for each plane so
// byte-by-byte GPIO and SPI overhead does not delay the next position.
static void refreshFullFrame() {
    static const uint8_t zeros[rowBytes] = {};
    EPD_W21_WriteCMD(0x10);
    EPD_W21_DC_1;
    EPD_W21_CS_0;
    for (int y = 0; y < EPD_HEIGHT; ++y) SPI.writeBytes(zeros, sizeof(zeros));
    EPD_W21_CS_1;

    EPD_W21_WriteCMD(0x13);
    EPD_W21_DC_1;
    EPD_W21_CS_0;
    SPI.writeBytes(blackPlane, planeBytes);
    EPD_W21_CS_1;
    EPD_W21_WriteCMD(0x12);
    delay(1); // The panel needs time to assert BUSY after the refresh command.
    panelReady();
}

PanelUpdate drawScreen(const Screen &s, bool clean) {
    if (clean) memset(blackPlane, WHITE, planeBytes);
    else drawMap(s);

    timedOut = false;
    SPI.beginTransaction(SPISettings(4000000, MSBFIRST, SPI_MODE0));
    EPD_Init();
    uint32_t refreshMs = 0;
    if (!timedOut) {
        const uint32_t transferStarted = millis();
        refreshFullFrame();
        refreshMs = busyLowMs;
        if (!timedOut && refreshMs > 0) {
            Serial.printf("EPD: full %s; transfer %lu ms, BUSY %lu ms.\n", clean ? "white clear" : "map",
                          (unsigned long)(millis() - transferStarted - refreshMs), (unsigned long)refreshMs);
        }
        if (!timedOut) EPD_DeepSleep();
    }
    SPI.endTransaction();
    if (timedOut) return PanelUpdate::Failed;
    if (!refreshMs) {
        Serial.println("EPD: no BUSY pulse on full refresh; check P5 BUSY and panel model.");
        return PanelUpdate::Failed;
    }
    ++completedRefreshes;
    return clean ? PanelUpdate::Cleared : PanelUpdate::Done;
}

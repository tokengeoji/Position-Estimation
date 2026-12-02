#pragma once

#include <stdint.h>
#include "site_profile.h"

struct Position {
    uint32_t sequence, sampledAt;
    int corridor, x, y;
    bool valid;
};

struct PositionBatch {
    uint32_t sequence, sampledAt;
    int count;
    Position points[SITE_TRACK_COUNT];
};

struct Status {
    char command[8], alarm[13], door[7];
};

struct Ranges {
    int mm[5];
};

struct RoomEcho {
    char signal[20];
    int hitMm;
};

// Consumes the NUL-terminated line buffer. Rejects extra or empty fields.
bool parsePosition(char *line, Position &position);
bool parsePositions(char *line, PositionBatch &positions);
bool parseStatus(char *line, Status &status);
bool parseRanges(char *line, Ranges &ranges);
bool parseRoomEcho(char *line, RoomEcho &echo);

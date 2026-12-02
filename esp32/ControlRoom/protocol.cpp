#include "protocol.h"
#include <stdlib.h>
#include <string.h>

static int splitFields(char *line, char type, char **fields, int capacity) {
    if (line[0] != type || line[1] != ',') return 0;
    char *start = line + 2;
    for (int i = 0; i < capacity; ++i) {
        if (!*start) return 0;
        fields[i] = start;
        char *comma = strchr(start, ',');
        if (!comma) return i + 1;
        if (comma == start) return 0;
        *comma = 0;
        start = comma + 1;
    }
    return 0;
}

static bool split(char *line, char type, char **fields, int count) {
    return splitFields(line, type, fields, count) == count;
}

static bool decimal(const char *s, uint32_t limit, uint32_t &value) {
    if (!*s) return false;
    uint64_t n = 0;
    while (*s) {
        if (*s < '0' || *s > '9') return false;
        n = n * 10 + (*s++ - '0');
        if (n > limit) return false;
    }
    value = static_cast<uint32_t>(n);
    return true;
}

static bool coordinate(const char *s, int &value) {
    uint32_t magnitude;
    bool negative = *s == '-';
    if (!decimal(s + negative, 65000, magnitude)) return false;
    value = negative ? -static_cast<int>(magnitude) : static_cast<int>(magnitude);
    return true;
}

bool parsePosition(char *line, Position &result) {
    char *f[6];
    uint32_t corridor, valid;
    Position p = {};
    if (!split(line, 'P', f, 6) ||
        !decimal(f[0], UINT32_MAX, p.sequence) || !decimal(f[1], UINT32_MAX, p.sampledAt) ||
        !decimal(f[2], 4, corridor) || !coordinate(f[3], p.x) ||
        !coordinate(f[4], p.y) || !decimal(f[5], 1, valid)) return false;
    if ((valid && corridor == 0) || (!valid && (corridor || p.x || p.y))) return false;
    p.corridor = static_cast<int>(corridor);
    p.valid = valid != 0;
    result = p;
    return true;
}

bool parsePositions(char *line, PositionBatch &result) {
    char *fields[3 + 3 * SITE_TRACK_COUNT];
    PositionBatch batch = {};
    uint32_t count;
    const int length = splitFields(line, 'M', fields, 3 + 3 * SITE_TRACK_COUNT);
    if (length < 3 || !decimal(fields[0], UINT32_MAX, batch.sequence) ||
        !decimal(fields[1], UINT32_MAX, batch.sampledAt) ||
        !decimal(fields[2], SITE_TRACK_COUNT, count) || length != 3 + 3 * static_cast<int>(count)) return false;
    batch.count = static_cast<int>(count);
    uint32_t previous = 0;
    for (int i = 0; i < batch.count; ++i) {
        const int offset = 3 + 3 * i;
        uint32_t corridor;
        Position &point = batch.points[i];
        if (!decimal(fields[offset], SITE_TRACK_COUNT, corridor) || corridor <= previous ||
            !coordinate(fields[offset + 1], point.x) || !coordinate(fields[offset + 2], point.y)) return false;
        point.sequence = batch.sequence;
        point.sampledAt = batch.sampledAt;
        point.corridor = static_cast<int>(corridor);
        point.valid = true;
        previous = corridor;
    }
    result = batch;
    return true;
}

static bool listed(const char *s, const char *const *choices) {
    for (; *choices; ++choices) if (strcmp(*choices, s) == 0) return true;
    return false;
}

bool parseStatus(char *line, Status &result) {
    static const char *const commands[] = {"NONE", "SAFE", "CAUTION", "DANGER", "ARRIVED", nullptr};
    static const char *const alarms[] = {"UNKNOWN", "CLEAR", "ACTIVE", "FAULT", "ACTIVE_FAULT", nullptr};
    static const char *const doors[] = {"UNSET", "CLOSED", "OPEN", nullptr};
    char *f[3];
    if (!split(line, 'S', f, 3) || !listed(f[0], commands) ||
        !listed(f[1], alarms) || !listed(f[2], doors)) return false;
    strcpy(result.command, f[0]);
    strcpy(result.alarm, f[1]);
    strcpy(result.door, f[2]);
    return true;
}

bool parseRanges(char *line, Ranges &result) {
    char *fields[5];
    Ranges ranges;
    if (!split(line, 'R', fields, 5)) return false;
    for (int i = 0; i < 5; ++i) {
        if (!coordinate(fields[i], ranges.mm[i]) ||
            (ranges.mm[i] != -1 && ranges.mm[i] <= 0)) return false;
    }
    result = ranges;
    return true;
}

bool parseRoomEcho(char *line, RoomEcho &result) {
    static const char *const signals[] = {"NOT_SAMPLED", "NO_RISE", "NO_FALL", "INVALID_PULSE",
        "PIN_HIGH", "TRIGGER_FAILED", "OVERCAPTURE", "OK", nullptr};
    char *fields[2];
    const int count = splitFields(line, 'D', fields, 2);
    uint32_t hit = 0;
    if (!count || !listed(fields[0], signals) ||
        (count == 2 && !decimal(fields[1], SITE_ROOM_NEAR_MM, hit)) ||
        (hit && hit < SITE_RANGE_MIN_MM)) return false;
    strcpy(result.signal, fields[0]);
    result.hitMm = static_cast<int>(hit);
    return true;
}

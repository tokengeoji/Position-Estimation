#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstring>
#include "../esp32/ControlRoom/protocol.h"

/* The UART task in ControlRoom removes CR/LF before invoking the parser. */
static void strip_terminator(char *line)
{
    const size_t size = std::strlen(line);
    assert(size >= 2 && std::strcmp(line + size - 2, "\r\n") == 0);
    line[size - 2] = '\0';
}

extern "C" void check_position(char *line, int corridor, int x, int y)
{
    static uint32_t last_sequence;
    Position p;
    strip_terminator(line);
    assert(parsePosition(line, p));
    assert(p.sequence == ++last_sequence);
    assert(p.valid == (corridor != 0));
    assert(p.corridor == corridor && p.x == x && p.y == y);
}

extern "C" void check_status(char *line, const char *expected_alarm, const char *expected_door)
{
    Status s;
    strip_terminator(line);
    assert(parseStatus(line, s));
    assert(std::strcmp(s.command, "NONE") == 0);
    assert(std::strcmp(s.alarm, expected_alarm) == 0);
    assert(std::strcmp(s.door, expected_door) == 0);
}

extern "C" void check_batch(char *line, int count, const int *points)
{
    PositionBatch batch;
    strip_terminator(line);
    assert(parsePositions(line, batch));
    assert(batch.count == count);
    for (int i = 0; i < count; ++i) {
        const Position &p = batch.points[i];
        assert(p.valid && p.corridor == points[i * 3] && p.x == points[i * 3 + 1] && p.y == points[i * 3 + 2]);
    }
}

extern "C" void check_ranges(char *line, const int *expected)
{
    Ranges ranges;
    strip_terminator(line);
    assert(parseRanges(line, ranges));
    for (int i = 0; i < 5; ++i) assert(ranges.mm[i] == expected[i]);
}

extern "C" void check_bad_frames()
{
    Position p;
    Status s;
    char invalid_position[][40] = {
        "P,1,90,0,280,90,1", "P,1,90,5,0,0,1",
        "P,1,90,1,280,90,0", "P,1,90,1,280,90,1,extra"
    };
    for (auto &line : invalid_position) assert(!parsePosition(line, p));
    char invalid_status[] = "S,NONE,DISCONNECTED,UNSET";
    assert(!parseStatus(invalid_status, s));
    Ranges ranges;
    char invalid_ranges[][40] = {"R,12,34,56,78", "R,12,-2,56,78,90", "R,12,34,0,78,90"};
    for (auto &line : invalid_ranges) assert(!parseRanges(line, ranges));
    PositionBatch batch;
    char invalid_batches[][64] = {
        "M,1,90,1", "M,1,90,0,1,280,90", "M,1,90,2,1,280,90,1,350,90", "M,1,90,5"
    };
    for (auto &line : invalid_batches) assert(!parsePositions(line, batch));
    RoomEcho echo;
    char room_hit[] = "D,OK,50";
    char room_clear[] = "D,NO_RISE,0";
    char room_legacy[] = "D,NO_FALL";
    char room_invalid[] = "D,OK,51";
    assert(parseRoomEcho(room_hit, echo) && echo.hitMm == 50);
    assert(parseRoomEcho(room_clear, echo) && echo.hitMm == 0);
    assert(parseRoomEcho(room_legacy, echo) && echo.hitMm == 0);
    assert(!parseRoomEcho(room_invalid, echo));
}

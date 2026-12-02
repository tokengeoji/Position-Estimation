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

extern "C" void check_status(char *line, const char *expected_alarm)
{
    Status s;
    strip_terminator(line);
    assert(parseStatus(line, s));
    assert(std::strcmp(s.command, "NONE") == 0);
    assert(std::strcmp(s.alarm, expected_alarm) == 0);
    assert(std::strcmp(s.door, "UNSET") == 0);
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
}

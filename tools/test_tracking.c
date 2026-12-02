/* Run from the repository root in a Visual Studio Developer Command Prompt:
   cl /nologo /EHsc /Istm32 /Istm32/Library/inc tools/test_tracking.c tools/test_tracking_uart.cpp esp32/ControlRoom/protocol.cpp /Fe:test_tracking.exe
   test_tracking.exe
   With GCC/Clang:
   cc -Istm32 -Istm32/Library/inc -c tools/test_tracking.c -o test_tracking.o
   c++ -std=c++11 tools/test_tracking_uart.cpp esp32/ControlRoom/protocol.cpp test_tracking.o -o test_tracking
   ./test_tracking
   Simulates echo distances and captures UART writes; no board is accessed. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#define main firmware_main
#include "../stm32/main.c"
#undef main

/* C++ checks run the real ESP32 line parser on the captured wire frames. */
void check_position(char *line, int corridor, int x, int y);
void check_status(char *line, const char *expected_alarm);
void check_bad_frames(void);

volatile u32 station_ms;
static int echoes[SENSOR_COUNT];
static u8 active_sensor, slot_number, piezo;
static char position_line[80], status_line[80], pc_line[80];

void Init_STM32F103(void) {}
void station_hardware_init(void) {}
void servo_open(void) {}
u8 servo_ready(void) { return 0; }
void piezo_set(u8 on) { piezo = on; }
char keypad_key(u32 now) { (void)now; return 0; }
void leds_set(u8 a, u8 b) { (void)a; (void)b; }
int serial_line(u8 port, char *out) { (void)port; (void)out; return 0; }

int serial_send(u8 port, const char *line)
{
    assert(strlen(line) < sizeof(position_line));
    if (port == PC_PORT) strcpy(pc_line, line);
    else if (line[0] == 'P') strcpy(position_line, line);
    else if (line[0] == 'S') strcpy(status_line, line);
    else assert(0);
    return 1;
}

void echo_start(u8 sensor)
{
    static const u8 expected[8] = {4, 0, 4, 1, 4, 2, 4, 3};
    assert(sensor == expected[slot_number]);
    slot_number = (slot_number + 1) % 8;
    active_sensor = sensor;
}

int echo_result(u32 elapsed, int *mm)
{
    (void)elapsed;
    *mm = echoes[active_sensor];
    return 1;
}

static void sweep(const int input[5], int corridor, int x, int y)
{
    int i;
    memcpy(echoes, input, sizeof(echoes));
    position_line[0] = '\0';
    for (i = 0; i < 8; ++i) {
        sample(station_ms);       /* trigger */
        sample(station_ms + 1);   /* completed echo or timeout from adapter */
        station_ms += SLOT_MS;
    }
    check_position(position_line, corridor, x, y);
}

static void hazard(int mm, const char *expected, int audible)
{
    hazard_reading(mm);
    outputs(station_ms);
    assert(piezo == audible);
    send_status();
    check_status(status_line, expected);
}

static void check_calibration(void)
{
    const int empty[5] = {324, 366, 506, 248, 140};
    const int blocked_s3[5] = {350, 362, 100, 240, 140};
    int i;
    operator_line("CAL EMPTY", station_ms);
    assert(!strcmp(pc_line, "CAL EMPTY START\r\n"));
    operator_line("CAL EMPTY", station_ms);
    assert(!strcmp(pc_line, "BUSY CAL EMPTY\r\n"));
    for (i = 0; i < 10; ++i) sweep(empty, 0, 0, 0);
    assert(!strcmp(pc_line, "OK CAL EMPTY 324,366,506,248\r\n"));
    operator_line("CAL EMPTY", station_ms);
    for (i = 0; i < 10; ++i) sweep(blocked_s3, 0, 0, 0);
    assert(!strcmp(pc_line, "ERR CAL EMPTY S3\r\n"));
    assert(memcmp(measured_background, empty, sizeof(measured_background)) == 0);
}

int main(void)
{
    /* Empty wall distances, then the 50-mm target along each route.
       The raw echo measures its near face, 25 mm before its center. */
    static const struct {
        int echo[5], corridor, x, y;
    } route[] = {
        {{320,360,510,242,140}, 0,   0,   0},
        {{225,360,510,242,140}, 1, 280,  90}, /* start */
        {{ 45,265,510,242,140}, 1, 460,  90}, /* K1, S1+S2 */
        {{320,155,510,242, 45}, 2, 460, 200}, /* crosses S5 */
        {{320, 45,415,242,140}, 2, 460, 310}, /* K2, S2+S3 */
        {{320,360,215,242,140}, 3, 260, 310},
        {{320,360, 45, 45,140}, 3,  90, 310}, /* K3, S3+S4 */
        {{320,360,510,155,140}, 4,  90, 200}, /* destination */
        {{320,360,510,242, 45}, 0,   0,   0}, /* S5 alone */
        {{ -1, -1, -1, -1,140}, 0,   0,   0},
        {{  1,682,510,242,140}, 0,   0,   0},
        {{225,155,510,242,140}, 0,   0,   0}, /* divergent axes */
        {{225,360,215,242,140}, 0,   0,   0}, /* nonadjacent */
        {{225,360,510,242,140}, 1, 280,  90}
    };
    size_t i;
    for (i = 0; i < sizeof(route)/sizeof(route[0]); ++i)
        sweep(route[i].echo, route[i].corridor, route[i].x, route[i].y);
    operator_line("RAW", station_ms);
    assert(!strcmp(pc_line, "R,225,360,510,242,140\r\n"));
    station_ms += SWEEP_MS + 1;
    send_position(station_ms);
    check_position(position_line, 0, 0, 0); /* no new echo */

    hazard(140, "CLEAR", 0);
    hazard(90, "CLEAR", 0);
    hazard(90, "ACTIVE", 1);
    hazard(-1, "ACTIVE_FAULT", 1);
    hazard(100, "ACTIVE", 1);
    hazard(115, "ACTIVE", 1);
    hazard(115, "CLEAR", 0);
    hazard(-1, "FAULT", 0);
    hazard(100, "UNKNOWN", 0);
    hazard(140, "CLEAR", 0);
    check_calibration();
    check_bad_frames();
    puts("PASS: five-sensor sweep, four routes, three corners, invalid/stale echoes, RAW, CAL EMPTY, S5 alarm and STM32-to-ESP32 UART frames.");
    return 0;
}

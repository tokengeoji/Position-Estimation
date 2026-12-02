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
void check_status(char *line, const char *expected_alarm, const char *expected_door);
void check_batch(char *line, int count, const int *points);
void check_ranges(char *line, const int *expected);
void check_bad_frames(void);

volatile u32 station_ms;
static int echoes[SENSOR_COUNT];
static u8 active_sensor, slot_number;
static u16 piezo;
static u8 button_presses, button_levels, armed_leds;
static char position_line[80], status_line[80], pc_line[80];
static char ranges_line[80];
static char batch_line[80];
static char diagnostic_line[80];

void Init_STM32F103(void) {}
void station_hardware_init(void) {}
void servo_open(void) {}
u8 servo_ready(void) { return 0; }
void piezo_set(u16 frequency_hz) { piezo = frequency_hz; }
char keypad_key(u32 now) { (void)now; return 0; }
void leds_set(u8 a, u8 b) { (void)a; (void)b; }
u8 alarm_button_presses(u32 now)
{
    u8 presses = button_presses;
    (void)now;
    button_presses = 0;
    return presses;
}
void alarm_leds_set(u8 armed) { armed_leds = armed; }
u8 alarm_gpio_levels(void) { return (u8)(button_levels | (armed_leds << 2)); }
int serial_line(u8 port, char *out) { (void)port; (void)out; return 0; }

int serial_send(u8 port, const char *line)
{
    assert(strlen(line) < sizeof(position_line));
    if (port == PC_PORT) strcpy(pc_line, line);
    else if (line[0] == 'P') strcpy(position_line, line);
    else if (line[0] == 'S') strcpy(status_line, line);
    else if (line[0] == 'R') strcpy(ranges_line, line);
    else if (line[0] == 'M') strcpy(batch_line, line);
    else if (line[0] == 'D') strcpy(diagnostic_line, line);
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

const char *echo_diagnostic(void)
{
    return echoes[active_sensor] < 0 ? "NO_RISE" : "OK";
}

static void sweep_positions(const int input[5], int corridor, int x, int y)
{
    int i;
    memcpy(echoes, input, sizeof(echoes));
    position_line[0] = '\0';
    ranges_line[0] = '\0';
    batch_line[0] = '\0';
    for (i = 0; i < 8; ++i) {
        sample(station_ms);       /* trigger */
        sample(station_ms + 1);   /* completed echo or timeout from adapter */
        station_ms += SLOT_MS;
    }
    check_position(position_line, corridor, x, y);
    check_ranges(ranges_line, input);
}

static void sweep(const int input[5], int corridor, int x, int y)
{
    const int expected[] = {corridor, x, y};
    sweep_positions(input, corridor, x, y);
    check_batch(batch_line, corridor != 0, expected);
}

static void check_room_reading(int mm, const char *expected_alarm, const char *expected_door, u16 tone)
{
    room_echo = mm < 0 ? "NO_RISE" : "OK";
    room_reading(mm);
    outputs(station_ms);
    assert(piezo == tone);
    send_status();
    check_status(status_line, expected_alarm, expected_door);
}

static void check_room(void)
{
    check_room_reading(-1, "UNKNOWN", "UNSET", 0);
    assert(armed_leds == (ALARM_ZONE_1 | ALARM_ZONE_2));
    check_room_reading(-1, "UNKNOWN", "UNSET", 0);
    check_room_reading(51, "UNKNOWN", "UNSET", 0);
    check_room_reading(51, "CLEAR", "OPEN", 0);
    check_room_reading(49, "CLEAR", "OPEN", 0);
    check_room_reading(50, "ACTIVE", "CLOSED", 3000);
    assert(room_hit_mm == 50);
    outputs(station_ms + 119); assert(piezo == 3000);
    outputs(station_ms + 120); assert(piezo == 0);
    outputs(station_ms + 200); assert(piezo == 2200);
    outputs(station_ms + 400); assert(piezo == 3000);
    outputs(station_ms + 520); assert(piezo == 0);
    outputs(station_ms + 1000); assert(piezo == 3000);
    room_echo = "PIN_HIGH";
    room_reading(-1);
    outputs(station_ms);
    assert(!piezo);
    assert(room_sensor == ROOM_DETECTED);
    check_room_reading(50, "ACTIVE", "CLOSED", 3000);
    check_room_reading(-1, "ACTIVE", "CLOSED", 0); /* First missed echo silences the buzzer. */
    check_room_reading(-1, "CLEAR", "OPEN", 0);
    outputs(station_ms + 2200); assert(!piezo);
    button_presses = ALARM_ZONE_2;
    button_levels = GPIO_Pin_1;
    outputs(station_ms);
    assert(!piezo && armed_leds == ALARM_ZONE_1);
    operator_line("ALARM", station_ms);
    assert(!strcmp(pc_line, "ALARM Z1=1 Z2=0 PC0=0 PC1=1 PC2=1 PC3=0\r\n"));
    button_levels = 0;
    check_room_reading(30, "CLEAR", "OPEN", 0);
    check_room_reading(30, "ACTIVE", "CLOSED", 0); /* Muting leaves detection live. */
    button_presses = ALARM_ZONE_2;
    outputs(station_ms);
    assert(piezo == 3000 && armed_leds == (ALARM_ZONE_1 | ALARM_ZONE_2));
    check_room_reading(51, "ACTIVE", "CLOSED", 0);
    check_room_reading(105, "CLEAR", "OPEN", 0);
    assert(!piezo && armed_leds == (ALARM_ZONE_1 | ALARM_ZONE_2));
}

static void check_room_event_before_sweep(void)
{
    echoes[4] = 50;
    diagnostic_line[0] = '\0';
    batch_line[0] = '\0';
    sample(station_ms);
    sample(station_ms + 1);
    station_ms += SLOT_MS;
    assert(!diagnostic_line[0]);
    sample(station_ms);
    sample(station_ms + 1);
    station_ms += SLOT_MS;
    sample(station_ms);
    sample(station_ms + 1);
    station_ms += SLOT_MS;
    assert(!strcmp(diagnostic_line, "D,OK,50\r\n"));
    assert(!batch_line[0]);
    while (slot_number != 0) {
        sample(station_ms);
        sample(station_ms + 1);
        station_ms += SLOT_MS;
    }
}

static void check_multiple(void)
{
    const int s1[] = {25,360,510,242,105};
    const int s1_and_s4[] = {25,360,510,28,105};
    const int expected_pair[] = {1,480,90, 4,90,327};
    const int separate[] = {105,160,115,110,105};
    const int expected[] = {1,400,90, 2,460,195, 3,160,310, 4,90,245};
    const int corner[] = {105,45,415,242,105};
    const int expected_corner[] = {1,400,90, 2,460,310};
    const int other[] = {320,160,115,242,105};
    const int expected_other[] = {2,460,195, 3,160,310};
    const int no_room_echo[] = {25,360,510,242,-1};
    const int room_echo[] = {25,360,510,242,31};
    sweep(s1, 1, 480, 90);
    assert(!strcmp(diagnostic_line, "D,OK,0\r\n"));
    operator_line("S5", station_ms);
    assert(!strcmp(pc_line, "S5 RAW=105 ECHO=OK ROOM=CLEAR\r\n"));
    sweep(no_room_echo, 1, 480, 90);
    assert(!strcmp(diagnostic_line, "D,NO_RISE,0\r\n"));
    operator_line("S5", station_ms);
    assert(!strcmp(pc_line, "S5 RAW=-1 ECHO=NO_RISE ROOM=CLEAR\r\n"));
    sweep(room_echo, 1, 480, 90);
    assert(!strcmp(diagnostic_line, "D,OK,31\r\n"));
    button_presses = ALARM_ZONE_2;
    outputs(station_ms);
    sweep_positions(s1_and_s4, 0, 0, 0);
    check_batch(batch_line, 2, expected_pair);
    sweep(s1, 1, 480, 90);
    sweep_positions(separate, 0, 0, 0);
    check_batch(batch_line, 4, expected);
    outputs(station_ms);
    assert(piezo == 1024); /* S2 keeps its steady tone. */
    button_presses = ALARM_ZONE_1;
    outputs(station_ms);
    assert(!piezo && !armed_leds);
    operator_line("ALARM", station_ms);
    assert(!strcmp(pc_line, "ALARM Z1=0 Z2=0 PC0=0 PC1=0 PC2=0 PC3=0\r\n"));
    send_status();
    check_status(status_line, "ACTIVE", "OPEN");
    button_presses = ALARM_ZONE_1 | ALARM_ZONE_2;
    outputs(station_ms);
    assert(piezo == 1024 && armed_leds == (ALARM_ZONE_1 | ALARM_ZONE_2));
    sweep_positions(corner, 0, 0, 0);
    check_batch(batch_line, 2, expected_corner);
    outputs(station_ms);
    assert(!piezo);
    sweep_positions(other, 0, 0, 0);
    check_batch(batch_line, 2, expected_other);
}

static void check_calibration(void)
{
    const int empty[5] = {324, 366, 164, 248, 30};
    const int blocked_s3[5] = {350, 362, 100, 240, 30};
    int i;
    operator_line("CAL EMPTY", station_ms);
    assert(!strcmp(pc_line, "CAL EMPTY START\r\n"));
    operator_line("CAL EMPTY", station_ms);
    assert(!strcmp(pc_line, "BUSY CAL EMPTY\r\n"));
    for (i = 0; i < 10; ++i) sweep(empty, 0, 0, 0);
    assert(!strcmp(pc_line, "OK CAL EMPTY 324,366,164,248\r\n"));
    operator_line("CAL EMPTY", station_ms);
    for (i = 0; i < 10; ++i) sweep(blocked_s3, 0, 0, 0);
    assert(!strcmp(pc_line, "ERR CAL EMPTY S3\r\n"));
    assert(memcmp(measured_background, empty, sizeof(measured_background)) == 0);
}

static void check_position_alarm(void)
{
    static const struct {
        int distance, y;
        u8 audible;
    } cases[] = {
        {196, 159, 0},    /* Just above the danger rectangle. */
        {195, 160, 1},
        {160, 195, 1},    /* Position visible in the user's video. */
        {-1, 0, 1},      /* Briefly hold the alarm if the echo drops. */
        {-1, 0, 0},
        {125, 230, 1},
        {124, 231, 0},    /* Clear immediately on a confirmed exit. */
    };
    int echo[5] = {-1,-1,-1,-1,105};
    size_t i;
    for (i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
        echo[1] = cases[i].distance;
        sweep(echo, cases[i].y ? 2 : 0, cases[i].y ? 460 : 0, cases[i].y);
        outputs(station_ms);
        assert(piezo == (cases[i].audible ? 1024 : 0));
        send_status();
        check_status(status_line, piezo ? "ACTIVE" : "CLEAR", "OPEN");
    }
}

int main(void)
{
    /* Empty wall distances, then the 50-mm target along each route.
       The raw echo measures its near face, 25 mm before its center. */
    static const struct {
        int echo[5], corridor, x, y;
    } route[] = {
        {{320,360,510,242,140}, 0,   0,   0},
        {{105, -1, -1, -1, -1}, 1, 400,  90}, /* S1 bench test */
        {{155, -1, -1, -1, -1}, 1, 350,  90},
        {{225,360,510,242,140}, 1, 280,  90}, /* start */
        {{ 45,265,510,242,140}, 1, 460,  90}, /* K1, S1+S2 */
        {{320,155,510,242, 45}, 2, 460, 200}, /* crosses S5 */
        {{320, 45,415,242,140}, 2, 460, 310}, /* K2 still tracked by S2 */
        {{320,360, 25,242,140}, 3,  70, 310}, /* near S3 */
        {{320,360,149,242,140}, 3, 194, 310},
        {{320,360,150,242,140}, 0,   0,   0}, /* start of the masked range */
        {{320,360,164,242,140}, 0,   0,   0}, /* observed wall echo */
        {{320,360,191,242,140}, 0,   0,   0}, /* beyond the old reflection band */
        {{320,360,450,242,140}, 0,   0,   0},
        {{320,360, 45, 45,140}, 3,  90, 310}, /* K3, S3+S4 */
        {{320,360,510,155,140}, 4,  90, 200}, /* destination */
        {{320,360,510,242, 45}, 0,   0,   0}, /* S5 alone */
        {{ -1, -1, -1, -1,140}, 0,   0,   0},
        {{  1,682,510,242,140}, 0,   0,   0},
        {{225,360,510,242,140}, 1, 280,  90}
    };
    size_t i;
    check_room();
    for (i = 0; i < sizeof(route)/sizeof(route[0]); ++i)
        sweep(route[i].echo, route[i].corridor, route[i].x, route[i].y);
    operator_line("RAW", station_ms);
    assert(!strcmp(pc_line, "R,225,360,510,242,140\r\n"));
    station_ms += SWEEP_MS + 1;
    send_position(station_ms);
    check_position(position_line, 0, 0, 0); /* no new echo */

    check_calibration();
    check_position_alarm();
    check_multiple();
    check_room_event_before_sweep();
    check_bad_frames();
    puts("PASS: corridor tracking, independent alarm LEDs, and S5 buzzer only during detection.");
    return 0;
}

/* Control and position rules from the supplied wiring plan, sections 07-08.
   The official hardware implementation is in the attached ST SPL V1 sources. */
#include "station.h"
#include "site_profile.h"
#include "System_func.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

enum Command { NONE, SAFE, CAUTION, DANGER, ARRIVED };
static const char *const commands[] = {"NONE","SAFE","CAUTION","DANGER","ARRIVED"};
static enum Command command;
static u8 door_opened;
static char held_key;
static u8 echo_beep;
static u32 beep_started;
static u8 alarm_armed = ALARM_ZONE_1 | ALARM_ZONE_2;
#define ECHO_BEEP_MS 40U
enum RoomSensor { ROOM_UNKNOWN, ROOM_DETECTED, ROOM_CLEAR };
static enum RoomSensor room_sensor;
static u8 room_near, room_alarm_playing;
static u32 room_alarm_started;
static int room_hit_mm;
static const char *room_echo = "NOT_SAMPLED";
#define ZONE_TONE_HZ 1024U
static int raw[SENSOR_COUNT] = {-1,-1,-1,-1,-1};
static u32 measured_at[SENSOR_COUNT], sequence, blink_start;
static u8 status_dirty = 1;
static u8 stream_s1;

typedef struct { int corridor, x, y; u32 time; } Position;
#define SWEEP_MS (SLOT_MS * 8U)
static u8 position_alarm;
static u32 position_alarm_seen;

/* CAL EMPTY uses nine complete sweeps, at least seven consistent samples
   per sensor. Its background replacements are applied together, in RAM. */
#define CAL_SWEEPS 9
#define CAL_MIN_AGREE 7
#define CAL_DEVIATION_MM 10

static int measured_background[4];
static int empty_samples[4][CAL_SWEEPS];
static u8 cal_step;  /* 0 idle, 1 skip the partial sweep, 2+ collect */

static int empty_estimate(u8 sensor)
{
    const SiteCorridor *c = &site_corridors[sensor];
    int sorted[CAL_SWEEPS], count = 0, agree = 0;
    int i, j, mm, median;
    int farthest_echo = c->length_mm - c->offset_mm;
    if (sensor == 2 && farthest_echo >= SITE_S3_IGNORE_FROM_MM)
        farthest_echo = SITE_S3_IGNORE_FROM_MM - 1;
    for (i = 0; i < CAL_SWEEPS; ++i) {
        mm = empty_samples[sensor][i];
        /* A nearer "empty" reflector would hide part of the mapped path. */
        if (mm < farthest_echo + c->margin_mm || mm > SITE_RANGE_MAX_MM) continue;
        for (j = count; j > 0 && sorted[j - 1] > mm; --j)
            sorted[j] = sorted[j - 1];
        sorted[j] = mm;
        ++count;
    }
    if (count < CAL_MIN_AGREE) return 0;
    median = sorted[count / 2];
    for (i = 0; i < count; ++i)
        if (abs(sorted[i] - median) <= CAL_DEVIATION_MM) ++agree;
    return agree >= CAL_MIN_AGREE ? median : 0;
}

static void collect_background(void)
{
    int next[4], i;
    char reply[80];
    if (cal_step == 1) {
        ++cal_step;
        return;
    }
    for (i = 0; i < 4; ++i) empty_samples[i][cal_step - 2] = raw[i];
    if (++cal_step < CAL_SWEEPS + 2) return;
    cal_step = 0;
    for (i = 0; i < 4; ++i) {
        next[i] = empty_estimate((u8)i);
        if (!next[i]) {
            sprintf(reply, "ERR CAL EMPTY S%d\r\n", i + 1);
            serial_send(PC_PORT, reply);
            return;
        }
    }
    memcpy(measured_background, next, sizeof(next));
    sprintf(reply, "OK CAL EMPTY %d,%d,%d,%d\r\n", next[0], next[1], next[2], next[3]);
    serial_send(PC_PORT, reply);
}

static int usable(int mm)
{
    return SITE_RANGE_MIN_MM > 0 && SITE_RANGE_MAX_MM >= SITE_RANGE_MIN_MM &&
           mm >= SITE_RANGE_MIN_MM && mm <= SITE_RANGE_MAX_MM;
}

static void room_reading(int mm)
{
    static enum RoomSensor pending;
    static u8 successive;
    enum RoomSensor next;
    room_near = mm >= SITE_RANGE_MIN_MM && mm <= SITE_ROOM_NEAR_MM;
    if (mm >= SITE_RANGE_MIN_MM) {
        next = room_near ? ROOM_DETECTED : ROOM_CLEAR;
    } else if (mm == -1 && room_sensor != ROOM_UNKNOWN && !strcmp(room_echo, "NO_RISE")) {
        next = ROOM_CLEAR;
    } else {
        /* Preserve the last confirmed state on a capture fault. At startup,
           missing echoes alone cannot establish whether the sensor works. */
        successive = 0;
        return;
    }
    if (next != pending) {
        pending = next;
        successive = 0;
    }
    if (successive < SITE_ROOM_SAMPLES && ++successive == SITE_ROOM_SAMPLES && room_sensor != next) {
        room_sensor = next;
        status_dirty = 1;
    }
    if (room_sensor == ROOM_DETECTED && next == ROOM_DETECTED) room_hit_mm = mm;
}

static int candidate(u8 i, Position *point)
{
    const SiteCorridor *c = &site_corridors[i];
    int background = measured_background[i] ? measured_background[i] : c->background_mm;
    int along;
    if (!usable(raw[i]) || raw[i] > background - c->margin_mm) return 0;
    if (i == 2 && raw[i] >= SITE_S3_IGNORE_FROM_MM) return 0;
    along = raw[i] + c->offset_mm;
    if (along < c->route_min_mm - SITE_ENDPOINT_TOL_MM ||
        along > c->length_mm + SITE_ENDPOINT_TOL_MM) return 0;
    if (along < c->route_min_mm) along = c->route_min_mm;
    if (along > c->length_mm) along = c->length_mm;
    point->corridor = i + 1;
    point->x = c->x_mm + c->dx * along;
    point->y = c->y_mm + c->dy * along;
    point->time = measured_at[i];
    return 1;
}

static int locate_all(u32 now, Position points[SITE_TRACK_COUNT])
{
    Position p, *last;
    int i, count = 0;
    for (i = 0; i < SITE_TRACK_COUNT; ++i) {
        if (now - measured_at[i] > SWEEP_MS || !candidate((u8)i, &p)) continue;
        last = count ? &points[count - 1] : 0;
        /* Two adjacent echoes at their shared corner may be one target. */
        if (last && p.corridor == last->corridor + 1 &&
            abs(p.x - last->x) <= SITE_CORNER_TOL_MM && abs(p.y - last->y) <= SITE_CORNER_TOL_MM) {
            if (site_corridors[i].dx == 0) last->x = p.x;
            else last->y = p.y;
            last->time = now;
        } else {
            points[count++] = p;
        }
    }
    return count;
}

static void send_ranges(u8 port)
{
    char line[40];
    sprintf(line, "R,%d,%d,%d,%d,%d\r\n", raw[0], raw[1], raw[2], raw[3], raw[4]);
    serial_send(port, line);
}

static void update_position_alarm(const Position *points, int count, u32 now)
{
    u8 in_zone = 0, saw_corridor = 0, active;
    int i;
    for (i = 0; i < count; ++i) {
        const Position *p = &points[i];
        if (p->corridor == 2) saw_corridor = 1;
        if (p->x >= SITE_DANGER_LEFT_MM && p->x <= SITE_DANGER_RIGHT_MM &&
            p->y >= SITE_DANGER_TOP_MM && p->y <= SITE_DANGER_BOTTOM_MM) in_zone = 1;
    }
    if (in_zone) position_alarm_seen = now;
    active = in_zone || (position_alarm && !saw_corridor && now - position_alarm_seen < 2U * SWEEP_MS);
    if (active != position_alarm) {
        position_alarm = active;
        status_dirty = 1;
    }
}

static void send_room_echo(void)
{
    char line[40];
    sprintf(line, "D,%s,%d\r\n", room_echo, room_sensor == ROOM_DETECTED ? room_hit_mm : 0);
    serial_send(DISPLAY_PORT, line);
}

static void send_position(u32 now)
{
    char line[80];
    char *tail;
    Position points[SITE_TRACK_COUNT], p = {0,0,0,0};
    int count = 0, i;
    p.time = now;
    if (cal_step) collect_background();
    else count = locate_all(now, points);
    update_position_alarm(points, count, now);
    tail = line + sprintf(line, "M,%lu,%lu,%d", ++sequence, now, count);
    for (i = 0; i < count; ++i)
        tail += sprintf(tail, ",%d,%d,%d", points[i].corridor, points[i].x, points[i].y);
    strcpy(tail, "\r\n");
    serial_send(DISPLAY_PORT, line);
    if (count == 1) p = points[0]; /* Legacy single-position readers. */
    sprintf(line, "P,%lu,%lu,%d,%d,%d,%d\r\n", sequence, p.time,
            p.corridor, p.x, p.y, p.corridor != 0);
    serial_send(DISPLAY_PORT, line);
    send_ranges(DISPLAY_PORT);
    send_room_echo();
}

static void send_status(void)
{
    char line[64];
    const char *door = room_sensor == ROOM_DETECTED ? "CLOSED" : room_sensor == ROOM_CLEAR ? "OPEN" : "UNSET";
    const char *alarm = position_alarm || room_sensor == ROOM_DETECTED ? "ACTIVE" : room_sensor == ROOM_CLEAR ? "CLEAR" : "UNKNOWN";
    sprintf(line,"S,%s,%s,%s\r\n", commands[command], alarm, door);
    if (serial_send(DISPLAY_PORT, line)) status_dirty = 0;
}

static void operator_line(char *text, u32 now)
{
    int i;
    if (!strcmp(text, "STREAM S1") || !strcmp(text, "STREAM OFF")) {
        stream_s1 = !strcmp(text, "STREAM S1");
        serial_send(PC_PORT, stream_s1 ? "OK STREAM S1\r\n" : "OK STREAM OFF\r\n");
        return;
    }
    if (strcmp(text, "RAW") == 0) {
        send_ranges(PC_PORT);
        return;
    }
    if (strcmp(text, "ALARM") == 0) {
        char reply[64];
        u8 pins = alarm_gpio_levels();
        sprintf(reply, "ALARM Z1=%d Z2=%d PC0=%d PC1=%d PC2=%d PC3=%d\r\n",
                !!(alarm_armed & ALARM_ZONE_1), !!(alarm_armed & ALARM_ZONE_2),
                !!(pins & GPIO_Pin_0), !!(pins & GPIO_Pin_1),
                !!(pins & GPIO_Pin_2), !!(pins & GPIO_Pin_3));
        serial_send(PC_PORT, reply);
        return;
    }
    if (strcmp(text, "S5") == 0) {
        char reply[64];
        const char *room = room_sensor == ROOM_DETECTED ? "HIT" : room_sensor == ROOM_CLEAR ? "CLEAR" : "UNSET";
        sprintf(reply, "S5 RAW=%d ECHO=%s ROOM=%s\r\n", raw[4], room_echo, room);
        serial_send(PC_PORT, reply);
        return;
    }
    if (strcmp(text, "CAL EMPTY") == 0) {
        if (cal_step) serial_send(PC_PORT, "BUSY CAL EMPTY\r\n");
        else {
            cal_step = 1;
            serial_send(PC_PORT, "CAL EMPTY START\r\n");
        }
        return;
    }
    for (i = SAFE; i <= ARRIVED; ++i) {
        if (!strcmp(text, commands[i])) {
            command = (enum Command)i;
            blink_start = now;
            status_dirty = 1;
            serial_send(PC_PORT, "OK\r\n");
            return;
        }
    }
    serial_send(PC_PORT, "ERR COMMAND\r\n");
}

static void handle_serial(u32 now)
{
    char line[LINE_CAPACITY];
    if (serial_line(PC_PORT, line)) operator_line(line, now);
    if (serial_line(DISPLAY_PORT, line)) {
        if (!strcmp(line, "READY")) status_dirty = 1;
        else if (!strcmp(line, "ERROR")) serial_send(PC_PORT, "ERR DISPLAY\r\n");
        /* ACK is informational. Display silence never holds up acquisition. */
    }
}

static void outputs(u32 now)
{
    char key = keypad_key(now);
    u8 lit = ((now - blink_start) / 500U) % 2 == 0;
    u8 play_room;
    leds_set(command == SAFE || command == ARRIVED ||
             ((command == CAUTION || command == DANGER) && lit),
             command == ARRIVED || (command == DANGER && lit));
    if (key == '0' && held_key != key && command == ARRIVED && servo_ready() && !door_opened) {
        servo_open();
        door_opened = 1;
        status_dirty = 1;
    }
    if (key != held_key || now - beep_started >= ECHO_BEEP_MS) echo_beep = 0;
    held_key = key;
    alarm_armed ^= alarm_button_presses(now);
    alarm_leds_set(alarm_armed);

    /* Require a current close echo even if the debounced marker is still visible. */
    play_room = (alarm_armed & ALARM_ZONE_2) && room_sensor == ROOM_DETECTED && room_near;
    if (play_room && !room_alarm_playing) room_alarm_started = now;
    room_alarm_playing = play_room;
    if (play_room) {
        const u32 phase = (now - room_alarm_started) % 1000U;
        /* Three rapid high-low-high pulses, then a pause. Keep the gaps quiet. */
        piezo_set(phase < 600U && phase % 200U < 120U ? (phase / 200U == 1U ? 2200U : 3000U) : 0U);
    } else {
        piezo_set(((alarm_armed & ALARM_ZONE_1) && position_alarm) || echo_beep ? ZONE_TONE_HZ : 0U);
    }
}

static void sample(u32 now)
{
    static const u8 order[8] = {4,0,4,1,4,2,4,3};
    static u8 slot, waiting;
    static u32 started;
    static u8 first = 1;
    int mm;
    u8 sensor = order[slot];
    if (waiting) {
        if (!echo_result(now - started, &mm)) return;
        raw[sensor] = mm;
        measured_at[sensor] = now;
        if (sensor == 0 && stream_s1) {
            char line[32];
            if (mm < 0) serial_send(PC_PORT, "S1 NO ECHO\r\n");
            else {
                sprintf(line, "S1 %d mm\r\n", mm);
                serial_send(PC_PORT, line);
            }
        }
        if (held_key == '1' + sensor && mm > 0) {
            beep_started = now;
            echo_beep = 1;
        }
        if (sensor == 4) {
            enum RoomSensor before = room_sensor;
            room_echo = echo_diagnostic();
            room_reading(mm);
            if (room_sensor != before) send_room_echo();
        }
        if (slot == 7) send_position(now);
        waiting = 0;
        slot = (slot + 1) & 7;
    } else if (first || now - started >= SLOT_MS) {
        started = now;
        first = 0;
        echo_start(sensor);
        waiting = 1;
    }
}

int main(void)
{
    u32 now, reported = 0;
    Init_STM32F103();
    station_hardware_init();
    for (;;) {
        now = station_ms;
        sample(now);
        handle_serial(now);
        outputs(now);
        if (status_dirty || now - reported >= 500) {
            send_status();
            reported = now;
        }
    }
}

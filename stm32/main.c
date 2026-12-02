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
static u8 door_opened, alarm_on;
static char held_key;
static u8 echo_beep;
static u32 beep_started;
#define ECHO_BEEP_MS 40U
enum Alarm { UNKNOWN, CLEAR, ACTIVE, FAULT, ACTIVE_FAULT };
static const char *const alarms[] = {"UNKNOWN","CLEAR","ACTIVE","FAULT","ACTIVE_FAULT"};
static enum Alarm alarm;
static int raw[SENSOR_COUNT] = {-1,-1,-1,-1,-1};
static u32 measured_at[SENSOR_COUNT], sequence, blink_start;
static u8 status_dirty = 1;
static u8 stream_s1;

typedef struct { int corridor, x, y; u32 time; } Position;
static Position previous;
#define SWEEP_MS (SLOT_MS * 8U)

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
    for (i = 0; i < CAL_SWEEPS; ++i) {
        mm = empty_samples[sensor][i];
        /* A nearer "empty" reflector would hide part of the requested path. */
        if (mm < c->length_mm - c->offset_mm + c->margin_mm ||
            mm > SITE_RANGE_MAX_MM) continue;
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

static void hazard_reading(int mm)
{
    static int successive;
    enum Alarm before = alarm;
    int qualified;
    if (SITE_HAZARD_SAMPLES <= 0 || !usable(SITE_HAZARD_ON_MM) ||
        !usable(SITE_HAZARD_OFF_MM) || SITE_HAZARD_ON_MM >= SITE_HAZARD_OFF_MM) {
        alarm = UNKNOWN;
        return;
    }
    if (!usable(mm)) {
        successive = 0;
        alarm = alarm_on ? ACTIVE_FAULT : FAULT;
    } else {
        qualified = alarm_on ? mm >= SITE_HAZARD_OFF_MM : mm <= SITE_HAZARD_ON_MM;
        if (qualified) {
            if (++successive >= SITE_HAZARD_SAMPLES) {
                alarm_on = !alarm_on;
                successive = 0;
            }
        } else successive = 0;
        if (alarm_on) alarm = ACTIVE;
        else if (mm >= SITE_HAZARD_OFF_MM || before == CLEAR || before == ACTIVE) alarm = CLEAR;
        else alarm = UNKNOWN; /* Valid echo, but no confirmed proximity state yet. */
    }
    if (before != alarm) status_dirty = 1;
}

static int candidate(u8 i, Position *point)
{
    const SiteCorridor *c = &site_corridors[i];
    int background = measured_background[i] ? measured_background[i] : c->background_mm;
    int along;
    if (!usable(raw[i]) || raw[i] > background - c->margin_mm) return 0;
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

static Position locate(u32 now)
{
    Position unknown = {0,0,0,0}, selected, p;
    int i, count = 0;
    u32 elapsed, distance, allowed;
    int remember = previous.corridor, corner_x, corner_y;
    unknown.time = now;
    if (now - previous.time > SWEEP_MS * 2) remember = 0;
    for (i = 0; i < 4; ++i) {
        if (now - measured_at[i] > SWEEP_MS || !candidate((u8)i, &p)) continue;
        if (++count == 1) {
            selected = p;
            continue;
        }
        /* Adjacent route axes cross at their one common corner. Two estimates
           must both reach it; agreeing on just one coordinate is insufficient. */
        if (count != 2 || p.corridor != selected.corridor + 1 ||
            abs(p.x - selected.x) > SITE_CORNER_TOL_MM ||
            abs(p.y - selected.y) > SITE_CORNER_TOL_MM) return unknown;
        corner_x = site_corridors[i].dx == 0 ? p.x : selected.x;
        corner_y = site_corridors[i].dy == 0 ? p.y : selected.y;
        if (remember == p.corridor) selected.corridor = p.corridor;
        selected.x = corner_x;
        selected.y = corner_y;
        selected.time = now;
    }
    if (!count) return unknown;
    if (remember) {
        if (abs(selected.corridor - remember) > 1) return unknown;
        if (SITE_MAX_SPEED_MM_S > 0 && SITE_MAX_SPEED_MM_S <= 65535 &&
            SITE_POSITION_ERROR_MM >= 0 && SITE_POSITION_ERROR_MM <= 32500) {
            elapsed = selected.time - previous.time;
            distance = abs(selected.x - previous.x) + abs(selected.y - previous.y);
            allowed = elapsed * (u32)SITE_MAX_SPEED_MM_S / 1000 +
                      2UL * SITE_POSITION_ERROR_MM;
            if (distance > allowed) return unknown;
        }
    }
    previous = selected;
    return selected;
}

static void send_position(u32 now)
{
    char line[80];
    Position p = {0,0,0,0};
    if (cal_step) {
        p.time = now;
        collect_background();
    } else p = locate(now);
    sprintf(line, "P,%lu,%lu,%d,%d,%d,%d\r\n", ++sequence, p.time,
            p.corridor, p.x, p.y, p.corridor != 0);
    serial_send(DISPLAY_PORT, line);
}

static void send_status(void)
{
    char line[64];
    const char *door = servo_ready() ? (door_opened ? "OPEN" : "CLOSED") : "UNSET";
    sprintf(line,"S,%s,%s,%s\r\n", commands[command], alarms[alarm], door);
    if (serial_send(DISPLAY_PORT, line)) status_dirty = 0;
}

static void operator_line(char *text, u32 now)
{
    int i;
    char out[80];
    if (!strcmp(text, "STREAM S1") || !strcmp(text, "STREAM OFF")) {
        stream_s1 = !strcmp(text, "STREAM S1");
        serial_send(PC_PORT, stream_s1 ? "OK STREAM S1\r\n" : "OK STREAM OFF\r\n");
        return;
    }
    if (strcmp(text, "RAW") == 0) {
        sprintf(out, "R,%d,%d,%d,%d,%d\r\n",raw[0],raw[1],raw[2],raw[3],raw[4]);
        serial_send(PC_PORT, out);
        return;
    }
    if (strcmp(text, "CAL EMPTY") == 0) {
        if (cal_step) serial_send(PC_PORT, "BUSY CAL EMPTY\r\n");
        else {
            cal_step = 1;
            previous.corridor = 0;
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
    piezo_set(alarm_on || echo_beep);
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
        if (sensor == 4) hazard_reading(mm);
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

#ifndef SITE_PROFILE_H
#define SITE_PROFILE_H

/* Nominal v6 layout, shared by STM32 and ESP32. Origin: upper-left corner
   of the floor, +x right and +y down, units mm. Sensor height is nominally
   60 mm (80 mm walls, centers 20 mm below top); horizontal beams give XY. */
typedef struct {
    int x_mm, y_mm;             /* sensor origin in the model */
    int dx, dy;                 /* (1,0), (-1,0), (0,1), or (0,-1) */
    int length_mm, offset_mm;   /* far route endpoint; echo face to center */
    int background_mm, margin_mm; /* nominal empty echo; clearance from it */
    int route_min_mm;           /* near route endpoint, along sensor axis */
} SiteCorridor;

/* Offsets assume an axis-aligned 50 x 50 mm target. Backgrounds are design
   estimates to the opposite wall (closed door for S4), not observed echoes.
   CAL EMPTY substitutes measured backgrounds in STM32 RAM until reset. */
#define SITE_TRACK_COUNT 4
#define SITE_START_X_MM 280
#define SITE_START_Y_MM 90
#define SITE_START_RADIUS_MM 20

static const SiteCorridor site_corridors[SITE_TRACK_COUNT] = {
    {530,  90, -1,  0, 250, 25, 320, 15, 45}, /* S1 P0--K1 and the sensor end */
    {460, 380,  0, -1, 290, 25, 360, 15, 70}, /* S2 K1--K2 */
    { 20, 310,  1,  0, 485, 25, 510, 15, 45}, /* S3 across the lower aisle */
    { 90, 380,  0, -1, 180, 25, 242, 15, 45}  /* S4 K3--D and the sensor end */
};

/* Trial tolerances. Compare against ruler/RAW readings on the actual model. */
#define SITE_ENDPOINT_TOL_MM     10
#define SITE_CORNER_TOL_MM       15
/* On this installation S3 receives an empty-corridor wall echo at 164 mm.
   Stop mapping at the near edge of the observed reflection band. */
#define SITE_S3_IGNORE_FROM_MM   150

/* v6 danger rectangle, with y measured down from the top of the map. */
#define SITE_DANGER_LEFT_MM      390
#define SITE_DANGER_RIGHT_MM     530
#define SITE_DANGER_TOP_MM       160
#define SITE_DANGER_BOTTOM_MM    230
#define SITE_CRITICAL_TOP_MM     185
#define SITE_CRITICAL_BOTTOM_MM  215

/* S5 is inside ROOM and points toward the door. */
#define SITE_DOOR_SENSOR_X_MM    25
#define SITE_DOOR_SENSOR_Y_MM    40
#define SITE_DOOR_X_MM           90
#define SITE_DOOR_Y_MM           128
#define SITE_ROOM_NEAR_MM        50
#define SITE_ROOM_SAMPLES        2

#define SITE_RANGE_MIN_MM        20  /* HC-SR04P near limit */
#define SITE_RANGE_MAX_MM        681 /* ceiling of the model diagonal (mm) */
#define SITE_SERVO_CLOSED_US     0
#define SITE_SERVO_OPEN_US       0
#endif

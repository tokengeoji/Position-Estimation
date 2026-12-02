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
static const SiteCorridor site_corridors[4] = {
    {530,  90, -1,  0, 250, 25, 320, 15, 70}, /* S1 P0--K1 */
    {460, 380,  0, -1, 290, 25, 360, 15, 70}, /* S2 K1--K2 */
    { 20, 310,  1,  0, 440, 25, 510, 15, 70}, /* S3 K2--K3 */
    { 90, 380,  0, -1, 180, 25, 242, 15, 70}  /* S4 K3--D */
};

/* Trial tolerances. Compare against ruler/RAW readings on the actual model. */
#define SITE_ENDPOINT_TOL_MM     10
#define SITE_CORNER_TOL_MM       15

/* S5 faces W07 across a 140 mm corridor. A 50 mm target leaves at most
   90 mm to its near face when fully in the beam; release at 115 mm (half-width clearance). Two consecutive readings debounce each transition. */
#define SITE_RANGE_MIN_MM        20  /* HC-SR04P near limit */
#define SITE_RANGE_MAX_MM        681 /* ceiling of the model diagonal (mm) */
#define SITE_HAZARD_ON_MM        90
#define SITE_HAZARD_OFF_MM       115
#define SITE_HAZARD_SAMPLES      2  /* consecutive qualifying readings */
#define SITE_MAX_SPEED_MM_S      0  /* model's measured maximum travel speed */
#define SITE_POSITION_ERROR_MM   0  /* single measurement error bound */
#define SITE_SERVO_CLOSED_US     0
#define SITE_SERVO_OPEN_US       0
#endif

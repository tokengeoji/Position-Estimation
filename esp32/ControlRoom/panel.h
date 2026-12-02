#pragma once

#include "protocol.h"

struct Marker {
    int x, y, corridor;
    char coordinates[36];
};

struct Screen {
    Marker markers[SITE_TRACK_COUNT];
    int markerCount;
    int roomHitMm;
    bool showStart;
    char location[64], state[72];
};

bool startPanel();
uint32_t panelRefreshCount();
enum class PanelUpdate { Done, Cleared, Failed };
PanelUpdate drawScreen(const Screen &screen, bool clean);
bool locate(const Position &position, int &x, int &y);
void roomObstaclePosition(int distanceMm, int &xMm, int &yMm);

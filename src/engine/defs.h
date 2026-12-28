// Shared constants and small helpers for the Tenebris engine.
#pragma once
#include <cmath>
#include <cstdint>
#include <string>

#include "../common/wad.h"

extern WadSystem g_wad;

constexpr double PI = 3.14159265358979323846;
constexpr double TWO_PI = 2.0 * PI;
constexpr int TICRATE = 35;

// Physics (map units, per tic)
constexpr double FRICTION = 0.90625;
constexpr double GRAVITY = 1.0;
constexpr double MAXMOVE = 30.0;
constexpr double STOPSPEED = 0.0625;
constexpr double MAXSTEP = 24.0;
constexpr double FLOATSPEED = 4.0;
constexpr double VIEWHEIGHT = 41.0;
constexpr double USERANGE = 64.0;
constexpr double MISSILERANGE = 2048.0;
constexpr double MAXRADIUS = 32.0;

constexpr double ONFLOORZ = -1e9;
constexpr double ONCEILINGZ = 1e9;

inline double normAngle(double a) {
    a = std::fmod(a, TWO_PI);
    if (a < 0) a += TWO_PI;
    return a;
}
// Signed difference a-b wrapped to (-PI, PI].
inline double angleDiff(double a, double b) {
    double d = std::fmod(a - b, TWO_PI);
    if (d > PI) d -= TWO_PI;
    if (d <= -PI) d += TWO_PI;
    return d;
}
inline double deg2rad(double d) { return d * PI / 180.0; }
inline double approxDist(double dx, double dy) { return std::sqrt(dx * dx + dy * dy); }

// Gameplay random numbers (0..255) and a separate stream for cosmetic effects.
int P_Random();
int M_Random();
void P_ClearRandom();
uint32_t P_GetRandomState();
void P_SetRandomState(uint32_t s);

void logMsg(const char* fmt, ...);

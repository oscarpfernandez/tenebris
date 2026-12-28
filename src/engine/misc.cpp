#include <cstdarg>
#include <cstdio>

#include "defs.h"

WadSystem g_wad;

static uint32_t s_prnd = 0x1234567u, s_mrnd = 0x89abcdefu;

static inline uint32_t xorshift(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

int P_Random() { return (int)(xorshift(s_prnd) >> 24); }
int M_Random() { return (int)(xorshift(s_mrnd) >> 24); }
void P_ClearRandom() { s_prnd = 0x1234567u; }

void logMsg(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    fflush(stdout);
}

uint32_t P_GetRandomState() { return s_prnd; }
void P_SetRandomState(uint32_t s) { s_prnd = s ? s : 0x1234567u; }

#ifndef ORBIT_PERFORMANCE_PROTOCOL_H
#define ORBIT_PERFORMANCE_PROTOCOL_H
#include "protocol.h"

enum {
    ORBIT_V4_PERFORMANCE_PACKET = ORBIT_PACKET + 10,
    ORBIT_V5_PERFORMANCE_PACKET = ORBIT_PACKET + 11,
    ORBIT_PERFORMANCE_PACKET = ORBIT_PACKET + 14,
    ORBIT_HALF = 8, ORBIT_FREEZE = 16, ORBIT_LIVE_FLAGS = 24,
    ORBIT_TAP = 0, ORBIT_CLEAR = 1, ORBIT_ANSWER = 2, ORBIT_BASS = 3, ORBIT_SCENE = 4,
    ORBIT_AUTOPILOT = 5, ORBIT_CHAIN_RANDOM = 6, ORBIT_CHAIN_PREV = 7, ORBIT_CHAIN_NEXT = 8,
    ORBIT_ACTION_COUNT = 9,
    ORBIT_STATUS_MOTION = 8, ORBIT_STATUS_AUTOPILOT = 16,
    ORBIT_OPTION_ANSWER = 1, ORBIT_OPTION_BASS = 2, ORBIT_OPTION_SCENE = 4,
    ORBIT_LX = 0, ORBIT_LY = 1, ORBIT_RX = 2, ORBIT_RY = 3
};

typedef struct {
    uint8_t flags;
    int8_t axes[4];
    uint8_t actions[ORBIT_ACTION_COUNT];
} OrbitPerformance;

static inline void orbit_encode_performance(uint8_t *data, const OrbitPerformance *p)
{
    data[16] = p->flags;
    for (int i = 0; i < 4; ++i) data[17+i] = (uint8_t)(p->axes[i] + 127);
    for (int i = 0; i < ORBIT_ACTION_COUNT; ++i) data[21+i] = p->actions[i];
}

static inline int orbit_decode_performance(OrbitPerformance *p, const uint8_t *data, int size, int kind)
{
    if (size != ORBIT_PERFORMANCE_PACKET && size != ORBIT_V5_PERFORMANCE_PACKET && size != ORBIT_V4_PERFORMANCE_PACKET) return 0;
    const unsigned allowed = kind == ORBIT_STATE ? (unsigned)ORBIT_LIVE_FLAGS : size >= ORBIT_V5_PERFORMANCE_PACKET ? 31u : 7u;
    if (data[16] & ~allowed) return 0;
    for (int i = 0; i < 4; ++i) {
        if (data[17+i] == 255) return 0;
        p->axes[i] = (int8_t)((int)data[17+i] - 127);
    }
    p->flags = data[16];
    for (int i = 0; i < ORBIT_ACTION_COUNT; ++i) p->actions[i] = 21+i < size ? data[21+i] : 0;
    return 1;
}
#endif

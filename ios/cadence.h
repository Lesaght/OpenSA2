#pragma once
#include <stdint.h>

// Track actual guest ticks already simulated, including the last drawn one.
// Fractional debt survives until a whole extra 60 Hz update is due. Long loads
// and app suspension reset the clock, so resuming never fast-forwards gameplay.
static inline int ios_stage_ticks(int64_t *debt, uint64_t wall_ns, int previous,
                                  uint64_t tick_ns, int cap) {
    if (!tick_ns || previous < 1 || wall_ns > 120000000ull) {
        *debt = 0;
        return 1;
    }
    const int64_t tick = (int64_t)tick_ns;
    *debt += (int64_t)wall_ns - previous * tick;
    if (*debt < -tick) *debt = -tick;
    if (*debt > cap * tick) *debt = cap * tick;
    if (*debt < tick) return 1;
    const int n = 1 + (int)(*debt / tick);
    return n > cap ? cap : n;
}

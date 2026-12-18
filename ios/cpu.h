#pragma once
// ARM64 execution backend for the build-time decoded i386 image. Never maps
// executable memory. Native calls share the original OpenSA2 runtime's ABI.
#include "sa2_call.h"
#include "sa2_trap.h"
#include "sa2_imports.h"
#include "sa2_threads.h"
#include "guest_memory.h"
#include "remill_runtime.h"
#include "function_table.h"
#include "opcodes.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cfenv>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>

using u = uint32_t;
using b = uint8_t;
using q = uint64_t;
struct Op {
    uint16_t code;
    b len, a, d, c, base, index, scale, mode, size, width;
    u disp, imm;
};
static_assert(sizeof(Op) == 20);

constexpr u start = 0x401000, end = 0x872e00;
union Vec {
    b bytes[16];
    uint16_t w[8];
    short sw[8];
    u dw[4];
    q qw[2];
    float f[4];
    double df[2];
};
struct Cpu {
    sa2_cpu_state_t state;
    double st[8];
    Vec v[16];
};

[[noreturn]] void fault(u pc, u a, const char* reason);
template <class T> static inline T load(u addr, u pc) {
    if (addr < 4096 || addr > SA2_GUEST_END - sizeof(T))
        fault(pc, addr, "read");
    T t;
    memcpy(&t, sa2_guest.base + addr, sizeof t);
    return t;
}
template <class T> static inline void store(u addr, T x, u pc) {
    if (addr < 4096 || addr > SA2_GUEST_END - sizeof(T))
        fault(pc, addr, "write");
    memcpy(sa2_guest.base + addr, &x, sizeof x);
}
constexpr u CF = 1, PF = 4, AF = 16, ZF = 64, SF = 128, DF = 1024, OF = 2048;
static inline u flags(u x, u sign) {
    return (x ? 0 : ZF) | ((x & sign) ? SF : 0) | (__builtin_parity(x & 255) ? 0 : PF);
}
static inline u maskof(u size) { return size == 1 ? 255 : size == 2 ? 65535 : ~0u; }
static inline int sext(u x, u size) { return size == 1 ? (int8_t)x : size == 2 ? (int16_t)x : (int)x; }
static inline int width(b r) { return r < 21 ? 1 : r < 37 ? 2 : 4; }
static inline int vi(b r) { return r >= 225 ? r - 225 : r - 77 + 8; }

using HotBlock = q (*)(Cpu &,u &,u);
extern HotBlock hotPages[0x9000];
extern b hotEntries[end-start];
void initHot();

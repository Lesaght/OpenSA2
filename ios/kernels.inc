// Bridge ARM64 math and audio kernels to the same register slots that the
// OpenSA2 Android fast-double build uses. If a kernel rejects an input,
// its __real_ callback asks the execution loop to run the original body.
extern "C" const int sa2_f80_state_double = 1;
#define KERNELS(X)                                                                                           \
    X(426cc0)                                                                                                \
    X(424ff0) X(426e40) X(42aab0) X(42ac30) X(427470) X(4274e0) X(4275b0) X(427680) X(842500) X(843400)      \
        X(843460) X(8418b0)
#define KERNEL_DECL(va)                                                                                      \
    extern "C" void *__wrap_sub_##va(void *, u, void *);                                                     \
    extern "C" void *__real_sub_##va(void *state, u, void *) { return state; }
KERNELS(KERNEL_DECL)
static bool nativeKernel(Cpu &cpu, u &pc, u &f) {
    sa2_lifted_fn fn;
    switch (pc) {
#define KERNEL_CASE(va)                                                                                      \
    case 0x##va:                                                                                             \
        fn = __wrap_sub_##va;                                                                                \
        break;
        KERNELS(KERNEL_CASE)
    default:
        return false;
    }
    alignas(16) b slots[2816] = {};
    constexpr int regs[] = {2216, 2248, 2264, 2232, 2312, 2328, 2280, 2296};
    constexpr int flagBits[] = {0, 2, 4, 6, 7, 10, 11};
    constexpr int statusBits[] = {8, 9, 10, 14, 5, 4, 3, 2, 1, 0};
    auto &s = cpu.state;
    for (int j = 0; j < 8; j++) {
        memcpy(slots + regs[j], s.gpr + j, 4);
        memcpy(slots + 2486 + 16 * j, cpu.st + j, 8);
    }
    for (int j = 0; j < 7; j++)
        slots[2065 + 2 * j] = (f >> flagBits[j]) & 1;
    for (int j = 0; j < 10; j++)
        slots[2737 + 2 * j] = (s.x87_sw >> statusBits[j]) & 1;
    memcpy(slots + 2768, &s.x87_cw, 2);
    memcpy(slots + 2770, &s.x87_sw, 2);
    memcpy(slots + 2472, &pc, 4);
    if (fn(slots, pc, nullptr))
        return false;
    for (int j = 0; j < 8; j++) {
        memcpy(s.gpr + j, slots + regs[j], 4);
        memcpy(cpu.st + j, slots + 2486 + 16 * j, 8);
    }
    memcpy(&pc, slots + 2472, 4);
    memcpy(&s.x87_sw, slots + 2770, 2);
    for (int j = 0; j < 7; j++)
        f = (f & ~(1u << flagBits[j])) | (slots[2065 + 2 * j] << flagBits[j]);
    for (int j = 0; j < 10; j++)
        s.x87_sw = (s.x87_sw & ~(1u << statusBits[j])) | (slots[2737 + 2 * j] << statusBits[j]);
    return true;
}
extern "C" void *sub_41d490(void *s, u pc, void *m) { return run(s, pc, m); }
#define HOOKS(X) X(441ef0) X(43ce20) X(441ba0) X(77dd10) X(434515) X(4395c0) X(4436a0) X(426760)
#define HOOK_DECL(va)                                                                                        \
    extern "C" void *__wrap_sub_##va(void *, u, void *);                                                     \
    extern "C" void *__real_sub_##va(void *s, u pc, void *m) { return __real_sub_434160(s, pc, m); }
HOOKS(HOOK_DECL)
static sa2_lifted_fn hook(u pc) {
    switch (pc) {
#define HOOK_CASE(va)                                                                                        \
    case 0x##va:                                                                                             \
        return __wrap_sub_##va;
        HOOKS(HOOK_CASE)
        HOOK_CASE(434160)
    default:
        return nullptr;
    }
}

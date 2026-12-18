#include "cpu.h"
#include "compare.h"
#include "music.h"
#include "f80.inc"
static const Op *ops;
static void *run(void *, u, void *);
extern "C" {
void sa2_cpu_state_reset(sa2_cpu_state_t *s) {
    *s = {};
    s->x87_cw = 0x7f;
    s->mxcsr = 0x1f80;
    s->eflags = 0x202;
    s->fs_base = SA2_GUEST_TEB_BASE;
}
void *sa2_rt_state_alloc() { return calloc(1, sizeof(Cpu)); }
void sa2_rt_state_free(void *s) { free(s); }
u sa2_rt_state_size() { return sizeof(Cpu); }
void sa2_rt_state_load(void *s, const sa2_cpu_state_t *in) {
    auto &cpu = *(Cpu *)s;
    cpu = {};
    cpu.state = *in;
    fesetround(sa2_rt_round_from_cw(in->x87_cw));
}
void sa2_rt_state_store(const void *s, sa2_cpu_state_t *out) { *out = ((const Cpu *)s)->state; }
u sa2_rt_get_gpr(const void *s, int i) { return ((const Cpu *)s)->state.gpr[i]; }
void sa2_rt_set_gpr(void *s, int i, u a) { ((Cpu *)s)->state.gpr[i] = a; }
uint16_t sa2_rt_get_cw(const void *s) { return ((const Cpu *)s)->state.x87_cw; }
void sa2_rt_set_cw(void *s, uint16_t v) { ((Cpu *)s)->state.x87_cw = v; }
int sa2_rt_round_from_cw(uint16_t cw) {
    static int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    return modes[(cw >> 10) & 3];
}
int sa2_rt_get_host_round() { return fegetround(); }
void sa2_rt_set_host_round(int m) { fesetround(m); }
u sa2_ft_generated_count() { return 0; }
int sa2_ft_register_generated() { return 0; }
void *ios_entry(void *s, u pc, void *m) { return run(s, pc, m); }
}
[[noreturn]] void fault(u pc, u a, const char *reason) {
    fprintf(stderr, "i386 %08x %s %08x\n", pc, reason, a);
    sa2_trap_note("%s %08x at %08x", reason, a, pc);
    sa2_trap_raise(SA2_TRAP_FAULT, pc);
}
extern "C" void *__wrap_sub_434160(void *, u, void *);
extern "C" void *sub_427ef0(void *s, u pc, void *m) { return run(s, pc, m); }
extern "C" void *__real_sub_434160(void *s, u pc, void *m) {
    u sp = sa2_rt_get_gpr(s, 4), ret = load<u>(sp, pc);
    store(sp, u(SA2_CALL_SENTINEL), pc);
    run(s, pc, m);
    sa2_rt_set_gpr(s, 8, ret);
    return m;
}
#include "kernels.inc"
static void *run(void *raw, u pc, void *mem) {
    Cpu &cpu = *(Cpu *)raw;
    auto &s = cpu.state;
    auto r = s.gpr;
    auto &ax = r[0], &cx = r[1], &dx = r[2], &sp = r[4], &si = r[6], &di = r[7];
    u f = s.eflags;
    auto st = cpu.st;
    auto fpPush = [&](double v) {
        for (int j = 7; j; j--)
            st[j] = st[j - 1];
        st[0] = v;
    };
    auto fpPop = [&]() {
        for (int j = 1; j < 8; j++)
            st[j - 1] = st[j];
    };
    auto fpCmp = [&](double a, double d) {
        s.x87_sw = (s.x87_sw & ~0x4500) | (a < d ? 0x100 : a == d ? 0x4000 : a > d ? 0 : 0x4500);
    };
    auto dispatchCall = [&]() {
            if (auto fn = hook(pc)) {
                s.eflags = f;
                r[8] = pc;
                fn(raw, pc, mem);
                pc = r[8];
                f = s.eflags;
            } else
                nativeKernel(cpu, pc, f);
    };
    for (;;) {
        if (pc < start || pc >= end) {
            s.eflags = f;
            r[8] = pc;
            if (pc == SA2_CALL_SENTINEL)
                return mem;
            u ret = load<u>(sp, pc);
            sa2_ft_dispatch(pc, raw, pc, mem);
            pc = ret;
            f = s.eflags;
            continue;
        }
        if (pc == 0x427ee0) {
            u op = load<u>(ax + 4, pc);
            sa2_sched_poll(!op || load<b>(op + 12, pc), "AsynDo");
        }
        // This build's music manager uses the same stream player for BGM
        // and jingles. Preserve its polling/timing, routing just looping
        // music to the host. See runtime/tweaks/volume-levels.c.
#ifndef HOST_TEST
        if (pc>=0x439290 && pc<=0x443020) {
            switch(pc) {
            case 0x439290: {
                u path=load<u>(sp+4,pc);
                if(load<u>(sp,pc)==0x442a8c && path>=4096 && path<=SA2_GUEST_END-128 &&
                   memchr(sa2_guest.base+path,0,128))
                    music::start(reinterpret_cast<const char*>(sa2_guest.base+path));
                else music::stop();
                break;
            }
            case 0x43945e: // Initial volume of the looping stream, slot 0.
                if (load<u>(sp+12,pc)!=0)break;
                [[fallthrough]];
            case 0x439519: // Per-track level and fades.
                if (music::gain(load<float>(sp,pc)))store<float>(sp,0.f,pc);
                break;
            case 0x4393e0: case 0x439470:
                if(!load<u>(sp+4,pc))music::stop();
                break;
            case 0x442f70: music::stop();break;
            case 0x442fdd: music::gamePaused(true);break;
            case 0x443020: music::gamePaused(false);break;
            }
        }
#endif
#ifndef OPENSA2_RUNTIME_ONLY
        if (hotEntries[pc-start]) {
            q next = hotPages[pc>>10](cpu,f,pc);
            pc = u(next);
            if (next >> 32) dispatchCall();
            continue;
        }
#endif
        const Op &i = ops[pc - start];
        const u here = pc;
        pc += i.len;
        u a = i.a, d = i.d, w = i.width, mask = maskof(w), sign = (mask >> 1) + 1;
        u addr = i.disp + (i.base == 8 ? 0 : r[i.base]) + (i.index == 8 ? 0 : r[i.index] * i.scale) +
                 ((i.mode & 4) ? s.fs_base : 0);
        auto rd = [&](u n) __attribute__((always_inline)) -> u {
            if (n >= 37 && n < 45)
                return r[n - 37];
            if (n == 255)
                return i.imm;
            if (n == 254)
                return i.size == 1   ? load<b>(addr, here)
                       : i.size == 2 ? load<uint16_t>(addr, here)
                                     : load<u>(addr, here);
            if (n >= 21 && n <= 28)
                return r[n - 21] & 65535;
            if (n >= 1 && n <= 8)
                return (r[(n - 1) & 3] >> (n > 4 ? 8 : 0)) & 255;
            if (n == 0)
                return 0;
            fault(here, n, "register");
        };
        auto wr = [&](u n, u x) __attribute__((always_inline)) {
            if (n >= 37 && n < 45)
                r[n - 37] = x;
            else if (n == 254) {
                if (i.size == 1)
                    store<b>(addr, x, here);
                else if (i.size == 2)
                    store<uint16_t>(addr, x, here);
                else
                    store(addr, x, here);
            } else if (n >= 21 && n <= 28)
                r[n - 21] = (r[n - 21] & 0xffff0000) | (x & 65535);
            else if (n >= 1 && n <= 8) {
                u &v = r[(n - 1) & 3], shift = n > 4 ? 8 : 0;
                v = (v & ~(255u << shift)) | ((x & 255) << shift);
            } else
                fault(here, n, "write register");
        };
        auto sub = [&](u x, u y, u carry = 0) {
            x &= mask;
            y &= mask;
            u z = (x - y - carry) & mask;
            f = (f & DF) | flags(z, sign) | (x < y || (x == y && carry)) |
                (((x ^ y) & (x ^ z) & sign) ? OF : 0) | ((x ^ y ^ z) & AF);
            return z;
        };
        auto add = [&](u x, u y, u carry = 0) {
            x &= mask;
            y &= mask;
            q t = q(x) + y + carry;
            u z = t & mask;
            f = (f & DF) | flags(z, sign) | (t > mask) | ((~(x ^ y) & (x ^ z) & sign) ? OF : 0) |
                ((x ^ y ^ z) & AF);
            return z;
        };
        auto logic = [&](u z) {
            z &= mask;
            f = (f & DF) | flags(z, sign);
            return z;
        };
        auto push = [&](u x) {
            sp -= 4;
            store(sp, x, here);
        };
        auto pop = [&]() {
            u x = load<u>(sp, here);
            sp += 4;
            return x;
        };
        auto fl = [&]() -> double {
            if (a != 254)
                return st[a - 217];
            if (i.size == 10) {
                sa2_f80 t{};
                if (addr < 4096 || addr > SA2_GUEST_END - 10)
                    fault(here, addr, "fld");
                memcpy(t.b, sa2_guest.base + addr, 10);
                return sa2_f80_to_f64(t);
            }
            return i.size == 4 ? load<float>(addr, here) : load<double>(addr, here);
        };
        auto fi = [&]() -> double {
            return i.size == 2   ? load<short>(addr, here)
                   : i.size == 4 ? load<int>(addr, here)
                                 : double(load<int64_t>(addr, here));
        };
        u x, y, z;
        switch (i.code) {
        case OP_MOV:
        case OP_MOVZX:
            wr(a, rd(d));
            break;
        case OP_MOVSX:
            wr(a, sext(rd(d), d == 254 ? i.size : width(d)));
            break;
        case OP_LEA:
            wr(a, addr);
            break;
        case OP_XCHG:
            x = rd(a);
            wr(a, rd(d));
            wr(d, x);
            break;
        case OP_PUSH:
            push(rd(a));
            break;
        case OP_POP:
            wr(a, pop());
            break;
        case OP_LEAVE:
            sp = r[5];
            r[5] = pop();
            break;
        case OP_CALL:
            x = rd(a);
            push(pc);
            pc = x;
            dispatchCall();
            break;
        case OP_RET:
            pc = pop();
            sp += i.imm;
            break;
        case OP_JMP:
            pc = rd(a);
            break;
        case OP_JECXZ:
            if (!cx)
                pc = i.imm;
            break;
        case OP_LOOP:
            if (--cx)
                pc = i.imm;
            break;
#define COND(name, expr)                                                                                     \
    case OP_J##name:                                                                                         \
        if (expr)                                                                                            \
            pc = i.imm;                                                                                      \
        break;                                                                                               \
    case OP_SET##name:                                                                                       \
        wr(a, !!(expr));                                                                                     \
        break;                                                                                               \
    case OP_CMOV##name:                                                                                      \
        if (expr)                                                                                            \
            wr(a, rd(d));                                                                                    \
        break
#define LESS (!!(f & SF) != !!(f & OF))
            COND(A, !(f & (CF | ZF)));
            COND(AE, !(f & CF));
            COND(B, f & CF);
            COND(BE, f & (CF | ZF));
            COND(E, f & ZF);
            COND(NE, !(f & ZF));
            COND(L, LESS);
            COND(GE, !LESS);
            COND(LE, LESS || (f & ZF));
            COND(G, !LESS && !(f & ZF));
            COND(S, f & SF);
            COND(NS, !(f & SF));
            COND(O, f & OF);
            COND(NO, !(f & OF));
            COND(P, f & PF);
            COND(NP, !(f & PF));
        case OP_ADD:
            wr(a, add(rd(a), rd(d)));
            break;
        case OP_ADC:
            wr(a, add(rd(a), rd(d), f & 1));
            break;
        case OP_SUB:
            wr(a, sub(rd(a), rd(d)));
            break;
        case OP_SBB:
            wr(a, sub(rd(a), rd(d), f & 1));
            break;
        case OP_NEG:
            wr(a, sub(0, rd(a)));
            break;
        case OP_INC:
        case OP_DEC:
            x = f & 1;
            wr(a, i.code == OP_INC ? add(rd(a), 1) : sub(rd(a), 1));
            f = (f & ~1) | x;
            break;
        case OP_CMP:
            sub(rd(a), rd(d));
            break;
        case OP_TEST:
            logic(rd(a) & rd(d));
            break;
        case OP_AND:
            wr(a, logic(rd(a) & rd(d)));
            break;
        case OP_OR:
            wr(a, logic(rd(a) | rd(d)));
            break;
        case OP_XOR:
            wr(a, logic(rd(a) ^ rd(d)));
            break;
        case OP_NOT:
            wr(a, ~rd(a));
            break;
        case OP_SAR:
        case OP_SHR:
        case OP_SHL:
        case OP_SAL:
        case OP_SHLD:
        case OP_SHRD: {
            x = rd(a);
            y = rd(i.c ? i.c : d) & 31;
            if (!y)
                break;
            bool left = i.code == OP_SHL || i.code == OP_SAL || i.code == OP_SHLD;
            z = left ? x << y : i.code == OP_SAR ? u(sext(x, w) >> y) : x >> y;
            if (i.c)
                z |= left ? rd(d) >> (32 - y) : rd(d) << (32 - y);
            wr(a, logic(z));
            f |= left ? !!((x << (y - 1)) & sign) : ((x >> (y - 1)) & 1);
            if ((x ^ z) & sign)
                f |= OF;
            break;
        }
        case OP_ROR:
        case OP_ROL:
        case OP_RCR:
        case OP_RCL: {
            x = rd(a);
            y = rd(d) & 31;
            while (y--) {
                bool l = i.code == OP_ROL || i.code == OP_RCL;
                u c = l ? !!(x & sign) : x & 1;
                u bit = (i.code == OP_ROL || i.code == OP_ROR) ? c : f & 1;
                x = l ? ((x << 1) | bit) & mask : (x >> 1) | (bit * sign);
                f = (f & ~1) | c;
            }
            wr(a, x);
            break;
        }
        case OP_IMUL:
        case OP_MUL: {
            x = rd(i.c ? d : a);
            y = i.c ? i.imm : d ? rd(d) : ax & mask;
            bool sg = i.code == OP_IMUL;
            q t = sg ? q(int64_t(sext(x, w)) * sext(y, w)) : q(x) * y;
            f = (f & DF) | ((sg ? q(sext(u(t), w)) != t : t > mask) ? (CF | OF) : 0);
            if (d)
                wr(a, u(t));
            else if (w == 1)
                wr(21, u(t));
            else {
                wr(w == 2 ? 21 : 37, u(t));
                wr(w == 2 ? 23 : 39, u(t >> (w * 8)));
            }
            break;
        }
        case OP_DIV:
        case OP_IDIV: {
            x = rd(a);
            if (!x)
                fault(here, 0, "divide");
            q t = w == 1 ? ax & 65535 : (q(dx & mask) << (8 * w)) | (ax & mask);
            if (i.code == OP_IDIV) {
                int64_t n = w == 1 ? int16_t(t) : w == 2 ? int32_t(t) : int64_t(t);
                int den = sext(x, w);
                if (n == INT64_MIN && den == -1)
                    fault(here, 0, "overflow");
                y = u(n / den);
                z = u(n % den);
            } else {
                y = u(t / x);
                z = u(t % x);
            }
            wr(w == 1 ? 1 : w == 2 ? 21 : 37, y);
            wr(w == 1 ? 5 : w == 2 ? 23 : 39, z);
            break;
        }
        case OP_CDQ:
            dx = int(ax) >> 31;
            break;
        case OP_CWDE:
            ax = int16_t(ax);
            break;
        case OP_CBW:
            wr(21, int8_t(ax));
            break;
        case OP_BSWAP:
            wr(a, __builtin_bswap32(rd(a)));
            break;
        case OP_BSR:
        case OP_BSF:
            x = rd(d);
            if (x) {
                wr(a, i.code == OP_BSR ? 31 - __builtin_clz(x) : __builtin_ctz(x));
                f &= ~ZF;
            } else
                f |= ZF;
            break;
        case OP_BT:
        case OP_BTS:
        case OP_BTR:
            x = rd(a);
            y = 1u << (rd(d) & 31);
            f = (f & ~1) | !!(x & y);
            if (i.code != OP_BT)
                wr(a, i.code == OP_BTS ? x | y : x & ~y);
            break;
        case OP_CMPXCHG:
            x = rd(a);
            if (!sub(ax & mask, x))
                wr(a, rd(d));
            else
                wr(w == 1 ? 1 : w == 2 ? 21 : 37, x);
            break;
        case OP_XADD:
            x = rd(a);
            wr(a, add(x, rd(d)));
            wr(d, x);
            break;
        case OP_PUSHFD:
            push(f | 0x202);
            break;
        case OP_POPFD:
            f = pop();
            break;
        case OP_SAHF:
            f = (f & ~255) | ((ax >> 8) & 255);
            break;
        case OP_LAHF:
            wr(5, (f & 0xd5) | 2);
            break;
        case OP_CLD:
            f &= ~DF;
            break;
        case OP_STD:
            f |= DF;
            break;
        case OP_CLC:
            f &= ~1;
            break;
        case OP_STC:
            f |= 1;
            break;
        case OP_CPUID:
            if (!ax) {
                ax = 1;
                r[3] = 0x756e6547;
                dx = 0x49656e69;
                cx = 0x6c65746e;
            } else if (ax == 1) {
                ax = 0x6f6;
                r[3] = 0x800;
                cx = 0;
                dx = 0x07888111;
            } else
                ax = cx = dx = r[3] = 0;
            break;
        case OP_RDTSC: {
            q now = sa2_virtual_us() * 3000;
            ax = u(now);
            dx = u(now >> 32);
            break;
        }
        // Iced uses the same mnemonic for the string and SSE2 forms.
        // Treating CMPSD xmm,xmm/m64,imm8 as a string instruction corrupts
        // ESI and EDI in the CRT angle calculation during floor collision.
        case OP_CMPSD:
        case OP_MOVSD:
            if (!implicitStringOperands(a, d))
                goto simd;
            [[fallthrough]];
        case OP_MOVSB:
        case OP_MOVSW:
        case OP_STOSB:
        case OP_STOSW:
        case OP_STOSD:
        case OP_CMPSB:
        case OP_CMPSW:
        case OP_SCASB:
        case OP_SCASW:
        case OP_SCASD:
        case OP_LODSB:
        case OP_LODSW:
        case OP_LODSD: {
            u n = (i.mode & 3) ? cx : 1;
            w = i.size;
            mask = maskof(w);
            sign = (mask >> 1) + 1;
            int delta = f & DF ? -int(w) : w;
            bool move = i.code == OP_MOVSB || i.code == OP_MOVSW || i.code == OP_MOVSD;
            bool sto = i.code == OP_STOSB || i.code == OP_STOSW || i.code == OP_STOSD;
            bool lod = i.code == OP_LODSB || i.code == OP_LODSW || i.code == OP_LODSD;
            bool scan = i.code == OP_SCASB || i.code == OP_SCASW || i.code == OP_SCASD;
            while (n) {
                n--;
                addr = si;
                x = sto || scan ? ax & mask : rd(254);
                addr = di;
                if (move || sto)
                    wr(254, x);
                else if (lod)
                    wr(w == 1 ? 1 : w == 2 ? 21 : 37, x);
                else
                    sub(x, rd(254));
                if (!sto && !scan)
                    si += delta;
                if (!lod)
                    di += delta;
                if (!move && !sto && !lod && !!(f & ZF) != !!(i.mode & 1))
                    break;
            }
            if (i.mode & 3)
                cx = n;
            break;
        }
        case OP_FLD:
            fpPush(fl());
            break;
        case OP_FILD:
            fpPush(fi());
            break;
        case OP_FLDZ:
            fpPush(0);
            break;
        case OP_FLD1:
            fpPush(1);
            break;
        case OP_FLDPI:
            fpPush(M_PI);
            break;
        case OP_FLDL2E:
            fpPush(M_LOG2E);
            break;
        case OP_FLDLN2:
            fpPush(M_LN2);
            break;
        case OP_FLDLG2:
            fpPush(log10(2.));
            break;
        case OP_FLDL2T:
            fpPush(log2(10.));
            break;
        case OP_FST:
        case OP_FSTP:
            if (a != 254)
                st[a - 217] = st[0];
            else if (i.size == 4)
                store<float>(addr, st[0], here);
            else if (i.size == 10) {
                if (addr < 4096 || addr > SA2_GUEST_END - 10)
                    fault(here, addr, "fst");
                auto t = sa2_f80_from_f64(st[0]);
                memcpy(sa2_guest.base + addr, t.b, 10);
            } else
                store(addr, st[0], here);
            if (i.code == OP_FSTP)
                fpPop();
            break;
        case OP_FIST:
        case OP_FISTP:
        case OP_FISTTP: {
            double t = i.code == OP_FISTTP ? trunc(st[0]) : nearbyint(st[0]);
            if (i.size == 2)
                store<short>(addr, t, here);
            else if (i.size == 4)
                store<int>(addr, t, here);
            else
                store<int64_t>(addr, t, here);
            if (i.code != OP_FIST)
                fpPop();
            break;
        }
        case OP_FADD:
        case OP_FADDP:
        case OP_FIADD:
        case OP_FMUL:
        case OP_FMULP:
        case OP_FIMUL:
        case OP_FSUB:
        case OP_FSUBP:
        case OP_FISUB:
        case OP_FSUBR:
        case OP_FSUBRP:
        case OP_FISUBR:
        case OP_FDIV:
        case OP_FDIVP:
        case OP_FIDIV:
        case OP_FDIVR:
        case OP_FDIVRP:
        case OP_FIDIVR: {
            double &v = st[a == 254 ? 0 : a - 217];
            bool integer = i.code == OP_FIADD || i.code == OP_FISUB || i.code == OP_FIMUL ||
                           i.code == OP_FIDIV || i.code == OP_FISUBR || i.code == OP_FIDIVR;
            double m = integer ? fi() : a == 254 ? fl() : st[d - 217];
            switch (i.code) {
            case OP_FADD:
            case OP_FADDP:
            case OP_FIADD:
                v += m;
                break;
            case OP_FMUL:
            case OP_FMULP:
            case OP_FIMUL:
                v *= m;
                break;
            case OP_FSUB:
            case OP_FSUBP:
            case OP_FISUB:
                v -= m;
                break;
            case OP_FSUBR:
            case OP_FSUBRP:
            case OP_FISUBR:
                v = m - v;
                break;
            case OP_FDIV:
            case OP_FDIVP:
            case OP_FIDIV:
                v /= m;
                break;
            default:
                v = m / v;
            }
            if (!(s.x87_cw & 0x300))
                v = float(v);
            if (i.code == OP_FADDP || i.code == OP_FMULP || i.code == OP_FSUBP || i.code == OP_FSUBRP ||
                i.code == OP_FDIVP || i.code == OP_FDIVRP)
                fpPop();
            break;
        }
        case OP_FCOM:
        case OP_FCOMP:
        case OP_FUCOM:
        case OP_FUCOMP:
        case OP_FICOM:
        case OP_FICOMP:
            fpCmp(st[0], i.code == OP_FICOM || i.code == OP_FICOMP ? fi() : d ? st[d - 217] : fl());
            if (i.code == OP_FCOMP || i.code == OP_FUCOMP || i.code == OP_FICOMP)
                fpPop();
            break;
        case OP_FCOMPP:
        case OP_FUCOMPP:
            fpCmp(st[0], st[1]);
            fpPop();
            fpPop();
            break;
        case OP_FCMOVB:
            if (f & CF)
                st[0] = st[d - 217];
            break;
        case OP_FUCOMI:
        case OP_FCOMI:
        case OP_FUCOMIP:
        case OP_FCOMIP: {
            double l = st[0], h = st[d - 217];
            f = (f & DF) | (l < h ? CF : l == h ? ZF : l > h ? 0 : CF | ZF | PF);
            if (i.code == OP_FUCOMIP || i.code == OP_FCOMIP)
                fpPop();
            break;
        }
        case OP_FXAM:
            s.x87_sw = (s.x87_sw & ~0x4700) | (std::signbit(st[0]) ? 512 : 0) |
                       (std::isnan(st[0])   ? 0x100
                        : std::isinf(st[0]) ? 0x500
                        : st[0] == 0        ? 0x4000
                                            : 0x400);
            break;
        case OP_XLATB:
            wr(1, load<b>(r[3] + (ax & 255), here));
            break;
        case OP_FTST:
            fpCmp(st[0], 0);
            break;
        case OP_FXCH:
            std::swap(st[0], st[d - 217]);
            break;
        case OP_FABS:
            st[0] = fabs(st[0]);
            break;
        case OP_FCHS:
            st[0] = -st[0];
            break;
        case OP_FSQRT:
            st[0] = sqrt(st[0]);
            break;
        case OP_FSIN:
            st[0] = sin(st[0]);
            s.x87_sw &= ~1024;
            break;
        case OP_FCOS:
            st[0] = cos(st[0]);
            s.x87_sw &= ~1024;
            break;
        case OP_FPTAN:
            st[0] = tan(st[0]);
            fpPush(1);
            s.x87_sw &= ~1024;
            break;
        case OP_FPATAN:
            st[1] = atan2(st[1], st[0]);
            fpPop();
            break;
        case OP_FYL2X:
            st[1] *= log2(st[0]);
            fpPop();
            break;
        case OP_F2XM1:
            st[0] = exp2(st[0]) - 1;
            break;
        case OP_FSCALE:
            st[0] = scalbn(st[0], int(st[1]));
            break;
        case OP_FPREM1:
            st[0] = remainder(st[0], st[1]);
            s.x87_sw &= ~1024;
            break;
        case OP_FPREM:
            st[0] = fmod(st[0], st[1]);
            s.x87_sw &= ~1024;
            break;
        case OP_FRNDINT:
            st[0] = nearbyint(st[0]);
            break;
        case OP_FNSTSW:
            wr(a, s.x87_sw);
            break;
        case OP_FNSTCW:
            wr(a, s.x87_cw);
            break;
        case OP_FLDCW:
            s.x87_cw = rd(a);
            fesetround(sa2_rt_round_from_cw(s.x87_cw));
            break;
        case OP_FNINIT:
            s.x87_cw = 0x37f;
            s.x87_sw = 0;
            fesetround(FE_TONEAREST);
            break;
        case OP_FNCLEX:
            s.x87_sw &= 0x7f00;
            break;
        case OP_STMXCSR:
            wr(a, s.mxcsr);
            break;
        case OP_LDMXCSR:
            s.mxcsr = rd(a);
            break;
        case OP_EMMS:
        case OP_WAIT:
        case OP_NOP:
        case OP_PAUSE:
        case OP_PREFETCHT0:
        case OP_PREFETCHT1:
        case OP_PREFETCHT2:
        case OP_PREFETCHNTA:
            break;
        case OP_MOVD:
        case OP_MOVQ:
        case OP_MOVSS:
        case OP_MOVLPD:
        case OP_MOVAPS:
        case OP_MOVAPD:
        case OP_MOVUPS:
        case OP_MOVUPD:
        case OP_MOVDQA:
        case OP_MOVDQU:
        case OP_XORPD:
        case OP_PXOR:
        case OP_XORPS:
        case OP_ANDPS:
        case OP_ANDPD:
        case OP_PAND:
        case OP_ORPS:
        case OP_ORPD:
        case OP_POR:
        case OP_MULSD:
        case OP_ADDSD:
        case OP_DIVSD:
        case OP_SUBSD:
        case OP_SQRTSD:
        case OP_COMISD:
        case OP_UCOMISD:
        case OP_PADDQ:
        case OP_PADDW:
        case OP_PSUBW:
        case OP_PADDD:
        case OP_PSUBD:
        case OP_PMULLW:
        case OP_PMULHW:
        case OP_PUNPCKLBW:
        case OP_PUNPCKHBW:
        case OP_PACKUSWB:
        case OP_PADDUSB:
        case OP_PAVGB:
        case OP_PSRAW:
        case OP_PSLLW:
        case OP_PSRLW:
        case OP_PSLLQ:
        case OP_PSRLQ:
        case OP_PINSRW:
        case OP_PEXTRW:
        case OP_PSHUFW:
        case OP_PSHUFD:
        case OP_PMADDWD:
        case OP_PADDSW:
        case OP_PSUBSW:
        case OP_PADDUSW:
        case OP_PACKSSDW:
        case OP_PSRAD:
        case OP_PSUBB:
        case OP_PCMPEQD:
        case OP_PMOVMSKB:
        case OP_ADDPD:
        case OP_MULPD:
        case OP_SUBPD:
        case OP_UNPCKLPD:
        case OP_UNPCKHPD:
        case OP_CVTSI2SD:
        case OP_CVTTSD2SI:
        case OP_CVTSD2SI:
        case OP_SHUFPD:
        case OP_CMPPD:
        case OP_CVTDQ2PD:
        case OP_PMAXSW:
        case OP_PSUBQ:
        case OP_ADDPS:
        case OP_MULPS:
        case OP_SUBPS:
        case OP_SHUFPS:
        case OP_CVTPS2PI:
        case OP_PSHUFHW:
        case OP_PSHUFLW:
        case OP_ANDNPD:
        case OP_PAVGW:
        case OP_MOVLPS:
        simd:
            {
                auto reg = [](u n) { return (n >= 225 && n < 233) || (n >= 77 && n < 85); };
                Vec v = {}, t = {};
                int count = (a >= 225 && a < 233) ? 8 : 16;
                if (reg(a))
                    v = cpu.v[vi(a)];
                if (reg(d))
                    t = cpu.v[vi(d)];
                else if (d == 254) {
                    if (addr < 4096 || addr > SA2_GUEST_END - 16 || i.size > 16)
                        fault(here, addr, "SIMD");
                    memcpy(&t, sa2_guest.base + addr, i.size);
                } else if (d)
                    t.dw[0] = rd(d);
                switch (i.code) {
                case OP_ADDPS:
                    for (int j = 0; j < 4; j++)
                        v.f[j] += t.f[j];
                    break;
                case OP_SUBPS:
                    for (int j = 0; j < 4; j++)
                        v.f[j] -= t.f[j];
                    break;
                case OP_MULPS:
                    for (int j = 0; j < 4; j++)
                        v.f[j] *= t.f[j];
                    break;
                case OP_CVTPS2PI:
                    for (int j = 0; j < 2; j++)
                        v.dw[j] = int(nearbyint(t.f[j]));
                    break;
                case OP_PSHUFHW:
                case OP_PSHUFLW: {
                    v = t;
                    int k = i.code == OP_PSHUFHW ? 4 : 0;
                    for (int j = 0; j < 4; j++)
                        v.w[k + j] = t.w[k + ((i.imm >> (2 * j)) & 3)];
                    break;
                }
                case OP_SHUFPS: {
                    auto old = v;
                    for (int j = 0; j < 4; j++)
                        v.dw[j] = (j >= 2 ? t : old).dw[(i.imm >> (2 * j)) & 3];
                    break;
                }
                case OP_SHUFPD:
                    v.qw[0] = v.qw[i.imm & 1];
                    v.qw[1] = t.qw[(i.imm >> 1) & 1];
                    break;
                case OP_CMPSD:
                case OP_CMPPD:
                    compareDoubles(v, t, i.imm, i.code == OP_CMPPD);
                    break;
                case OP_PMAXSW:
                    for (int j = 0; j < count / 2; j++)
                        v.sw[j] = std::max(v.sw[j], t.sw[j]);
                    break;
                case OP_PSUBQ:
                    for (int j = 0; j < 2; j++)
                        v.qw[j] -= t.qw[j];
                    break;
                case OP_CVTDQ2PD:
                    for (int j = 0; j < 2; j++)
                        v.df[j] = int(t.dw[j]);
                    break;
                case OP_MOVD:
                    v = {};
                    v.dw[0] = t.dw[0];
                    break;
                case OP_MOVQ:
                    v = {};
                    v.qw[0] = t.qw[0];
                    break;
                case OP_MOVSS:
                    v.dw[0] = t.dw[0];
                    break;
                case OP_ANDNPD:
                    for (int j = 0; j < 2; j++)
                        v.qw[j] = ~v.qw[j] & t.qw[j];
                    break;
                case OP_PAVGW:
                    for (int j = 0; j < count / 2; j++)
                        v.w[j] = (u(v.w[j]) + t.w[j] + 1) >> 1;
                    break;
                case OP_MOVLPS:
                case OP_MOVSD:
                case OP_MOVLPD:
                    v.qw[0] = t.qw[0];
                    break;
                case OP_XORPD:
                case OP_PXOR:
                case OP_XORPS:
                    for (int j = 0; j < 2; j++)
                        v.qw[j] ^= t.qw[j];
                    break;
                case OP_ORPS:
                case OP_ORPD:
                case OP_POR:
                    for (int j = 0; j < 2; j++)
                        v.qw[j] |= t.qw[j];
                    break;
                case OP_ANDPS:
                case OP_ANDPD:
                case OP_PAND:
                    for (int j = 0; j < 2; j++)
                        v.qw[j] &= t.qw[j];
                    break;
                case OP_MULPD:
                    v.df[1] *= t.df[1];
                    [[fallthrough]];
                case OP_MULSD:
                    v.df[0] *= t.df[0];
                    break;
                case OP_ADDPD:
                    v.df[1] += t.df[1];
                    [[fallthrough]];
                case OP_ADDSD:
                    v.df[0] += t.df[0];
                    break;
                case OP_SUBPD:
                    v.df[1] -= t.df[1];
                    [[fallthrough]];
                case OP_SUBSD:
                    v.df[0] -= t.df[0];
                    break;
                case OP_DIVSD:
                    v.df[0] /= t.df[0];
                    break;
                case OP_SQRTSD:
                    v.df[0] = sqrt(t.df[0]);
                    break;
                case OP_UNPCKLPD:
                    v.df[1] = t.df[0];
                    break;
                case OP_UNPCKHPD:
                    v.df[0] = v.df[1];
                    v.df[1] = t.df[1];
                    break;
                case OP_CVTSI2SD:
                    v.df[0] = int(t.dw[0]);
                    break;
                case OP_CVTTSD2SI:
                    v.dw[0] = int(t.df[0]);
                    break;
                case OP_CVTSD2SI:
                    v.dw[0] = int(nearbyint(t.df[0]));
                    break;
                case OP_COMISD:
                case OP_UCOMISD:
                    f = (f & DF) | (v.df[0] < t.df[0]    ? CF
                                    : v.df[0] == t.df[0] ? ZF
                                    : v.df[0] > t.df[0]  ? 0
                                                         : CF | ZF | PF);
                    break;
                case OP_PINSRW:
                    v.w[i.imm & (a >= 225 ? 3 : 7)] = t.w[0];
                    break;
                case OP_PEXTRW:
                    v.dw[0] = t.w[i.imm & (d >= 225 ? 3 : 7)];
                    break;
                case OP_PMOVMSKB:
                    v.dw[0] = 0;
                    for (int j = 0; j < (d >= 225 ? 8 : 16); j++)
                        v.dw[0] |= (t.bytes[j] >> 7) << j;
                    break;
                case OP_PSLLQ:
                case OP_PSRLQ:
                    for (int j = 0; j < 2; j++)
                        v.qw[j] = t.qw[0] >= 64        ? 0
                                  : i.code == OP_PSLLQ ? v.qw[j] << t.qw[0]
                                                       : v.qw[j] >> t.qw[0];
                    break;
#define LANES(op, n, body)                                                                                   \
    case OP_##op:                                                                                            \
        for (int j = 0; j < count / n; j++) {                                                                \
            body;                                                                                            \
        }                                                                                                    \
        break
                    LANES(PADDQ, 8, v.qw[j] += t.qw[j]);
                    LANES(PADDW, 2, v.w[j] += t.w[j]);
                    LANES(PSUBW, 2, v.w[j] -= t.w[j]);
                    LANES(PADDD, 4, v.dw[j] += t.dw[j]);
                    LANES(PSUBD, 4, v.dw[j] -= t.dw[j]);
                    LANES(PSUBB, 1, v.bytes[j] -= t.bytes[j]);
                    LANES(PCMPEQD, 4, v.dw[j] = -(v.dw[j] == t.dw[j]));
                    LANES(PMULLW, 2, v.w[j] *= u(t.w[j]));
                    LANES(PMULHW, 2, v.sw[j] = (v.sw[j] * t.sw[j]) >> 16);
                    LANES(PADDUSB, 1, v.bytes[j] = std::min(255, v.bytes[j] + t.bytes[j]));
                    LANES(PADDUSW, 2, v.w[j] = std::min(65535, v.w[j] + t.w[j]));
                    LANES(PADDSW, 2, v.sw[j] = std::clamp(v.sw[j] + t.sw[j], -32768, 32767));
                    LANES(PSUBSW, 2, v.sw[j] = std::clamp(v.sw[j] - t.sw[j], -32768, 32767));
                    LANES(PAVGB, 1, v.bytes[j] = (v.bytes[j] + t.bytes[j] + 1) / 2);
                    LANES(PSRAW, 2, v.sw[j] >>= std::min(t.dw[0], 15u));
                    LANES(PSRAD, 4, v.dw[j] = int(v.dw[j]) >> std::min(t.dw[0], 31u));
                    LANES(PSLLW, 2, v.w[j] <<= std::min(t.dw[0], 16u));
                    LANES(PSRLW, 2, v.w[j] >>= std::min(t.dw[0], 16u));
                    LANES(PMADDWD, 4,
                          v.dw[j] = u(v.sw[j * 2] * t.sw[j * 2]) + u(v.sw[j * 2 + 1] * t.sw[j * 2 + 1]));
                    LANES(PSHUFW, 2, v.w[j] = t.w[(i.imm >> (2 * j)) & 3]);
                    LANES(PSHUFD, 4, v.dw[j] = t.dw[(i.imm >> (2 * j)) & 3]);
                case OP_PUNPCKLBW:
                case OP_PUNPCKHBW: {
                    Vec old = v;
                    for (int j = 0; j < count / 2; j++) {
                        int k = j + (i.code == OP_PUNPCKHBW ? count / 2 : 0);
                        v.bytes[j * 2] = old.bytes[k];
                        v.bytes[j * 2 + 1] = t.bytes[k];
                    }
                    break;
                }
                case OP_PACKUSWB:
                    for (int j = 0; j < count / 2; j++) {
                        v.bytes[j] = std::clamp<int>(v.sw[j], 0, 255);
                    }
                    for (int j = 0; j < count / 2; j++)
                        v.bytes[j + count / 2] = std::clamp<int>(t.sw[j], 0, 255);
                    break;
                case OP_PACKSSDW:
                    for (int j = 0; j < count / 4; j++)
                        v.sw[j] = std::clamp(int(v.dw[j]), -32768, 32767);
                    for (int j = 0; j < count / 4; j++)
                        v.sw[j + count / 4] = std::clamp(int(t.dw[j]), -32768, 32767);
                    break;
                default:
                    v = t;
                }
                if (reg(a))
                    cpu.v[vi(a)] = v;
                else if (a == 254) {
                    if (addr < 4096 || addr > SA2_GUEST_END - 16 || i.size > 16)
                        fault(here, addr, "SIMD store");
                    memcpy(sa2_guest.base + addr, &v, i.size);
                } else
                    wr(a, v.dw[0]);
                break;
            }
        default:
            fault(here, i.code, "unsupported opcode");
        }
    }
}
extern "C" void sa2_tweaks_read(void);
extern "C" int ios_game(const char *root, const char *saves, const char *bytecode) {
    int fd = open(bytecode, O_RDONLY);
    if (fd < 0 || lseek(fd, 0, SEEK_END) != (end - start) * sizeof(Op))
        return -1;
    ops = (const Op *)mmap(nullptr, (end - start) * sizeof(Op), PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (ops == MAP_FAILED)
        return -2;
    setenv("SA2_TWEAKS", "skip-intro,analog-fix", 0);
#ifndef OPENSA2_RUNTIME_ONLY
    if (!getenv("OPENSA2_INTERPRET")) initHot();
#endif
    sa2_tweaks_read();
    setenv("SA2_INSTALL", root, 1);
    setenv("SA2_VFS_WRITE_ROOT", saves, 1);
    for (auto k : {"SA2_D3D9_DEVICE", "SA2_DINPUT_DEVICE", "SA2_DSOUND_DEVICE", "SA2_DDRAW_DEVICE",
                   "SA2_XAUDIO2_DEVICE", "SA2_D3DX_CONSTANT_TABLE", "SA2_REC_AUDIO",
                   "SA2_VFS_HIDE_INSTALL_SAVES", "SA2_REC_STATE"})
        setenv(k, "1", 1);
    for (auto k : {"SA2_IMPORT_BUDGET", "SA2_PUMP_POLLS", "SA2_VIRTUAL_BUDGET_MS", "SA2_REC_AUDIO_WATCH"})
        setenv(k, "0", 1);
    setenv("SA2_REC_STORE_HASH_EVERY", "64", 1);
    char file[4096];
    snprintf(file, sizeof file, "%s/sonic2app.exe", root);
    if (sa2_runtime_init(file, 4096) != SA2_OK)
        return -3;
    sa2_imports_config_from_env();
    if (sa2_imports_bind() < 0)
        return -4;
    sa2_cpu_state_t state;
    sa2_cpu_state_reset(&state);
    state.x87_cw = 0x27f;
    state.gpr[4] = 0x03eefffc;
    sa2_call_place_return(&state, SA2_CALL_SENTINEL);
    sa2_call_result_t res;
    int rc = sa2_call(0x7a801c, &state, 0, &res);
    fprintf(stderr, "game ended %d status %d pc %x %s\n", rc, res.status, res.exit_pc, res.note);
    return rc;
}
#ifdef HOST_TEST
int main(int argc, char **argv) { return ios_game(argv[1], argv[2], argv[3]); }
#endif
extern "C" void sa2_dinput_host_records_read(u, u, u, u) {}

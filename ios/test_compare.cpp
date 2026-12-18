#include "compare.h"
#include <cassert>
#include <cstdio>
#include <limits>

union TestVector {
    double df[2];
    uint64_t qw[2];
};

int main() {
    static_assert(implicitStringOperands(255, 255));
    static_assert(!implicitStringOperands(77, 83));  // CMPLTSD xmm0, xmm6
    static_assert(!implicitStringOperands(77, 254)); // CMPSD xmm0, [mem], imm8
    static_assert(!implicitStringOperands(254, 77)); // MOVSD [mem], xmm0

    const double nan = std::numeric_limits<double>::quiet_NaN();
    // Predicate bits in order EQ, LT, LE, UNORD, NEQ, NLT, NLE, ORD.
    auto check = [](double a, double b, unsigned mask) {
        for (unsigned pred = 0; pred < 8; ++pred) {
            TestVector src{{b, 1}}, dst{{a, -2}};
            const auto upper = dst.qw[1];
            compareDoubles(dst, src, pred, false);
            assert(dst.qw[0] == ((mask >> pred & 1) ? UINT64_MAX : 0));
            assert(dst.qw[1] == upper);
        }
    };
    check(0.0, -0.0, 0xa5);
    check(-1, 0, 0x96);
    check(1, 0, 0xf0);
    check(nan, 1, 0x78);
    check(1, nan, 0x78);
    TestVector a{{-2, 1}}, b{{0, 1}};
    compareDoubles(a, b, 1, true);
    assert(a.qw[0] == UINT64_MAX && a.qw[1] == 0);
    puts("SSE2 comparisons OK");
}

#pragma once
#include <cmath>
#include <cstdint>

// translate.py encodes both implicit string addresses as 255. An explicit
// memory operand is 254, and XMM registers have their own register numbers.
constexpr bool implicitStringOperands(unsigned dest, unsigned src) {
    return dest == 255 && src == 255;
}

template<class Vector>
inline void compareDoubles(Vector &dest, const Vector &src, unsigned predicate, bool packed) {
    // The scalar instruction leaves the high 64 bits of the destination intact.
    for (unsigned j = 0; j < (packed ? 2u : 1u); ++j) {
        const double a = dest.df[j], b = src.df[j];
        const bool unordered = std::isunordered(a, b);
        const bool tests[] = {a == b, a < b, a <= b, unordered,
                              a != b, !(a < b), !(a <= b), !unordered};
        dest.qw[j] = tests[predicate & 7] ? UINT64_MAX : 0;
    }
}

// Small arithmetic used in the main loop and the WAV writer: inline, each a
// few instructions on the Pi's Cortex-A72.
#pragma once

#include <cmath>
#include <cstdint>

namespace neb {

// x to Digits decimals, halves to even: multiply, round, divide by an exact
// power of ten (the division keeps the result the nearest double, e.g.
// 0.1235 and not 0.12350000000000001).
template <unsigned Digits>
double roundDecimals(double x) {
    static_assert(Digits <= 8, "roundDecimals: at most 8 decimals");
    constexpr double kTens[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8};
    constexpr double p = kTens[Digits];
    return std::nearbyint(x * p) / p;
}

// x limited to lo..hi; NaN gives lo. fmaxnm and fminnm: no branch.
inline double clampTo(double x, double lo, double hi) { return std::fmin(std::fmax(x, lo), hi); }

// An audio sample (-1..1) to 16 bits: rounded to the nearest step (lrint:
// fcvtns), clipped to -32768..32767 instead of wrapping around. Rounding
// halves the quantization error of cutting off, and a clipped peak is a
// clean clip, not a jump to the other side.
inline int16_t sampleToInt16(double x) {
    long v = std::lrint(x * 32767.0);
    return static_cast<int16_t>(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

// Integer division rounded down (-7 / 2 = -4) and its remainder (0..b-1 for b > 0).
inline long long floorDiv(long long a, long long b) {
    long long q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}
inline long long floorMod(long long a, long long b) { return a - floorDiv(a, b) * b; }

// Integer division rounded up (7 / 2 = 4).
inline long long ceilDiv(long long a, long long b) { return -floorDiv(-a, b); }

}  // namespace neb

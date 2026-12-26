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
double RoundDecimals(double aX) {
    static_assert(Digits <= 8, "roundDecimals: at most 8 decimals");
    constexpr double kTens[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8};
    constexpr double kP = kTens[Digits];
    return std::nearbyint(aX * kP) / kP;
}

// x limited to lo..hi; NaN gives lo. fmaxnm and fminnm: no branch.
inline double ClampTo(double aX, double aLo, double aHi) { return std::fmin(std::fmax(aX, aLo), aHi); }

// An audio sample (-1..1) to 16 bits: rounded to the nearest step (lrint:
// fcvtns), clipped to -32768..32767 instead of wrapping around. Rounding
// halves the quantization error of cutting off, and a clipped peak is a
// clean clip, not a jump to the other side.
inline int16_t SampleToInt16(double aX) {
    long v = std::lrint(aX * 32767.0);
    return static_cast<int16_t>(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

// Integer division rounded down (-7 / 2 = -4) and its remainder (0..b-1 for b > 0).
inline long long FloorDiv(long long aA, long long aB) {
    long long q = aA / aB;
    return (aA % aB != 0 && ((aA < 0) != (aB < 0))) ? q - 1 : q;
}
inline long long FloorMod(long long aA, long long aB) { return aA - FloorDiv(aA, aB) * aB; }

// Integer division rounded up (7 / 2 = 4).
inline long long CeilDiv(long long aA, long long aB) { return -FloorDiv(-aA, aB); }

}  // namespace neb

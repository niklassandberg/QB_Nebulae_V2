#include "inputlogic.h"

#include <algorithm>

namespace nebio {

int seqDirection(int a, int b, int c) {
    static const int fwd[4][3] = {{0, 1, 3}, {1, 3, 2}, {3, 2, 0}, {2, 0, 1}};
    static const int rev[4][3] = {{0, 2, 3}, {2, 3, 1}, {3, 1, 0}, {1, 0, 2}};
    for (int i = 0; i < 4; ++i) {
        if (fwd[i][0] == a && fwd[i][1] == b && fwd[i][2] == c) return 1;
        if (rev[i][0] == a && rev[i][1] == b && rev[i][2] == c) return -1;
    }
    return 0;
}

bool inputRates(int scanHz, int digitalHz, int adcHz, InputRates &out) {
    if (scanHz < kMinScanHz || scanHz > kMaxScanHz || digitalHz < 1 || digitalHz > scanHz || adcHz < 1 ||
        adcHz > scanHz)
        return false;
    out.scanPeriodUs = 1000000 / scanHz;
    out.digitalNth = std::max(1, (scanHz + digitalHz / 2) / digitalHz);
    out.adcNth = std::max(1, (scanHz + adcHz / 2) / adcHz);
    return true;
}

int debounceReads(int scanPeriodUs, int digitalNth) {
    const int readUs = scanPeriodUs * digitalNth;
    return std::max(1, (kButtonDebounceUs + readUs / 2) / readUs);
}

int Debounce::feed(int v) {
    if (v == raw) {
        if (count < need) ++count;
    } else {
        raw = v;
        count = 0;
    }
    if (count >= need) stable = raw;
    return stable;
}

int GateHoldoff::feed(int v, int64_t nowNs, int64_t holdNs) {
    if (nowNs >= untilNs && v != stable) {
        stable = v;
        untilNs = nowNs + holdNs;
    }
    return stable;
}

void StretchBit::reset(int v) {
    current = reported = v;
    pending = 0;
}

void StretchBit::transition(int v) {
    if (v == current) return;
    current = v;
    ++pending;
    if (pending > 2) pending -= 2;  // drop a whole pulse, keep the parity
}

int StretchBit::consume() {
    if (pending > 0) {
        reported ^= 1;
        --pending;
    } else {
        reported = current;
    }
    return reported;
}

void Encoder::reset(int state) {
    hist[0] = state;
    histLen = 1;
}

void Encoder::update(int state) {
    if (hist[histLen - 1] == state) return;
    hist[histLen++] = state;
    if (histLen != 3) return;
    steps += seqDirection(hist[0], hist[1], hist[2]);
    hist[0] = hist[1];
    hist[1] = hist[2];
    histLen = 2;
}

}  // namespace nebio

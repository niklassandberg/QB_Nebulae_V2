#include "inputlogic.h"

#include <algorithm>

namespace nebio {

int SeqDirection(int aA, int aB, int aC) {
    static const int kFwd[4][3] = {{0, 1, 3}, {1, 3, 2}, {3, 2, 0}, {2, 0, 1}};
    static const int kRev[4][3] = {{0, 2, 3}, {2, 3, 1}, {3, 1, 0}, {1, 0, 2}};
    for (int i = 0; i < 4; ++i) {
        if (kFwd[i][0] == aA && kFwd[i][1] == aB && kFwd[i][2] == aC) return 1;
        if (kRev[i][0] == aA && kRev[i][1] == aB && kRev[i][2] == aC) return -1;
    }
    return 0;
}

bool ComputeInputRates(int aScanHz, int aDigitalHz, int aAdcHz, InputRates &aOut) {
    if (aScanHz < kMinScanHz || aScanHz > kMaxScanHz || aDigitalHz < 1 || aDigitalHz > aScanHz || aAdcHz < 1 ||
        aAdcHz > aScanHz)
        return false;
    aOut.scanPeriodUs = 1000000 / aScanHz;
    aOut.digitalNth = std::max(1, (aScanHz + aDigitalHz / 2) / aDigitalHz);
    aOut.adcNth = std::max(1, (aScanHz + aAdcHz / 2) / aAdcHz);
    return true;
}

int DebounceReads(int aScanPeriodUs, int aDigitalNth) {
    const int readUs = aScanPeriodUs * aDigitalNth;
    return std::max(1, (kButtonDebounceUs + readUs / 2) / readUs);
}

int Debounce::Feed(int aV) {
    if (aV == raw) {
        if (count < need) ++count;
    } else {
        raw = aV;
        count = 0;
    }
    if (count >= need) stable = raw;
    return stable;
}

int GateHoldoff::Feed(int aV, int64_t aNowNs, int64_t aHoldNs) {
    if (aNowNs >= untilNs && aV != stable) {
        stable = aV;
        untilNs = aNowNs + aHoldNs;
    }
    return stable;
}

void StretchBit::Reset(int aV) {
    current = reported = aV;
    pending = 0;
}

void StretchBit::Transition(int aV) {
    if (aV == current) return;
    current = aV;
    ++pending;
    if (pending > 2) pending -= 2;  // drop a whole pulse, keep the parity
}

int StretchBit::Consume() {
    if (pending > 0) {
        reported ^= 1;
        --pending;
    } else {
        reported = current;
    }
    return reported;
}

void Encoder::Reset(int aState) {
    hist[0] = aState;
    histLen = 1;
}

void Encoder::Update(int aState) {
    if (hist[histLen - 1] == aState) return;
    hist[histLen++] = aState;
    if (histLen != 3) return;
    steps += SeqDirection(hist[0], hist[1], hist[2]);
    hist[0] = hist[1];
    hist[1] = hist[2];
    histLen = 2;
}

}  // namespace nebio

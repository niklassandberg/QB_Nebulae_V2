// The input thread's logic without hardware: debounce, the gates' hold-off,
// changes kept until read, the encoders' step decoder. Tested on any computer
// (Code/nebio/tests).
#pragma once

#include <atomic>
#include <cstdint>

namespace nebio {

// Accepted after `need` identical reads; 0 = no debounce.
struct Debounce {
    int need = 0;
    int raw = -1;
    int count = 0;
    int stable = 0;
    int feed(int v);
};

// A polled gate as a Schmitt trigger: a change counts at once, then the pin
// is ignored for the hold-off, so a slow or noisy edge is one edge.
struct GateHoldoff {
    int stable = 1;
    int64_t untilNs = 0;
    int feed(int v, int64_t nowNs, int64_t holdNs);
};

// Remembers transitions Nebulae has not seen yet (max one full pulse queued).
struct StretchBit {
    int current = 0;
    int reported = 0;
    int pending = 0;
    void reset(int v);
    void transition(int v);
    int consume();
};

// Rotary encoder with a 3-state sequence check.
struct Encoder {
    unsigned pinA = 0;  // bit 0 of the state
    unsigned pinB = 0;  // bit 1
    int hist[3] = {0, 0, 0};
    int histLen = 0;
    std::atomic<int> steps{0};
    void reset(int state);
    void update(int state);
};

// +1 or -1 when a, b, c are three states in a row of one direction, else 0.
int seqDirection(int a, int b, int c);

constexpr int kMinScanHz = 100;
constexpr int kMaxScanHz = 2000;
constexpr int kButtonDebounceUs = 8000;  // buttons/clicks, kept at 8 ms for any scan rate

// The scan period, and the digital and ADC reads on every nth scan (rounded),
// as the config page shows them (config.html nthFor()).
struct InputRates {
    int scanPeriodUs = 0;
    int digitalNth = 1;
    int adcNth = 1;
};
// false when the rates are not allowed: scan kMinScanHz..kMaxScanHz, the
// others 1..scan.
bool inputRates(int scanHz, int digitalHz, int adcHz, InputRates &out);
// The reads in a row a button needs to keep kButtonDebounceUs, at least 1.
int debounceReads(int scanPeriodUs, int digitalNth);

}  // namespace nebio

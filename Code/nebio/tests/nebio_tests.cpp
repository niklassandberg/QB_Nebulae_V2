// nebio's input and LED logic without hardware: debounce, the gates' Schmitt
// trigger hold-off, changes kept until read, the encoder decoder, the LED bar,
// the PCA9685 registers and the LED values.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "inputlogic.h"
#include "ledlogic.h"
#include "nebio_bar.h"

using namespace nebio;

namespace {

int gFailures = 0;

void Check(bool aOk, const std::string &aWhat) {
    if (aOk) return;
    ++gFailures;
    std::printf("FAILED: %s\n", aWhat.c_str());
}

// The stable value after each read.
std::vector<int> DebounceAll(int aNeed, const std::vector<int> &aReads) {
    Debounce d;
    d.need = aNeed;
    std::vector<int> out;
    for (int v : aReads) out.push_back(d.Feed(v));
    return out;
}

// The encoder's steps after the states, from the first one.
int Steps(const std::vector<int> &aStates) {
    Encoder e;
    e.Reset(aStates.front());
    for (size_t i = 1; i < aStates.size(); ++i) e.Update(aStates[i]);
    return e.steps.load();
}

constexpr int64_t kMs = 1000000;

}  // namespace

int main() {
    // Debounce: without, every read counts; with need 2, a change counts on
    // its third read in a row, and a bounce in between starts it again.
    Check(DebounceAll(0, {1, 0, 1}) == std::vector<int>({1, 0, 1}), "debounce 0 follows");
    Check(DebounceAll(2, {1, 1, 1, 1}) == std::vector<int>({0, 0, 1, 1}), "debounce 2: third read");
    Check(DebounceAll(2, {1, 0, 1, 0, 1, 1, 1}) == std::vector<int>({0, 0, 0, 0, 0, 0, 1}),
          "debounce 2: bounces ignored");
    Check(DebounceAll(2, {1, 1, 1, 0, 1, 1}) == std::vector<int>({0, 0, 1, 1, 1, 1}),
          "debounce 2: a single 0 is a bounce");

    // Gate hold-off: an edge counts at once, then the gate is ignored for the
    // hold-off; afterwards the level as it is then.
    {
        GateHoldoff g;
        Check(g.Feed(0, 0, 5 * kMs) == 0, "gate: an edge counts at once");
        Check(g.Feed(1, 1 * kMs, 5 * kMs) == 0, "gate: ignored during the hold-off");
        Check(g.Feed(0, 2 * kMs, 5 * kMs) == 0, "gate: noise during the hold-off");
        Check(g.Feed(1, 5 * kMs, 5 * kMs) == 1, "gate: the next edge after the hold-off");
        Check(g.Feed(1, 20 * kMs, 5 * kMs) == 1, "gate: stays");
    }
    {
        // A noisy edge (10 changes in 2 ms) is one edge.
        GateHoldoff g;
        int edges = 0, last = 1;
        for (int i = 0; i < 10; ++i) {
            int v = g.Feed(i % 2, i * kMs / 5, 5 * kMs);
            edges += v != last;
            last = v;
        }
        Check(edges == 1 && last == 0, "gate: a noisy edge is one edge");
    }
    {
        // A square wave faster than two hold-offs per cycle: at most one edge
        // per hold-off goes through. 400 Hz (an edge every 1.25 ms) read every
        // 0.25 ms for 100 ms, 5 ms hold-off: at most 20 edges.
        GateHoldoff g;
        int edges = 0, last = 1;
        for (int64_t t = 0; t < 100 * kMs; t += kMs / 4) {
            int v = g.Feed(static_cast<int>(t / (kMs * 5 / 4)) % 2 == 0 ? 0 : 1, t, 5 * kMs);
            edges += v != last;
            last = v;
        }
        Check(edges <= 20, "gate: at most one edge per hold-off, " + std::to_string(edges));
    }
    {
        // No hold-off: every change.
        GateHoldoff g;
        int edges = 0, last = 1;
        for (int i = 0; i < 6; ++i) {
            int v = g.Feed(i % 2, i, 0);
            edges += v != last;
            last = v;
        }
        Check(edges == 6, "gate: hold-off 0 follows every change");
    }

    // StretchBit: a press and release between two reads is still seen as a
    // press, then a release; more than one pulse in between is one pulse.
    {
        StretchBit b;
        b.Reset(0);
        b.Transition(1);
        b.Transition(0);
        Check(b.Consume() == 1, "stretch: the short press is seen");
        Check(b.Consume() == 0, "stretch: then the release");
        Check(b.Consume() == 0, "stretch: then nothing");
        for (int i = 0; i < 3; ++i) {
            b.Transition(1);
            b.Transition(0);
        }
        Check(b.Consume() == 1 && b.Consume() == 0 && b.Consume() == 0, "stretch: three pulses, one seen");
        b.Transition(1);
        b.Transition(0);
        b.Transition(1);
        Check(b.Consume() == 1 && b.Consume() == 1, "stretch: press, release, press: held, no extra pulse");
        b.Transition(0);
        Check(b.Consume() == 0, "stretch: released");
        b.Transition(1);
        Check(b.Consume() == 1 && b.Consume() == 1, "stretch: a held press stays");
        b.Transition(1);
        Check(b.Consume() == 1, "stretch: no change, no pulse");
    }

    // Encoder: every state change in the Gray code order is a step (4 per
    // detent cycle 0 1 3 2), the other way round a step back; a bounce
    // between two states and a repeated state are no step.
    Check(Steps({0, 1, 3, 2, 0}) == 3, "encoder: one cycle from rest, 3 Steps (the first needs two changes)");
    Check(Steps({0, 1, 3, 2, 0, 1, 3, 2, 0}) == 7, "encoder: two cycles");
    Check(Steps({0, 2, 3, 1, 0}) == -3, "encoder: the other way");
    Check(Steps({0, 1, 0, 1, 0, 1}) == 0, "encoder: a bouncing contact is no step");
    Check(Steps({0, 1, 1, 1, 3}) == 1, "encoder: a repeated state is ignored");
    Check(Steps({0, 1, 3, 1, 0}) == 0, "encoder: forward then back");
    Check(Steps({0, 3, 0, 3}) == 0, "encoder: a skipped state is no step");
    for (int a = 0; a < 4; ++a)
        for (int b = 0; b < 4; ++b)
            for (int c = 0; c < 4; ++c)
                Check(SeqDirection(a, b, c) == -SeqDirection(c, b, a),
                      "encoder: reversed sequence, reversed step " + std::to_string(a * 16 + b * 4 + c));

    // The LED bar: a progress bar fills the LEDs from record to freeze; a
    // point fades between the two nearest LEDs, spread lights the neighbours.
    auto bar = [](double aValue, double aSpread) {
        std::vector<double> out;
        for (int pos = 0; pos < 5; ++pos) out.push_back(NebioBarBrightness(aValue, aSpread, pos));
        return out;
    };
    Check(bar(0, -1) == std::vector<double>({0, 0, 0, 0, 0}), "bar: empty");
    Check(bar(0.5, -1) == std::vector<double>({1, 1, 0.5, 0, 0}), "bar: half");
    Check(bar(1, -1) == std::vector<double>({1, 1, 1, 1, 1}), "bar: full");
    Check(bar(0, 0) == std::vector<double>({1, 0, 0, 0, 0}), "point: record");
    Check(bar(1, 0) == std::vector<double>({0, 0, 0, 0, 1}), "point: freeze");
    Check(bar(0.125, 0) == std::vector<double>({0.5, 0.5, 0, 0, 0}), "point: between two");
    Check(bar(0.5, 0.5) == std::vector<double>({0, 0.5, 1, 0.5, 0}), "point: spread 0.5");
    Check(bar(2, -1) == std::vector<double>({1, 1, 1, 1, 1}) && bar(-1, 0)[0] == 0, "bar: limited to 0..1");

    // Input rates: the default 1200/400/400 reads buttons and knobs every 3rd
    // scan; the page's choices (config.html nthFor) are these nth; 8 ms of
    // debounce in reads.
    {
        InputRates r;
        Check(ComputeInputRates(1200, 400, 400, r) && r.scanPeriodUs == 833 && r.digitalNth == 3 && r.adcNth == 3,
              "rates: default");
        Check(ComputeInputRates(1000, 300, 1000, r) && r.digitalNth == 3 && r.adcNth == 1, "rates: rounded nth");
        Check(!ComputeInputRates(99, 1, 1, r) && !ComputeInputRates(2001, 1, 1, r), "rates: scan limits");
        Check(!ComputeInputRates(1000, 0, 1, r) && !ComputeInputRates(1000, 1001, 1, r) && !ComputeInputRates(1000, 1, 1001, r),
              "rates: digital and adc 1..scan");
        for (int scan = kMinScanHz; scan <= kMaxScanHz; scan += 7)
            for (int hz = 1; hz <= scan; hz += 13) {
                Check(ComputeInputRates(scan, hz, hz, r), "rates: allowed " + std::to_string(scan));
                // config.html: nthFor(scan, hz) = max(1, floor((scan + floor(hz / 2)) / hz))
                Check(r.digitalNth == std::max(1, (scan + hz / 2) / hz), "rates: as the page " + std::to_string(hz));
            }
        Check(DebounceReads(833, 3) == 3, "debounce: 8 ms at 400 Hz is 3 reads");
        Check(DebounceReads(500, 1) == 16, "debounce: 8 ms at 2000 Hz is 16 reads");
        Check(DebounceReads(10000, 1) == 1, "debounce: at least one read");
    }

    // PCA9685 registers: every channel and off count, staggered or not. The
    // LED is lit while the output is low, so the off count v is the time it
    // is dark: the pulse (on -> off) is v long, starts at the channel's own
    // time when staggered, and never ends past the cycle (4095).
    for (int stagger = 0; stagger < 2; ++stagger)
        for (int ch = 0; ch < 16; ++ch)
            for (int v = -5; v <= kLedOff + 5; ++v) {
                uint8_t r[4];
                PwmRegisters(ch, v, stagger, r);
                int on = r[0] | (r[1] & 0x0F) << 8, off = r[2] | (r[3] & 0x0F) << 8;
                std::string what = "pwm ch " + std::to_string(ch) + " v " + std::to_string(v) +
                                   (stagger ? " staggered" : "");
                if (v >= kLedOff) {
                    Check(r[1] == kFullBit && r[3] == 0, what + ": always high");
                } else if (v <= 0) {
                    Check(r[1] == 0 && r[3] == kFullBit, what + ": always low");
                } else {
                    Check(off - on == v, what + ": the pulse is v long");
                    Check(off <= kLedOff, what + ": not past the cycle");
                    Check((r[1] | r[3]) < kFullBit, what + ": no full bit");
                    if (!stagger) Check(on == 0, what + ": starts at 0");
                    if (stagger && v <= kLedOff - ch * 256) Check(on == ch * 256, what + ": its own start");
                }
            }

    // Brightness to counts: 1 = fully lit (0 off), 0 = dark.
    Check(ButtonOff(1) == 0 && ButtonOff(0) == kLedOff, "button: lit 0, dark 4095");
    Check(RgbOff(4095, 1) == 0 && RgbOff(4095, 0) == kLedOff && RgbOff(0, 1) == kLedOff,
          "rgb: lit 0, dark 4095");
    Check(RgbOff(4095, 0.5) == 2048, "rgb: half");
    Check(ResetDuty(1) == 0 && ResetDuty(0) == 100 && ResetDuty(2) == 0 && ResetDuty(-1) == 100,
          "reset LED: duty 0..100");
    auto hsv = [](double aH) {
        double r, g, b;
        HsvToRgb(aH, r, g, b);
        return std::vector<double>({r, g, b});
    };
    Check(hsv(0) == std::vector<double>({1, 0, 0}), "rainbow: red");
    Check(hsv(1.0 / 3) == std::vector<double>({0, 1, 0}), "rainbow: green");
    Check(hsv(2.0 / 3) == std::vector<double>({0, 0, 1}), "rainbow: blue");
    Check(hsv(1.0 / 6) == std::vector<double>({1, 1, 0}), "rainbow: yellow");

    std::printf("%s (%d failures)\n", gFailures ? "FAILED" : "all nebio tests passed", gFailures);
    return gFailures ? 1 : 0;
}

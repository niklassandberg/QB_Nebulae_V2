// 1V/oct: the pitch encoder and the pitch CV as the pitch channel gives them
// to the engine. The granular looper plays at 0.125 * 32^pitch = 2^(5 pitch - 3):
// 0.6 is the original pitch and every 0.2 is one octave (one volt). The CV
// goes through HybridData("pitch"): ADC code -> ((1 - code / 4095) * 1.6 - 0.3)
// * 0.8685, minus the calibration offset (the value at 0 V), filtered, held
// by a hysteresis of 0.001, plus the encoder, rounded to 4 decimals, snapped
// to a whole octave (0 .. 1.0) within 0.00208. The CV alone reaches about
// +-0.695 (3.5 octaves) around 0 V.
#include <cmath>
#include <cstdio>
#include <string>

#include "controls/control.h"
#include "controls/encoderpages.h"
#include "fake_nebio.h"
#include "host/nebio.h"

using namespace neb;
using namespace neb::fakes;

namespace {

int gFailures = 0;

void Check(bool aOk, const std::string &aWhat) {
    if (!aOk) {
        ++gFailures;
        std::printf("FAIL %s\n", aWhat.c_str());
    }
}

FakeNebioC gClib;
FakeClock gFakeClock;

// The pitch CV (ADC chip 0, channel 4) as an ADC code.
constexpr int kPitchCv = 0 * 8 + 4;

// One octave (0.2) in ADC codes: 0.2 / (1.6 * 0.8685 / 4095), about 589
// (2 cents per code).
const double kCodesPerOctave = 0.2 * 4095.0 / (1.6 * 0.8685);

// What the pitch CV is accurate to between the snapped octaves: the
// hysteresis (0.001, about 6 cents, it holds the value that far behind a
// CV moving slowly towards it), half an ADC code (0.00017, 1 cent) and the
// rounding to 4 decimals.
const double kTolerance = 0.001 + 0.00017 + 0.00005;

// The pitch CV's value before the offset, for a code (as HybridData computes it).
double RawCv(int aCode) { return ((1.0 - aCode / 4095.0) * 1.6 - 0.3) * 0.8685; }

// The code for octaves above the 0 V code (CV codes fall when the voltage rises).
int CodeFor(int aZeroCode, double aOctaves) {
    return aZeroCode - static_cast<int>(std::lround(aOctaves * kCodesPerOctave));
}

// The pitch channel's value once the filter has settled on code.
double Settle(HybridData &aPitch, int aCode) {
    gClib.mAdc[kPitchCv] = aCode;
    double v = 0;
    for (int i = 0; i < 200; ++i) {
        gFakeClock.mT += 0.0025;
        nebio::Snapshot();
        v = aPitch.GetValue();
    }
    return v;
}

// The playback ratio the granular looper makes of a pitch value.
double Ratio(double aPitch) { return 0.125 * std::pow(32.0, aPitch); }

// The interval between two pitch values in cents, as the engine plays them.
double Cents(double aFrom, double aTo) { return 1200.0 * std::log2(Ratio(aTo) / Ratio(aFrom)); }

std::string Text(double aX) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6f", aX);
    return buf;
}

}  // namespace

int main() {
    gClib.mQuiet = true;
    SetNebioC(&gClib);
    SetClock(&gFakeClock);
    ReloadControlDefaults("/nonexistent/nebulae.opt");

    // 0 V gives code 2048 on the module (calibrated there: the offset is the
    // raw value at 0 V); every 0.2 of pitch is one octave.
    const int zero = 2048;
    HybridData pitch(4, "pitch", -0.3, 1.3, 0.6);
    pitch.SetCvOffset(RawCv(zero));

    // Encoder at the original pitch, no CV: exactly 0.6.
    double v = Settle(pitch, zero);
    Check(v == 0.6, "0 V and the encoder at 0.6: " + Text(v));

    // Whole octaves from the CV: exactly 0.6 + 0.2 n for 0 .. 1.0 (snapped),
    // within the tolerance above (1.2 is not snapped).
    for (int n = -3; n <= 3; ++n) {
        v = Settle(pitch, CodeFor(zero, n));
        double want = 0.6 + 0.2 * n;
        double tolerance = want <= 1.0 + 1e-9 ? 1e-12 : kTolerance;
        Check(std::fabs(v - want) < tolerance, std::to_string(n) + " octave(s) of CV: " + Text(v) + ", want " + Text(want));
    }

    // Semitones (1/12 octave each) over three octaves, the CV coming from
    // below and from above.
    for (int semi = -36; semi <= 30; ++semi) {
        if (semi % 12 == 0) continue;
        double want = 0.6 + 0.2 * semi / 12.0;
        for (double from : {-0.5, 0.5}) {
            Settle(pitch, CodeFor(zero, semi / 12.0 + from));
            v = Settle(pitch, CodeFor(zero, semi / 12.0));
            Check(std::fabs(v - want) < kTolerance,
                  std::to_string(semi) + " semitone(s): " + Text(v) + ", want " + Text(want));
        }
    }

    // Equal steps: every octave of CV between half octaves is 0.2 (linear),
    // each value reached the same way (from half an octave below).
    auto at = [&](double aOctaves) {
        Settle(pitch, CodeFor(zero, aOctaves - 0.5));
        return Settle(pitch, CodeFor(zero, aOctaves));
    };
    for (double o = -3.5; o < 2.5; o += 1.0) {
        double step = at(o + 1) - at(o);
        Check(std::fabs(step - 0.2) < 2 * kTolerance, "the octave from " + Text(o) + ": " + Text(step));
    }

    // An octave from any note, not only from the whole octaves: a note n
    // semitones from 0 V (by CV), then one volt more, must sound one octave
    // (1200 cents) higher, and one volt less one octave lower. Each of the two
    // values is within the tolerance, so the interval within twice of it.
    const double centsTolerance = 2 * kTolerance / (0.2 / 1200.0);
    for (int semi = -30; semi <= 18; ++semi) {
        if (semi % 12 == 0) continue;
        double base = at(semi / 12.0);
        double up = at(semi / 12.0 + 1), down = at(semi / 12.0 - 1);
        double c = Cents(base, up);
        Check(std::fabs(c - 1200.0) < centsTolerance,
              "octave up from " + std::to_string(semi) + " semitone(s): " + Text(c) + " cents");
        c = Cents(down, base);
        Check(std::fabs(c - 1200.0) < centsTolerance,
              "octave down from " + std::to_string(semi) + " semitone(s): " + Text(c) + " cents");
    }

    // The same with the note on the encoder (between the octaves) and the
    // octave from the CV: 0 V, then 1 V.
    for (int semi = 1; semi < 12; ++semi) {
        pitch.SetValue(0.6 + 0.2 * semi / 12.0);
        double base = at(0), up = at(1);
        double c = Cents(base, up);
        Check(std::fabs(c - 1200.0) < centsTolerance,
              "encoder " + std::to_string(semi) + " semitone(s) up, CV +1 V: " + Text(c) + " cents");
    }
    pitch.SetValue(0.6);

    // The encoder adds to the CV: one octave up on the encoder (0.8) and one
    // octave down on the CV is the original pitch again.
    pitch.SetValue(0.8);
    v = Settle(pitch, CodeFor(zero, -1));
    Check(v == 0.6, "encoder +1 octave, CV -1 octave: " + Text(v));
    pitch.SetValue(0.6);

    // The calibration: a module whose 0 V reads 30 codes off gives the same
    // pitch once its offset is the raw value at its own 0 V.
    HybridData other(4, "pitch", -0.3, 1.3, 0.6);
    other.SetCvOffset(RawCv(zero + 30));
    v = Settle(other, CodeFor(zero + 30, 1));
    Check(v == 0.8, "calibrated 0 V 30 codes off, +1 octave: " + Text(v));

    // The CV's own range: about +-0.695 around 0 V.
    v = Settle(pitch, 0);
    Check(std::fabs(v - (0.6 + RawCv(0) - RawCv(zero))) < kTolerance, "CV all the way up: " + Text(v));
    v = Settle(pitch, 4095);
    Check(std::fabs(v - (0.6 + RawCv(4095) - RawCv(zero))) < kTolerance, "CV all the way down: " + Text(v));

    // Limits: encoder and CV together stay within -0.3 .. 1.3.
    pitch.SetValue(1.3);
    v = Settle(pitch, 0);
    Check(v == 1.3, "encoder at the top and CV up: " + Text(v));
    pitch.SetValue(-0.3);
    v = Settle(pitch, 4095);
    Check(std::fabs(v - -0.3) < 1e-12, "encoder at the bottom and CV down: " + Text(v));

    // The other engines take the same pitch value through their nebconfig
    // block: 0.2 must be one octave there too. An exp curve over 5 octaves
    // (wave_tables: osc:pitch,/scsynth/freq,16.3515,523.248,exp) doubles the
    // frequency, a lin curve over 60 notes (audrey: page:pitch:note,...,16,76,
    // lin; miRings 24..84) adds 12 semitones, from every note.
    for (int semi = 0; semi <= 48; ++semi) {
        double p = 0.2 * semi / 12.0;
        double f1 = Scale(p, 16.3515, 523.248, "exp"), f2 = Scale(p + 0.2, 16.3515, 523.248, "exp");
        Check(std::fabs(1200.0 * std::log2(f2 / f1) - 1200.0) < 0.01,
              "exp curve, octave from " + std::to_string(semi) + " semitone(s): " + Text(f2 / f1));
        double n1 = Scale(p, 16, 76, "lin"), n2 = Scale(p + 0.2, 16, 76, "lin");
        Check(std::fabs(n2 - n1 - 12.0) < 1e-9,
              "lin curve, octave from " + std::to_string(semi) + " semitone(s): " + Text(n2 - n1));
    }

    if (gFailures) {
        std::printf("FAILED (%d failures)\n", gFailures);
        return 1;
    }
    std::printf("all pitch tests passed\n");
    return 0;
}

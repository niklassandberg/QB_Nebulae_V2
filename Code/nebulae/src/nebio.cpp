#include "nebio.h"
#include "nebassert.h"

#include <array>
#include <cmath>
#include <cstdlib>

#include "classlogger.h"

namespace neb::nebio {

namespace {
Logger gLog("Nebio");
bool gInputsReady = false;
bool gLedsReady = false;
// The LED chip's I2C bus can come after the program at boot: tried again.
bool gLedsTried = false;
double gNextLedTry = 0.0;
double gLastSnapshot = 0.0;
int gAdc[16] = {};
int gGpio[kGpioPins] = {};

int EncoderIndex(const std::string &aName) {
    if (aName == "pitch") return 0;
    NEB_ASSERT(aName == "speed", "no encoder %s", aName.c_str());
    return 1;
}

}  // namespace

NebioC &Inputs() {
    if (!gInputsReady) {
        if (TheNebioC().inputs_init() != 0)
            NLOG(gLog, ERROR, "nebio inputs init failed: %s", last_error().c_str());
        gInputsReady = true;
    }
    return TheNebioC();
}

long long snapshot() {
    NebioC &l = gInputsReady ? TheNebioC() : Inputs();
    long long n = l.snapshot();
    l.adc_codes(gAdc, 16);
    l.gpio_levels(gGpio, kGpioPins);
    gLastSnapshot = TheClock().time();
    return n;
}

int sr_bits() { return (gInputsReady ? TheNebioC() : Inputs()).sr_bits(); }

int gpio_level(int aPin) {
    if (TheClock().time() - gLastSnapshot > kSnapshotMaxAge) snapshot();
    int level = (0 <= aPin && aPin < kGpioPins) ? gGpio[aPin] : -1;
    if (level < 0) {
        NLOG(gLog, ERROR, "nebio: GPIO %d is not an input handled by nebio", aPin);
        return 1;
    }
    return level;
}

int adc_code(int aDevice, int aChannel) {
    if (!gInputsReady) Inputs();
    int k = aDevice * 8 + aChannel;
    if (k < 0) k += 16;
    NEB_ASSERT(k >= 0 && k < 16, "ADC %d channel %d", aDevice, aChannel);
    return gAdc[k];
}

const int *adc_codes() {
    if (!gInputsReady) Inputs();
    return gAdc;
}

int encoder_id(int aPinA, int aPinB) { return Inputs().encoder_id(aPinA, aPinB); }
int encoder_steps(int aId) { return Inputs().encoder_steps(aId); }

namespace {
const std::map<std::string, int, std::less<>> kButtonLeds = {{"record", 0}, {"next", 1}, {"source", 2}, {"freeze", 3}, {"reset", 4}};
const std::map<std::string, int, std::less<>> kRgbLeds = {{"pitch_pos", 0}, {"pitch_neg", 1}, {"speed_pos", 2}, {"speed_neg", 3}};
// The values last sent, by LED number: an unchanged LED is not sent again.
std::array<std::optional<double>, 5> gButtonLast;
std::array<std::optional<std::array<double, 4>>, 4> gRgbLast;
}  // namespace

void encoder_set_raw(const std::string &aName, bool aOn) {
    NebioC &l = Inputs();
    l.encoder_set_raw(EncoderIndex(aName), aOn ? 1 : 0);
    // nebio showed the engine's colours meanwhile.
    gRgbLast.fill(std::nullopt);
}

bool encoder_raw(const std::string &aName) {
    NebioC &l = Inputs();
    return l.encoder_raw(EncoderIndex(aName)) != 0;
}

void encoder_set_click(const std::string &aName, bool aOn) {
    NebioC &l = Inputs();
    l.encoder_set_click(EncoderIndex(aName), aOn ? 1 : 0);
}

namespace {
int EngineTarget(const std::string &aTarget) {
    if (aTarget == "sclang") return 1;
    NEB_ASSERT(aTarget == "osc", "no engine target %s", aTarget.c_str());
    return 2;
}
}  // namespace

void engine_set(const std::string &aTarget, const std::string &aPrefix) {
    TheNebioC().engine_set(EngineTarget(aTarget), aPrefix);
}

void engine_start_listener() {
    if (TheNebioC().sc_start_listener() != 0) NLOG(gLog, ERROR, "nebio: %s", last_error().c_str());
}

void set_eol(bool aHigh) { Inputs().set_eol(aHigh ? 1 : 0); }

std::tuple<int, int, int> set_input_rates(int aS, int aD, int aA) {
    if (TheNebioC().set_input_rates(aS, aD, aA) != 0)
        NLOG(gLog, ERROR, "nebio: %s", last_error().c_str());
    return input_rates();
}

std::tuple<int, int, int> input_rates() {
    NebioC &l = TheNebioC();
    int s = l.input_scan_hz();
    int d = l.input_digital_hz();
    int a = l.input_adc_hz();
    return {s, d, a};
}

void set_scan_jitter(double aFraction) { TheNebioC().set_scan_jitter(aFraction); }
void set_scan_trigger(bool aExternal) { TheNebioC().set_scan_trigger(aExternal ? 1 : 0); }
void scan_trigger() { TheNebioC().scan_trigger(); }

bool set_fast_gpio(bool aOn) {
    if (Inputs().set_fast_gpio(aOn ? 1 : 0) != 0)
        NLOG(gLog, ERROR, "nebio: %s", last_error().c_str());
    return fast_gpio();
}

bool fast_gpio() { return TheNebioC().fast_gpio() != 0; }

bool set_gate_interrupts(bool aOn, double aHoldoffMs) {
    NebioC &l = Inputs();
    // lround: to the nearest whole number, halves away from zero.
    l.set_gate_holdoff_us(static_cast<int>(std::lround(aHoldoffMs * 1000)));
    if (l.set_gate_interrupts(aOn ? 1 : 0) != 0)
        NLOG(gLog, ERROR, "nebio: %s", last_error().c_str());
    return l.gate_interrupts() != 0;
}

std::string stats() { return TheNebioC().stats(); }
void led_clear_sc() { TheNebioC().led_clear_sc(); }

NebioC &Leds() {
    if (!gLedsReady && TheClock().time() >= gNextLedTry) {
        if (!gLedsTried) {
            std::system("pkill -1 -x bootleds");
            TheClock().sleep(0.05);
        }
        if (TheNebioC().leds_init() == 0) {
            gLedsReady = true;
            if (gLedsTried) NLOG(gLog, INFO, "nebio LEDs ready");
        } else {
            if (!gLedsTried)
                NLOG(gLog, WARNING, "nebio LED init failed (trying again): %s", last_error().c_str());
            gNextLedTry = TheClock().time() + 0.5;
        }
        gLedsTried = true;
    }
    return TheNebioC();
}

void led_animation(const std::string &aColor, const std::string &aBehavior) { Leds().led_animation(aColor, aBehavior); }
void led_animation_stop() { Leds().led_animation_stop(); }
void led_set_dim(double aDim) { Leds().led_set_dim(aDim); }
void led_set_no_pwm(bool aOn) { Leds().led_set_no_pwm(aOn ? 1 : 0); }
void led_set_stagger(bool aOn) { Leds().led_set_stagger(aOn ? 1 : 0); }
void led_progress(double aFraction, double aSeconds) { Leds().led_progress(aFraction, aSeconds); }
void led_point(double aPosition, double aSpread, double aSeconds) {
    Leds().led_point(aPosition, aSpread, aSeconds);
}
// Only a flag: no reason to start the LEDs (leds()) for it.
void led_progress_shown(bool aOn) { TheNebioC().led_progress_shown(aOn ? 1 : 0); }

LedDriver::LedDriver() : mLib(&Leds()) {}

void LedDriver::Update() {
    Leds();
    if (mStaged) {
        mStaged = false;
        mLib->led_commit();
    }
}

void LedDriver::SetButtonLed(std::string_view aName, double aValue) {
    auto it = kButtonLeds.find(aName);
    if (it == kButtonLeds.end()) return;
    auto &last = gButtonLast[it->second];
    if (last == aValue) return;
    last = aValue;
    mStaged = true;
    mLib->led_set_button(it->second, aValue);
}

void LedDriver::SetRgb(std::string_view aName, double aR, double aG, double aB, double aBright) {
    auto it = kRgbLeds.find(aName);
    if (it == kRgbLeds.end()) return;
    std::array<double, 4> v{aR, aG, aB, aBright};
    auto &last = gRgbLast[it->second];
    if (last == v) return;
    last = v;
    mStaged = true;
    mLib->led_set_rgb(it->second, aR, aG, aB, aBright);
}
bool sc_open() {
    if (TheNebioC().sc_sender_open()) return true;
    if (TheNebioC().sc_open_sender() != 0) {
        NLOG(gLog, ERROR, "nebio: %s", last_error().c_str());
        return false;
    }
    return true;
}

void sc_close() { TheNebioC().sc_close_sender(); }

bool sc_is_open() { return TheNebioC().sc_sender_open() != 0; }

void sc_send(const std::string &aName, int aValue) { TheNebioC().sc_send_path_int("/sclang/" + aName, aValue); }

void sc_set_synth_down() { TheNebioC().sc_set_synth_down(); }

bool sc_wait_synth_up(double aTimeout) {
    double end = TheClock().time() + aTimeout;
    while (!TheNebioC().sc_synth_is_up()) {
        if (TheClock().time() >= end) return false;
        TheClock().sleep(0.01);
    }
    return true;
}

void sc_load(const std::string &aFile, const std::string &aRoutes) { TheNebioC().sc_load(aFile, aRoutes); }
void sc_send_path_float(const std::string &aPath, double aValue) { TheNebioC().sc_send_path_float(aPath, aValue); }

bool osc_open(int aPort) {
    if (TheNebioC().osc_open(aPort) != 0) {
        NLOG(gLog, ERROR, "nebio: %s", last_error().c_str());
        return false;
    }
    return true;
}

void osc_close() { TheNebioC().osc_close(); }
void osc_send(const std::string &aPath, double aValue) { TheNebioC().osc_send_float(aPath, aValue); }
void scsynth_set(int aBus, double aValue) { TheNebioC().scsynth_set(aBus, aValue); }
int card_clip_count() { return TheNebioC().card_clip_count(); }

std::string last_error() { return TheNebioC().last_error(); }

void ResetForTests() {
    gInputsReady = false;
    gLedsReady = false;
    gLedsTried = false;
    gNextLedTry = 0.0;
    gLastSnapshot = 0.0;
    for (int &v : gAdc) v = 0;
    for (int &v : gGpio) v = 0;
    gButtonLast.fill(std::nullopt);
    gRgbLast.fill(std::nullopt);
}

}  // namespace neb::nebio

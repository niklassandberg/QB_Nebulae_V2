// nebio.py without the LED part (ui.py's): the inputs snapshot and the SC,
// OSC and gate settings over nebio's C functions (NebioC).
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "nebio_api.h"
#include "textnum.h"

namespace neb::nebio {

constexpr int kAdcCv = 0;
constexpr int kAdcPot = 1;
constexpr double kSnapshotMaxAge = 0.25;
constexpr int kGpioPins = 64;

NebioC &Inputs();
NebioC &Leds();  // the LED driver set up on first use, as nebio.leds()
long long snapshot();
int sr_bits();
int gpio_level(int aPin);
int adc_code(int aDevice, int aChannel);
const int *adc_codes();  // filled in place by every snapshot()
int encoder_id(int aPinA, int aPinB);
int encoder_steps(int aId);
void encoder_set_raw(const std::string &aName, bool aOn);  // PyError KeyError: unknown name
bool encoder_raw(const std::string &aName);
void encoder_set_click(const std::string &aName, bool aOn);
// The bank's engine, "sclang" or "osc" (ENGINE_TARGETS): where the raw
// encoders go, as "<prefix>/enc/<name>".
void engine_set(const std::string &aTarget, const std::string &aPrefix);  // PyError KeyError: unknown target
// The engine's LED colours (/neb/led/...) and sclang's /neb/sc/up, on 3011.
void engine_start_listener();
void set_eol(bool aHigh);
std::tuple<int, int, int> set_input_rates(int aScan, int aDigital, int aAdc);
std::tuple<int, int, int> input_rates();
void set_scan_jitter(double aFraction);
void set_scan_trigger(bool aExternal);
void scan_trigger();
bool set_fast_gpio(bool aOn);
bool fast_gpio();
bool set_gate_interrupts(bool aOn, double aHoldoffMs);
std::string stats();
void led_clear_sc();
void led_animation(const std::string &aColor, const std::string &aBehavior = "cycle");
void led_animation_stop();
void led_set_dim(double aDim);
void led_set_no_pwm(bool aOn);
void led_set_stagger(bool aOn);
// The button LEDs as a bar, 0..1 (nebio_led_progress); < 0: off; seconds > 0:
// off by itself that long after the call.
void led_progress(double aFraction, double aSeconds = 0);
// One point instead of a bar (nebio_led_point): position 0..1, spread 0..1.
void led_point(double aPosition, double aSpread, double aSeconds = 0);
// false while Nebulae needs the button LEDs itself: the bar or point is kept,
// not shown (nebio_led_progress_shown).
void led_progress_shown(bool aOn);

// Color(r, g, b), 0-4095 each, white without arguments.
struct Color {
    double r = 4095, g = 4095, b = 4095;
    double Red() const { return r; }
    double Green() const { return g; }
    double Blue() const { return b; }
};

// Staged values become visible on update(); a value only goes to nebio
// when it changed (the last ones are shared by every LedDriver).
class LedDriver {
public:
    LedDriver();
    void Update();
    void SetButtonLed(std::string_view aName, double aValue);  // record next source freeze reset
    void SetRgb(std::string_view aName, double aR, double aG, double aB, double aBright);  // pitch_pos ...
    void Cleanup() {}

private:
    NebioC *mLib;
    bool mStaged = true;
};
bool sc_open();
void sc_close();
bool sc_is_open();
// Nebulae's own "/sclang/<name> <value>" (kSclangReserved).
void sc_send(const std::string &aName, int aValue = 0);
void sc_set_synth_down();
// True as soon as sclang sent /neb/sc/up, false after timeout seconds.
bool sc_wait_synth_up(double aTimeout);
void sc_load(const std::string &aFile, const std::string &aRoutes);
void sc_send_path_float(const std::string &aPath, double aValue);
bool osc_open(int aPort);
void osc_close();
void osc_send(const std::string &aPath, double aValue);
// /c_set on scsynth's control bus (the "/scsynth/<name>" lines of an .scd).
void scsynth_set(int aBus, double aValue);
int card_clip_count();
std::string last_error();

void ResetForTests();  // the module state as after import

}  // namespace neb::nebio

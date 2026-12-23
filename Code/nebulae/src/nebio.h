// nebio.py without the LED part (ui.py's): the inputs snapshot and the SC,
// OSC and gate settings over nebio's C functions (NebioC).
#pragma once

#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "nebio_api.h"
#include "pyvalue.h"

namespace neb::nebio {

constexpr int ADC_CV = 0;
constexpr int ADC_POT = 1;
constexpr double SNAPSHOT_MAX_AGE = 0.25;
constexpr int GPIO_PINS = 64;

NebioC &inputs();
NebioC &leds();  // the LED driver set up on first use, as nebio.leds()
long long snapshot();
int sr_bits();
int gpio_level(int pin);
int adc_code(int device, int channel);
const int *adc_codes();  // filled in place by every snapshot()
int encoder_id(int pin_a, int pin_b);
int encoder_steps(int id);
void encoder_set_raw(const std::string &name, bool on);  // PyError KeyError: unknown name
bool encoder_raw(const std::string &name);
void encoder_set_click(const std::string &name, bool on);
// The bank's engine, "sclang" or "osc" (ENGINE_TARGETS): where the raw
// encoders go, as "<prefix>/enc/<name>".
void engine_set(const std::string &target, const std::string &prefix);  // PyError KeyError: unknown target
// The engine's LED colours (/neb/led/...) and sclang's /neb/sc/up, on 3011.
void engine_start_listener();
void set_eol(bool high);
std::tuple<int, int, int> set_input_rates(const Value &scan, const Value &digital, const Value &adc);
std::tuple<int, int, int> input_rates();
void set_scan_jitter(double fraction);
void set_scan_trigger(bool external);
void scan_trigger();
bool set_fast_gpio(bool on);
bool fast_gpio();
bool set_gate_interrupts(bool on, double holdoff_ms);
std::string stats();
void led_clear_sc();
void led_animation(const std::string &color, const std::string &behavior = "cycle");
void led_animation_stop();
void led_set_dim(double dim);
void led_set_no_pwm(bool on);
void led_set_stagger(bool on);
// The button LEDs as a bar, 0..1 (nebio_led_progress); < 0: off; seconds > 0:
// off by itself that long after the call.
void led_progress(double fraction, double seconds = 0);
// One point instead of a bar (nebio_led_point): position 0..1, spread 0..1.
void led_point(double position, double spread, double seconds = 0);
// false while Nebulae needs the button LEDs itself: the bar or point is kept,
// not shown (nebio_led_progress_shown).
void led_progress_shown(bool on);

// Color(r, g, b), 0-4095 each, white without arguments.
struct Color {
    double r = 4095, g = 4095, b = 4095;
    double red() const { return r; }
    double green() const { return g; }
    double blue() const { return b; }
};

// Staged values become visible on update(); a value only goes to nebio
// when it changed (the last ones are shared by every LedDriver).
class LedDriver {
public:
    LedDriver();
    void update();
    void set_button_led(const std::string &name, double value);  // record next source freeze reset
    void set_rgb(const std::string &name, double r, double g, double b, double bright);  // pitch_pos ...
    void cleanup() {}

private:
    NebioC *lib_;
    bool staged_ = true;
};
bool sc_open();
void sc_close();
bool sc_is_open();
// Nebulae's own "/sclang/<name> <value>" (SCLANG_RESERVED).
void sc_send(const std::string &name, int value = 0);
void sc_set_synth_down();
// True as soon as sclang sent /neb/sc/up, false after timeout seconds.
bool sc_wait_synth_up(double timeout);
void sc_load(const std::string &file, const std::string &routes);
void sc_send_path_float(const std::string &path, double value);
bool osc_open(int port);
void osc_close();
void osc_send(const std::string &path, double value);
// /c_set on scsynth's control bus (the "/scsynth/<name>" lines of an .scd).
void scsynth_set(int bus, double value);
int card_clip_count();
std::string last_error();

void resetForTests();  // the module state as after import

}  // namespace neb::nebio

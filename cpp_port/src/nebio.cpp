#include "nebio.h"

#include <array>
#include <cmath>
#include <cstdlib>

#include "classlogger.h"

namespace neb::nebio {

namespace {
Logger log_("Nebio");
bool inputsReady = false;
bool ledsReady = false;
// The LED chip's I2C bus can come after the program at boot: tried again.
bool ledsTried = false;
double nextLedTry = 0.0;
double lastSnapshot = 0.0;
int adc[16] = {};
int gpio[GPIO_PINS] = {};

int encoderIndex(const std::string &name) {
    if (name == "pitch") return 0;
    if (name == "speed") return 1;
    throw PyError("KeyError", name);
}

}  // namespace

NebioC &inputs() {
    if (!inputsReady) {
        if (nebioC().inputs_init() != 0)
            NLOG(log_, ERROR, "nebio inputs init failed: %s", last_error().c_str());
        inputsReady = true;
    }
    return nebioC();
}

long long snapshot() {
    NebioC &l = inputsReady ? nebioC() : inputs();
    long long n = l.snapshot();
    l.adc_codes(adc, 16);
    l.gpio_levels(gpio, GPIO_PINS);
    lastSnapshot = clock().time();
    return n;
}

int sr_bits() { return (inputsReady ? nebioC() : inputs()).sr_bits(); }

int gpio_level(int pin) {
    if (clock().time() - lastSnapshot > SNAPSHOT_MAX_AGE) snapshot();
    int level = (0 <= pin && pin < GPIO_PINS) ? gpio[pin] : -1;
    if (level < 0) {
        NLOG(log_, ERROR, "nebio: GPIO %d is not an input handled by nebio", pin);
        return 1;
    }
    return level;
}

int adc_code(int device, int channel) {
    if (!inputsReady) inputs();
    int k = device * 8 + channel;
    if (k < 0) k += 16;
    if (k < 0 || k >= 16) throw PyError("IndexError", "invalid index");
    return adc[k];
}

const int *adc_codes() {
    if (!inputsReady) inputs();
    return adc;
}

int encoder_id(int pin_a, int pin_b) { return inputs().encoder_id(pin_a, pin_b); }
int encoder_steps(int id) { return inputs().encoder_steps(id); }

namespace {
const std::map<std::string, int> BUTTON_LEDS = {{"record", 0}, {"next", 1}, {"source", 2}, {"freeze", 3}, {"reset", 4}};
const std::map<std::string, int> RGB_LEDS = {{"pitch_pos", 0}, {"pitch_neg", 1}, {"speed_pos", 2}, {"speed_neg", 3}};
std::map<std::string, double> buttonLast;
std::map<std::string, std::array<double, 4>> rgbLast;
}  // namespace

void encoder_set_raw(const std::string &name, bool on) {
    NebioC &l = inputs();
    l.encoder_set_raw(encoderIndex(name), on ? 1 : 0);
    // nebio showed the engine's colours meanwhile.
    rgbLast.clear();
}

bool encoder_raw(const std::string &name) {
    NebioC &l = inputs();
    return l.encoder_raw(encoderIndex(name)) != 0;
}

void encoder_set_click(const std::string &name, bool on) {
    NebioC &l = inputs();
    l.encoder_set_click(encoderIndex(name), on ? 1 : 0);
}

namespace {
int engineTarget(const std::string &target) {
    if (target == "sclang") return 1;
    if (target == "osc") return 2;
    throw PyError("KeyError", target);
}
}  // namespace

void engine_set(const std::string &target, const std::string &prefix) {
    nebioC().engine_set(engineTarget(target), prefix);
}

void engine_start_listener() {
    if (nebioC().sc_start_listener() != 0) NLOG(log_, ERROR, "nebio: %s", last_error().c_str());
}

void set_eol(bool high) { inputs().set_eol(high ? 1 : 0); }

std::tuple<int, int, int> set_input_rates(const Value &scan, const Value &digital, const Value &adcHz) {
    int s = static_cast<int>(toInt(scan)), d = static_cast<int>(toInt(digital)), a = static_cast<int>(toInt(adcHz));
    if (nebioC().set_input_rates(s, d, a) != 0)
        NLOG(log_, ERROR, "nebio: %s", last_error().c_str());
    return input_rates();
}

std::tuple<int, int, int> input_rates() {
    NebioC &l = nebioC();
    int s = l.input_scan_hz();
    int d = l.input_digital_hz();
    int a = l.input_adc_hz();
    return {s, d, a};
}

void set_scan_jitter(double fraction) { nebioC().set_scan_jitter(fraction); }
void set_scan_trigger(bool external) { nebioC().set_scan_trigger(external ? 1 : 0); }
void scan_trigger() { nebioC().scan_trigger(); }

bool set_fast_gpio(bool on) {
    if (inputs().set_fast_gpio(on ? 1 : 0) != 0)
        NLOG(log_, ERROR, "nebio: %s", last_error().c_str());
    return fast_gpio();
}

bool fast_gpio() { return nebioC().fast_gpio() != 0; }

bool set_gate_interrupts(bool on, double holdoff_ms) {
    NebioC &l = inputs();
    l.set_gate_holdoff_us(static_cast<int>(pyRound0(holdoff_ms * 1000)));
    if (l.set_gate_interrupts(on ? 1 : 0) != 0)
        NLOG(log_, ERROR, "nebio: %s", last_error().c_str());
    return l.gate_interrupts() != 0;
}

std::string stats() { return nebioC().stats(); }
void led_clear_sc() { nebioC().led_clear_sc(); }

NebioC &leds() {
    if (!ledsReady && clock().time() >= nextLedTry) {
        if (!ledsTried) {
            std::system("pkill -1 -f /home/alarm/QB_Nebulae_V2/Code/nebulae/bootleds.py");
            clock().sleep(0.05);
        }
        if (nebioC().leds_init() == 0) {
            ledsReady = true;
            if (ledsTried) NLOG(log_, INFO, "nebio LEDs ready");
        } else {
            if (!ledsTried)
                NLOG(log_, WARNING, "nebio LED init failed (trying again): %s", last_error().c_str());
            nextLedTry = clock().time() + 0.5;
        }
        ledsTried = true;
    }
    return nebioC();
}

void led_animation(const std::string &color, const std::string &behavior) { leds().led_animation(color, behavior); }
void led_animation_stop() { leds().led_animation_stop(); }
void led_set_dim(double dim) { leds().led_set_dim(dim); }
void led_set_no_pwm(bool on) { leds().led_set_no_pwm(on ? 1 : 0); }
void led_set_stagger(bool on) { leds().led_set_stagger(on ? 1 : 0); }
void led_progress(double fraction, double seconds) { leds().led_progress(fraction, seconds); }
void led_point(double position, double spread, double seconds) {
    leds().led_point(position, spread, seconds);
}
// Only a flag: no reason to start the LEDs (leds()) for it.
void led_progress_shown(bool on) { nebioC().led_progress_shown(on ? 1 : 0); }

LedDriver::LedDriver() : lib_(&leds()) {}

void LedDriver::update() {
    leds();
    if (staged_) {
        staged_ = false;
        lib_->led_commit();
    }
}

void LedDriver::set_button_led(const std::string &name, double value) {
    auto it = BUTTON_LEDS.find(name);
    if (it == BUTTON_LEDS.end()) return;
    auto last = buttonLast.find(name);
    if (last != buttonLast.end() && last->second == value) return;
    buttonLast[name] = value;
    staged_ = true;
    lib_->led_set_button(it->second, value);
}

void LedDriver::set_rgb(const std::string &name, double r, double g, double b, double bright) {
    auto it = RGB_LEDS.find(name);
    if (it == RGB_LEDS.end()) return;
    std::array<double, 4> v{r, g, b, bright};
    auto last = rgbLast.find(name);
    if (last != rgbLast.end() && last->second == v) return;
    rgbLast[name] = v;
    staged_ = true;
    lib_->led_set_rgb(it->second, r, g, b, bright);
}
bool sc_open() {
    if (nebioC().sc_sender_open()) return true;
    if (nebioC().sc_open_sender() != 0) {
        NLOG(log_, ERROR, "nebio: %s", last_error().c_str());
        return false;
    }
    return true;
}

void sc_close() { nebioC().sc_close_sender(); }

bool sc_is_open() { return nebioC().sc_sender_open() != 0; }

void sc_send(const std::string &name, int value) { nebioC().sc_send_path_int("/sclang/" + name, value); }

void sc_set_synth_down() { nebioC().sc_set_synth_down(); }

bool sc_wait_synth_up(double timeout) {
    double end = clock().time() + timeout;
    while (!nebioC().sc_synth_is_up()) {
        if (clock().time() >= end) return false;
        clock().sleep(0.01);
    }
    return true;
}

void sc_load(const std::string &file, const std::string &routes) { nebioC().sc_load(file, routes); }
void sc_send_path_float(const std::string &path, double value) { nebioC().sc_send_path_float(path, value); }

bool osc_open(int port) {
    if (nebioC().osc_open(port) != 0) {
        NLOG(log_, ERROR, "nebio: %s", last_error().c_str());
        return false;
    }
    return true;
}

void osc_close() { nebioC().osc_close(); }
void osc_send(const std::string &path, double value) { nebioC().osc_send_float(path, value); }
void scsynth_set(int bus, double value) { nebioC().scsynth_set(bus, value); }
int card_clip_count() { return nebioC().card_clip_count(); }

std::string last_error() { return nebioC().last_error(); }

void resetForTests() {
    inputsReady = false;
    ledsReady = false;
    ledsTried = false;
    nextLedTry = 0.0;
    lastSnapshot = 0.0;
    for (int &v : adc) v = 0;
    for (int &v : gpio) v = 0;
    buttonLast.clear();
    rgbLast.clear();
}

}  // namespace neb::nebio

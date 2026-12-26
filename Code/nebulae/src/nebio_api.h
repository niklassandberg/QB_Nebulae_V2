// What the port needs from outside: nebio's C functions (Code/nebio/include/
// nebio.h), Csound's channels, the clock and random numbers. Production code
// passes the real ones (nebio_c_real.cpp); tests pass fakes.
#pragma once

#include <string>
#include <vector>

#include "textnum.h"

namespace neb {

class NebioC {
public:
    virtual ~NebioC() = default;
    virtual int inputs_init() = 0;
    virtual std::string last_error() = 0;
    virtual long long snapshot() = 0;
    virtual int sr_bits() = 0;
    virtual int adc_codes(int *aOut, int aN) = 0;
    virtual int gpio_levels(int *aOut, int aN) = 0;
    virtual int encoder_id(int aPinA, int aPinB) = 0;
    virtual int encoder_steps(int aId) = 0;
    virtual void encoder_set_raw(int aId, int aOn) = 0;
    virtual int encoder_raw(int aId) = 0;
    virtual void encoder_set_click(int aId, int aOn) = 0;
    virtual void engine_set(int aTarget, const std::string &aPrefix) = 0;
    virtual void set_eol(int aHigh) = 0;
    virtual int set_input_rates(int aScan, int aDigital, int aAdc) = 0;
    virtual int input_scan_hz() = 0;
    virtual int input_digital_hz() = 0;
    virtual int input_adc_hz() = 0;
    virtual void set_scan_jitter(double aFraction) = 0;
    virtual void set_scan_trigger(int aExternal) = 0;
    virtual void scan_trigger() = 0;
    virtual int set_fast_gpio(int aOn) = 0;
    virtual int fast_gpio() = 0;
    virtual int set_gate_interrupts(int aOn) = 0;
    virtual int gate_interrupts() = 0;
    virtual void set_gate_holdoff_us(int aUs) = 0;
    virtual std::string stats() = 0;
    virtual void led_clear_sc() = 0;
    virtual int leds_init() = 0;
    virtual void led_animation_stop() = 0;
    virtual void led_set_button(int aId, double aBrightness) = 0;
    virtual void led_set_rgb(int aId, double aR, double aG, double aB, double aBrightness) = 0;
    virtual void led_commit() = 0;
    virtual void led_animation(const std::string &aColor, const std::string &aBehavior) = 0;
    virtual void led_set_dim(double aDim) = 0;
    virtual void led_set_no_pwm(int aOn) = 0;
    virtual void led_set_stagger(int aOn) = 0;
    virtual void led_progress(double aFraction, double aSeconds) = 0;
    virtual void led_point(double aPosition, double aSpread, double aSeconds) = 0;
    virtual void led_progress_shown(int aOn) = 0;
    virtual void shutdown() = 0;
    virtual int sc_open_sender() = 0;
    virtual void sc_close_sender() = 0;
    virtual int sc_sender_open() = 0;
    virtual int sc_start_listener() = 0;
    virtual void sc_stop_listener() = 0;
    virtual int sc_listener_running() = 0;
    virtual void sc_send_path_int(const std::string &aPath, int aValue) = 0;
    virtual void sc_send_path_float(const std::string &aPath, double aValue) = 0;
    virtual void sc_load(const std::string &aFile, const std::string &aRoutes) = 0;
    virtual int sc_synth_is_up() = 0;
    virtual void sc_set_synth_down() = 0;
    virtual int card_clip_count() = 0;
    virtual int osc_open(int aPort) = 0;
    virtual void osc_close() = 0;
    virtual void osc_send_float(const std::string &aPath, double aValue) = 0;
    virtual void scsynth_set(int aBus, double aValue) = 0;
};

// time.time() and time.sleep().
class Clock {
public:
    virtual ~Clock() = default;
    virtual double time() = 0;
    virtual void sleep(double aSeconds) = 0;
};

// random.randint(a, b) and random.random().
class Random {
public:
    virtual ~Random() = default;
    virtual int randint(int aA, int aB) = 0;
    virtual double random() = 0;
};

// Csound's control channels (ctcsound channelPtr / setControlChannel) and
// function tables (table).
class Csound {
public:
    virtual ~Csound() = default;
    virtual double *ChannelPtr(const std::string &aName, int aFlags) = 0;
    virtual void SetControlChannel(const std::string &aName, double aValue) = 0;
    virtual std::vector<double> table(int aNumber) = 0;
};

constexpr int kCsoundControlChannel = 1;
constexpr int kCsoundInputChannel = 16;
constexpr int kCsoundOutputChannel = 32;

// The process-wide ones, as the Python modules share theirs.
NebioC &TheNebioC();
Clock &TheClock();
Random &random();
void SetNebioC(NebioC *aC);
void SetClock(Clock *aC);
void SetRandom(Random *aR);

}  // namespace neb

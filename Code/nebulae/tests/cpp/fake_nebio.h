// The fakes under Nebulae for the tests: nebio's C functions (every call
// logged as text, unless quiet) and the clock. The scenario runner and
// pitch_tests use them.
#pragma once

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "nebio_api.h"
#include "value.h"

namespace neb::fakes {

inline std::string Esc(const std::string &aS) {
    std::string out;
    for (char c : aS) out += c == '\n' ? std::string("\\n") : std::string(1, c);
    return out;
}

// A number as "n:<value>", whatever its C++ or Python type: the trace checks
// values, not types (what goes out is typed by the nebio call, e.g.
// sc_send_path_int or sc_send_path_float). Whole numbers without ".0", no -0.
inline std::string Num(double aX) {
    if (aX == 0.0) return "n:0";
    if (std::isfinite(aX) && aX == std::trunc(aX) && std::fabs(aX) < 1e15)
        return "n:" + std::to_string(static_cast<long long>(aX));
    return "n:" + PyRepr(aX);
}

inline std::string Fmt(const Value &aV) {
    switch (aV.type) {
    case Value::None: return "None";
    case Value::Bool: return Num(aV.b ? 1 : 0);
    case Value::Int:
        return std::llabs(aV.i) < 1000000000000000LL ? Num(static_cast<double>(aV.i))
                                                    : "n:" + std::to_string(aV.i);
    case Value::Float: return Num(aV.f);
    case Value::Str: return "s:" + Esc(aV.s);
    case Value::List: {
        std::string out = "[";
        for (size_t k = 0; k < aV.list.size(); ++k) out += (k ? "," : "") + Fmt(aV.list[k]);
        return out + "]";
    }
    }
    return "?";
}

inline Value B(bool aB) { return Value::Boolean(aB); }
inline Value S(const std::string &aS) { return Value::Text(aS); }
inline Value L(std::vector<Value> aV) { return Value::Of(std::move(aV)); }

class FakeClock : public Clock {
public:
    double t = 1000.0;
    double time() override { return t; }
    void sleep(double aS) override { t += aS; }
};

class FakeNebioC : public NebioC {
public:
    std::vector<std::string> calls;
    bool quiet = false;  // "calls.quiet 1": no call log (benchmarks)
    int adc[16] = {};
    int gpio[64];
    int sr = 0;
    long long snapN = 0;
    std::map<std::string, Value> ret;

    FakeNebioC() {
        for (int &g : gpio) g = -1;
    }
    void Log(const std::string &aName, std::vector<Value> aArgs) {
        if (quiet) return;
        std::string s = aName + "(";
        for (size_t k = 0; k < aArgs.size(); ++k) s += (k ? "," : "") + Fmt(aArgs[k]);
        calls.push_back(s + ")");
    }
    int R(const std::string &aName) {
        auto it = ret.find(aName);
        return it == ret.end() ? 0 : static_cast<int>(ToInt(it->second));
    }
    int Call(const std::string &aName, std::vector<Value> aArgs = {}) {
        Log(aName, std::move(aArgs));
        return R(aName);
    }

    int inputs_init() override { return Call("inputs_init"); }
    std::string last_error() override { return "fake error"; }
    long long snapshot() override { return ++snapN; }
    int sr_bits() override { return sr; }
    int adc_codes(int *aOut, int aN) override {
        for (int i = 0; i < aN; ++i) aOut[i] = adc[i];
        return aN;
    }
    int gpio_levels(int *aOut, int aN) override {
        for (int i = 0; i < aN; ++i) aOut[i] = gpio[i];
        return aN;
    }
    // "encid": an id per encoder (by its first pin), "turn": its next steps,
    // one per call; else what "ret" gives.
    std::map<int, int> encIds;
    std::map<int, std::deque<int>> turns;
    int encoder_id(int aA, int aB) override {
        int r = Call("encoder_id", {I(aA), I(aB)});
        auto it = encIds.find(aA);
        return it == encIds.end() ? r : it->second;
    }
    int encoder_steps(int aId) override {
        int r = Call("encoder_steps", {I(aId)});
        if (encIds.empty()) return r;
        auto &q = turns[aId];
        if (q.empty()) return 0;
        r = q.front();
        q.pop_front();
        return r;
    }
    void encoder_set_raw(int aId, int aOn) override { Call("encoder_set_raw", {I(aId), I(aOn)}); }
    int encoder_raw(int aId) override { return Call("encoder_raw", {I(aId)}); }
    void encoder_set_click(int aId, int aOn) override { Call("encoder_set_click", {I(aId), I(aOn)}); }
    void engine_set(int aTarget, const std::string &aPrefix) override { Call("engine_set", {I(aTarget), S(aPrefix)}); }
    void set_eol(int aH) override { Call("set_eol", {I(aH)}); }
    int set_input_rates(int aS, int aD, int aA) override { return Call("set_input_rates", {I(aS), I(aD), I(aA)}); }
    int input_scan_hz() override { return Call("input_scan_hz"); }
    int input_digital_hz() override { return Call("input_digital_hz"); }
    int input_adc_hz() override { return Call("input_adc_hz"); }
    void set_scan_jitter(double aF) override { Call("set_scan_jitter", {F(aF)}); }
    void set_scan_trigger(int aE) override { Call("set_scan_trigger", {I(aE)}); }
    void scan_trigger() override { Call("scan_trigger"); }
    int set_fast_gpio(int aOn) override { return Call("set_fast_gpio", {I(aOn)}); }
    int fast_gpio() override { return Call("fast_gpio"); }
    int set_gate_interrupts(int aOn) override { return Call("set_gate_interrupts", {I(aOn)}); }
    int gate_interrupts() override { return Call("gate_interrupts"); }
    void set_gate_holdoff_us(int aUs) override { Call("set_gate_holdoff_us", {I(aUs)}); }
    std::string stats() override { return "fake stats"; }
    void led_clear_sc() override { Call("led_clear_sc"); }
    int leds_init() override { return Call("leds_init"); }
    void led_animation_stop() override { Call("led_animation_stop"); }
    void led_set_button(int aId, double aB) override { Call("led_set_button", {I(aId), F(aB)}); }
    void led_set_rgb(int aId, double aR, double aG, double aB, double aBr) override {
        Call("led_set_rgb", {I(aId), F(aR), F(aG), F(aB), F(aBr)});
    }
    void led_commit() override { Call("led_commit"); }
    void led_animation(const std::string &aC, const std::string &aB) override { Call("led_animation", {S(aC), S(aB)}); }
    void led_set_dim(double aD) override { Call("led_set_dim", {F(aD)}); }
    void led_set_no_pwm(int aOn) override { Call("led_set_no_pwm", {I(aOn)}); }
    void led_set_stagger(int aOn) override { Call("led_set_stagger", {I(aOn)}); }
    void led_progress(double aFraction, double aSeconds) override {
        Call("led_progress", {F(aFraction), F(aSeconds)});
    }
    void led_point(double aPosition, double aSpread, double aSeconds) override {
        Call("led_point", {F(aPosition), F(aSpread), F(aSeconds)});
    }
    // Not in the trace: C++ only (the Python originals have no bar), and
    // every mode change calls it.
    void led_progress_shown(int) override {}
    void shutdown() override { Call("shutdown"); }
    int sc_open_sender() override { return Call("sc_open_sender"); }
    void sc_close_sender() override { Call("sc_close_sender"); }
    int sc_sender_open() override { return Call("sc_sender_open"); }
    int sc_start_listener() override { return Call("sc_start_listener"); }
    void sc_stop_listener() override { Call("sc_stop_listener"); }
    int sc_listener_running() override { return Call("sc_listener_running"); }
    void sc_send_path_int(const std::string &aP, int aV) override { Call("sc_send_path_int", {S(aP), I(aV)}); }
    void sc_send_path_float(const std::string &aP, double aV) override { Call("sc_send_path_float", {S(aP), F(aV)}); }
    void sc_load(const std::string &aF, const std::string &aR) override { Call("sc_load", {S(aF), S(aR)}); }
    int sc_synth_is_up() override { return Call("sc_synth_is_up"); }
    void sc_set_synth_down() override { Call("sc_set_synth_down"); }
    int card_clip_count() override { return Call("card_clip_count"); }
    int osc_open(int aPort) override { return Call("osc_open", {I(aPort)}); }
    void osc_close() override { Call("osc_close"); }
    void osc_send_float(const std::string &aP, double aV) override { Call("osc_send_float", {S(aP), F(aV)}); }
    void scsynth_set(int aBus, double aV) override { Call("scsynth_set", {I(aBus), F(aV)}); }
};

}  // namespace neb::fakes

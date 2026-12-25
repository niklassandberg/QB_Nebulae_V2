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

inline std::string esc(const std::string &s) {
    std::string out;
    for (char c : s) out += c == '\n' ? std::string("\\n") : std::string(1, c);
    return out;
}

// A number as "n:<value>", whatever its C++ or Python type: the trace checks
// values, not types (what goes out is typed by the nebio call, e.g.
// sc_send_path_int or sc_send_path_float). Whole numbers without ".0", no -0.
inline std::string num(double x) {
    if (x == 0.0) return "n:0";
    if (std::isfinite(x) && x == std::trunc(x) && std::fabs(x) < 1e15)
        return "n:" + std::to_string(static_cast<long long>(x));
    return "n:" + pyRepr(x);
}

inline std::string fmt(const Value &v) {
    switch (v.type) {
    case Value::None: return "None";
    case Value::Bool: return num(v.b ? 1 : 0);
    case Value::Int:
        return std::llabs(v.i) < 1000000000000000LL ? num(static_cast<double>(v.i))
                                                    : "n:" + std::to_string(v.i);
    case Value::Float: return num(v.f);
    case Value::Str: return "s:" + esc(v.s);
    case Value::List: {
        std::string out = "[";
        for (size_t k = 0; k < v.list.size(); ++k) out += (k ? "," : "") + fmt(v.list[k]);
        return out + "]";
    }
    }
    return "?";
}

inline Value B(bool b) { return Value::boolean(b); }
inline Value S(const std::string &s) { return Value::str(s); }
inline Value L(std::vector<Value> v) { return Value::of(std::move(v)); }

class FakeClock : public Clock {
public:
    double t = 1000.0;
    double time() override { return t; }
    void sleep(double s) override { t += s; }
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
    void log(const std::string &name, std::vector<Value> args) {
        if (quiet) return;
        std::string s = name + "(";
        for (size_t k = 0; k < args.size(); ++k) s += (k ? "," : "") + fmt(args[k]);
        calls.push_back(s + ")");
    }
    int r(const std::string &name) {
        auto it = ret.find(name);
        return it == ret.end() ? 0 : static_cast<int>(toInt(it->second));
    }
    int call(const std::string &name, std::vector<Value> args = {}) {
        log(name, std::move(args));
        return r(name);
    }

    int inputs_init() override { return call("inputs_init"); }
    std::string last_error() override { return "fake error"; }
    long long snapshot() override { return ++snapN; }
    int sr_bits() override { return sr; }
    int adc_codes(int *out, int n) override {
        for (int i = 0; i < n; ++i) out[i] = adc[i];
        return n;
    }
    int gpio_levels(int *out, int n) override {
        for (int i = 0; i < n; ++i) out[i] = gpio[i];
        return n;
    }
    // "encid": an id per encoder (by its first pin), "turn": its next steps,
    // one per call; else what "ret" gives.
    std::map<int, int> encIds;
    std::map<int, std::deque<int>> turns;
    int encoder_id(int a, int b) override {
        int r = call("encoder_id", {I(a), I(b)});
        auto it = encIds.find(a);
        return it == encIds.end() ? r : it->second;
    }
    int encoder_steps(int id) override {
        int r = call("encoder_steps", {I(id)});
        if (encIds.empty()) return r;
        auto &q = turns[id];
        if (q.empty()) return 0;
        r = q.front();
        q.pop_front();
        return r;
    }
    void encoder_set_raw(int id, int on) override { call("encoder_set_raw", {I(id), I(on)}); }
    int encoder_raw(int id) override { return call("encoder_raw", {I(id)}); }
    void encoder_set_click(int id, int on) override { call("encoder_set_click", {I(id), I(on)}); }
    void engine_set(int target, const std::string &prefix) override { call("engine_set", {I(target), S(prefix)}); }
    void set_eol(int h) override { call("set_eol", {I(h)}); }
    int set_input_rates(int s, int d, int a) override { return call("set_input_rates", {I(s), I(d), I(a)}); }
    int input_scan_hz() override { return call("input_scan_hz"); }
    int input_digital_hz() override { return call("input_digital_hz"); }
    int input_adc_hz() override { return call("input_adc_hz"); }
    void set_scan_jitter(double f) override { call("set_scan_jitter", {F(f)}); }
    void set_scan_trigger(int e) override { call("set_scan_trigger", {I(e)}); }
    void scan_trigger() override { call("scan_trigger"); }
    int set_fast_gpio(int on) override { return call("set_fast_gpio", {I(on)}); }
    int fast_gpio() override { return call("fast_gpio"); }
    int set_gate_interrupts(int on) override { return call("set_gate_interrupts", {I(on)}); }
    int gate_interrupts() override { return call("gate_interrupts"); }
    void set_gate_holdoff_us(int us) override { call("set_gate_holdoff_us", {I(us)}); }
    std::string stats() override { return "fake stats"; }
    void led_clear_sc() override { call("led_clear_sc"); }
    int leds_init() override { return call("leds_init"); }
    void led_animation_stop() override { call("led_animation_stop"); }
    void led_set_button(int id, double b) override { call("led_set_button", {I(id), F(b)}); }
    void led_set_rgb(int id, double r, double g, double b, double br) override {
        call("led_set_rgb", {I(id), F(r), F(g), F(b), F(br)});
    }
    void led_commit() override { call("led_commit"); }
    void led_animation(const std::string &c, const std::string &b) override { call("led_animation", {S(c), S(b)}); }
    void led_set_dim(double d) override { call("led_set_dim", {F(d)}); }
    void led_set_no_pwm(int on) override { call("led_set_no_pwm", {I(on)}); }
    void led_set_stagger(int on) override { call("led_set_stagger", {I(on)}); }
    void led_progress(double fraction, double seconds) override {
        call("led_progress", {F(fraction), F(seconds)});
    }
    void led_point(double position, double spread, double seconds) override {
        call("led_point", {F(position), F(spread), F(seconds)});
    }
    // Not in the trace: C++ only (the Python originals have no bar), and
    // every mode change calls it.
    void led_progress_shown(int) override {}
    void shutdown() override { call("shutdown"); }
    int sc_open_sender() override { return call("sc_open_sender"); }
    void sc_close_sender() override { call("sc_close_sender"); }
    int sc_sender_open() override { return call("sc_sender_open"); }
    int sc_start_listener() override { return call("sc_start_listener"); }
    void sc_stop_listener() override { call("sc_stop_listener"); }
    int sc_listener_running() override { return call("sc_listener_running"); }
    void sc_send_path_int(const std::string &p, int v) override { call("sc_send_path_int", {S(p), I(v)}); }
    void sc_send_path_float(const std::string &p, double v) override { call("sc_send_path_float", {S(p), F(v)}); }
    void sc_load(const std::string &f, const std::string &r) override { call("sc_load", {S(f), S(r)}); }
    int sc_synth_is_up() override { return call("sc_synth_is_up"); }
    void sc_set_synth_down() override { call("sc_set_synth_down"); }
    int card_clip_count() override { return call("card_clip_count"); }
    int osc_open(int port) override { return call("osc_open", {I(port)}); }
    void osc_close() override { call("osc_close"); }
    void osc_send_float(const std::string &p, double v) override { call("osc_send_float", {S(p), F(v)}); }
    void scsynth_set(int bus, double v) override { call("scsynth_set", {I(bus), F(v)}); }
};

}  // namespace neb::fakes

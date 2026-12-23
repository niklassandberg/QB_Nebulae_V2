// nebio for the desktop: the panel's knobs, encoders, buttons and gates are
// nebio's inputs, OSC to the engines goes through JUCE instead of liblo.
// The panel writes from the message thread, Nebulae reads from its own.
#pragma once

#include <juce_osc/juce_osc.h>

#include <array>
#include <atomic>
#include <mutex>
#include <string>

#include "nebio_api.h"

namespace sim {

// Pot channels of the MCP3208 (nebio ADC device 1), as controlhandler wires them.
enum Pot { kStart = 0, kBlend = 1, kDensity = 2, kWindow = 5, kSize = 6, kOverlap = 7 };
// Shift register bits (inputs.h PIN_*): 1 while the button is down.
enum Button { kReset = 0, kRecord = 3, kFreeze = 4, kSource = 5, kFile = 7 };
// Encoder ids as nebio_encoder_id: 0 = pitch, 1 = speed.
enum Encoder { kPitch = 0, kSpeed = 1 };

class SimNebio : public neb::NebioC,
                 private juce::OSCReceiver,
                 private juce::OSCReceiver::Listener<juce::OSCReceiver::RealtimeCallback> {
public:
    SimNebio();
    ~SimNebio() override;

    // ---- the panel ------------------------------------------------------
    void setPot(int channel, double value);  // 0..1
    void setButton(int bit, bool down);
    void setGate(int pin, bool high);
    void turnEncoder(int id, int steps);
    void setEncoderPressed(int id, bool down);
    // What the LEDs show, 0..1: RGB by NEBIO_RGB_* id (a raw encoder.s from
    // the engine), buttons by NEBIO_LED_* id; animation and dim applied.
    std::array<float, 3> rgbLed(int id) const;
    float buttonLed(int id);
    bool encoderRaw(int id) const { return raw_[id]; }
    bool synthUp() const { return synthIsUp_; }

    // ---- neb::NebioC ----------------------------------------------------
    int inputs_init() override { return 0; }
    std::string last_error() override { return lastError_; }
    long long snapshot() override { return ++snapshots_; }
    int sr_bits() override { return srBits_; }
    int adc_codes(int *out, int n) override;
    int gpio_levels(int *out, int n) override;
    int encoder_id(int pin_a, int pin_b) override;
    int encoder_steps(int id) override;
    void encoder_set_raw(int id, int on) override;
    int encoder_raw(int id) override { return id >= 0 && id < 2 && raw_[id] ? 1 : 0; }
    void encoder_set_click(int id, int on) override;
    void engine_set(int target, const std::string &prefix) override;
    void set_eol(int) override {}
    int set_input_rates(int, int, int) override { return 0; }
    int input_scan_hz() override { return 1000; }
    int input_digital_hz() override { return 1000; }
    int input_adc_hz() override { return 1000; }
    void set_scan_jitter(double) override {}
    void set_scan_trigger(int) override {}
    void scan_trigger() override {}
    int set_fast_gpio(int) override { return -1; }
    int fast_gpio() override { return 0; }
    int set_gate_interrupts(int) override { return -1; }
    int gate_interrupts() override { return 0; }
    void set_gate_holdoff_us(int) override {}
    std::string stats() override { return "simulator"; }
    void led_clear_sc() override;
    int leds_init() override { return 0; }
    void led_animation_stop() override;
    void led_set_button(int id, double brightness) override;
    void led_set_rgb(int id, double r, double g, double b, double brightness) override;
    void led_commit() override;
    void led_animation(const std::string &color, const std::string &behavior) override;
    void led_set_dim(double dim) override;
    void led_set_no_pwm(int) override {}
    void led_set_stagger(int) override {}
    void led_progress(double fraction, double seconds) override;
    void led_point(double position, double spread, double seconds) override;
    void led_progress_shown(int on) override {
        std::lock_guard<std::mutex> lock(ledMutex_);
        progressShown_ = on != 0;
    }
    void shutdown() override {}
    int sc_open_sender() override;
    void sc_close_sender() override;
    int sc_sender_open() override { return sclangOpen_ ? 1 : 0; }
    int sc_start_listener() override;
    void sc_stop_listener() override;
    int sc_listener_running() override { return listening_ ? 1 : 0; }
    void sc_send_path_int(const std::string &path, int value) override;
    void sc_send_path_float(const std::string &path, double value) override;
    void sc_load(const std::string &file, const std::string &routes) override;
    int sc_synth_is_up() override { return synthIsUp_ ? 1 : 0; }
    void sc_set_synth_down() override { synthIsUp_ = false; }
    int card_clip_count() override { return -1; }
    int osc_open(int port) override;
    void osc_close() override;
    void osc_send_float(const std::string &path, double value) override;
    void scsynth_set(int bus, double value) override;

private:
    void oscMessageReceived(const juce::OSCMessage &message) override;
    void sendToEngine(const std::string &path, int value);

    std::array<std::atomic<int>, 16> adc_;
    std::atomic<int> srBits_{0};
    std::array<std::atomic<int>, 64> gpio_;
    std::array<std::atomic<int>, 2> steps_{};
    std::array<std::atomic<bool>, 2> raw_{};
    std::array<std::atomic<bool>, 2> click_{};
    std::atomic<long long> snapshots_{0};
    std::atomic<bool> synthIsUp_{false};
    std::string lastError_;

    std::mutex oscMutex_;
    juce::OSCSender sclang_, engine_, scsynth_;
    bool sclangOpen_ = false, engineOpen_ = false, scsynthOpen_ = false, listening_ = false;
    int engineTarget_ = 1;  // NEBIO_ENGINE_*
    std::string prefix_ = "/sclang";

    mutable std::mutex ledMutex_;
    std::array<std::array<float, 3>, 4> engineRgb_{}, stagedRgb_{}, rgb_{};
    std::array<float, 5> stagedButton_{}, button_{}, buttonPeak_{};
    float dim_ = 1.0f;
    void setBar(double fraction, double spread, double seconds);

    float progress_ = -1.0f;
    double pointSpread_ = -1.0;  // < 0: a bar, else a point
    bool progressShown_ = true;
    double progressUntil_ = 0;  // ms counter; 0: no time limit
    bool animating_ = false;
    std::array<float, 3> animColor_{};
    std::string animBehavior_;
};

}  // namespace sim

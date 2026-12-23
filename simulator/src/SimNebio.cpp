#include "SimNebio.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "nebconfig.h"
#include "../../Code/nebio/include/nebio_bar.h"

namespace sim {

namespace {
constexpr int kClickPin[2] = {22, 26};  // ui.py: pitch, speed
constexpr int kScsynthPort = 57110;
constexpr int kEngineSclang = 1;          // NEBIO_ENGINE_SCLANG
const char *const kLedPath[4] = {"/neb/led/pitch_pos", "/neb/led/pitch_neg", "/neb/led/speed_pos",
                                 "/neb/led/speed_neg"};
}  // namespace

SimNebio::SimNebio() {
    // Knobs at noon; CV jacks unplugged (0 V reads 2048).
    for (auto &a : adc_) a = 2048;
    // Pull-ups: an idle gate or encoder click reads 1.
    for (auto &g : gpio_) g = 1;
    addListener(this);
}

SimNebio::~SimNebio() {
    disconnect();
    sclang_.disconnect();
    engine_.disconnect();
    scsynth_.disconnect();
}

void SimNebio::setPot(int channel, double value) {
    adc_[8 + channel] = juce::jlimit(0, 4095, juce::roundToInt(value * 4095.0));
}

void SimNebio::setButton(int bit, bool down) {
    if (down)
        srBits_ |= 1 << bit;
    else
        srBits_ &= ~(1 << bit);
}

void SimNebio::setGate(int pin, bool high) { gpio_[pin] = high ? 0 : 1; }

void SimNebio::turnEncoder(int id, int steps) {
    if (raw_[id])
        sendToEngine(prefix_ + "/enc/" + (id == kPitch ? "pitch" : "speed"), steps);
    else
        steps_[id] += steps;
}

void SimNebio::setEncoderPressed(int id, bool down) {
    gpio_[kClickPin[id]] = down ? 0 : 1;
    if (raw_[id] || click_[id])
        sendToEngine(prefix_ + "/enc/" + (id == kPitch ? "pitch" : "speed") + "/click", down ? 1 : 0);
}

std::array<float, 3> SimNebio::rgbLed(int id) const {
    std::lock_guard<std::mutex> lock(ledMutex_);
    std::array<float, 3> out = raw_[id / 2] ? engineRgb_[id] : rgb_[id];
    if (animating_) {
        double t = juce::Time::getMillisecondCounterHiRes() / 1000.0;
        float level = 1.0f;
        if (animBehavior_ == "pulse") level = (float) (0.5 + 0.5 * std::sin(t * 4.0));
        // One LED after the other.
        if (animBehavior_ == "cycle") level = (int) (t * 6.0) % 4 == id ? 1.0f : 0.0f;
        out = {animColor_[0] * level, animColor_[1] * level, animColor_[2] * level};
        if (animBehavior_ == "rainbow") {
            double hue = std::fmod(t * 0.3 + id * 0.25, 1.0);
            for (int k = 0; k < 3; ++k)
                out[k] = (float) juce::jlimit(0.0, 1.0, std::abs(std::fmod(hue * 6.0 + 4 - 2 * k, 6.0) - 3.0) - 1.0);
        }
    }
    for (auto &c : out) c *= dim_;
    return out;
}

// The brightest since the last call: a flash between two panel frames shows.
float SimNebio::buttonLed(int id) {
    std::lock_guard<std::mutex> lock(ledMutex_);
    float b = std::max(button_[id], buttonPeak_[id]);
    buttonPeak_[id] = button_[id];
    if (progressUntil_ > 0 && juce::Time::getMillisecondCounterHiRes() >= progressUntil_) {
        progress_ = -1.0f;
        progressUntil_ = 0;
    }
    if (progress_ >= 0 && progressShown_) {
        // NEBIO_LED_* id -> panel position (record, file, source, reset, freeze).
        const int kPos[5] = {0, 1, 2, 4, 3};
        b = (float) nebioBarBrightness(progress_, pointSpread_, kPos[id]);
    }
    return b * dim_;
}

void SimNebio::led_progress(double fraction, double seconds) { setBar(fraction, -1, seconds); }

void SimNebio::led_point(double position, double spread, double seconds) {
    setBar(position, spread >= 0 ? std::min(spread, 1.0) : 0.0, seconds);
}

void SimNebio::setBar(double fraction, double spread, double seconds) {
    std::lock_guard<std::mutex> lock(ledMutex_);
    progress_ = fraction >= 0 ? (float) std::min(fraction, 1.0) : -1.0f;
    pointSpread_ = spread;
    progressUntil_ = 0;
    // Tenths of a second, as nebio.
    seconds = std::floor(seconds * 10.0) / 10.0;
    if (progress_ >= 0 && seconds > 0)
        progressUntil_ = juce::Time::getMillisecondCounterHiRes() + seconds * 1000.0;
}

void SimNebio::led_set_button(int id, double brightness) {
    if (id < 0 || id > 4) return;
    std::lock_guard<std::mutex> lock(ledMutex_);
    float b = juce::jlimit(0.0f, 1.0f, (float) brightness);
    stagedButton_[id] = b;
    // The reset LED is immediate.
    if (id == 4) {
        button_[id] = b;
        buttonPeak_[id] = std::max(buttonPeak_[id], b);
    }
}

void SimNebio::led_set_rgb(int id, double r, double g, double b, double brightness) {
    if (id < 0 || id > 3) return;
    std::lock_guard<std::mutex> lock(ledMutex_);
    double rgb[3] = {r, g, b};
    for (int k = 0; k < 3; ++k)
        stagedRgb_[id][k] = juce::jlimit(0.0f, 1.0f, (float) (rgb[k] / 4095.0 * brightness));
}

void SimNebio::led_commit() {
    std::lock_guard<std::mutex> lock(ledMutex_);
    rgb_ = stagedRgb_;
    for (int id = 0; id < 4; ++id) {
        button_[id] = stagedButton_[id];
        buttonPeak_[id] = std::max(buttonPeak_[id], button_[id]);
    }
}

// The colours of nebio's leds.cpp (bootleds.py).
void SimNebio::led_animation(const std::string &color, const std::string &behavior) {
    static const std::map<std::string, std::array<float, 3>> kColors = {
        {"booting", {1, 1, 1}},   {"loading", {0, 0, 1}},          {"loadingusb", {0, 0.5f, 0.5f}},
        {"updating", {0, 1, 0}},  {"error", {1, 0, 0}},            {"calibration", {1, 0.83f, 0}},
        {"compiling", {1, 0, 0.63f}},
        {"wifi", {0.125f, 0, 1}}};
    std::lock_guard<std::mutex> lock(ledMutex_);
    auto it = kColors.find(color);
    animColor_ = it != kColors.end() ? it->second : std::array<float, 3>{1, 0, 0.25f};
    animBehavior_ = behavior;
    animating_ = true;
}

void SimNebio::led_animation_stop() {
    std::lock_guard<std::mutex> lock(ledMutex_);
    animating_ = false;
}

void SimNebio::led_set_dim(double dim) {
    std::lock_guard<std::mutex> lock(ledMutex_);
    dim_ = juce::jlimit(0.0f, 1.0f, (float) dim);
}

int SimNebio::adc_codes(int *out, int n) {
    int count = std::min(n, 16);
    for (int k = 0; k < count; ++k) out[k] = adc_[k];
    return count;
}

int SimNebio::gpio_levels(int *out, int n) {
    int count = std::min(n, 64);
    for (int k = 0; k < count; ++k) out[k] = gpio_[k];
    return count;
}

int SimNebio::encoder_id(int pin_a, int pin_b) {
    if (pin_a == 17 && pin_b == 27) return kPitch;
    if (pin_a == 6 && pin_b == 13) return kSpeed;
    return -1;
}

int SimNebio::encoder_steps(int id) {
    if (id < 0 || id > 1 || raw_[id]) return 0;
    return steps_[id].exchange(0);
}

void SimNebio::encoder_set_raw(int id, int on) {
    if (id < 0 || id > 1) return;
    raw_[id] = on != 0;
    steps_[id] = 0;
}

void SimNebio::encoder_set_click(int id, int on) {
    if (id >= 0 && id < 2) click_[id] = on != 0;
}

void SimNebio::engine_set(int target, const std::string &prefix) {
    std::lock_guard<std::mutex> lock(oscMutex_);
    engineTarget_ = target;
    prefix_ = prefix;
}

void SimNebio::led_clear_sc() {
    std::lock_guard<std::mutex> lock(ledMutex_);
    engineRgb_ = {};
}

int SimNebio::sc_open_sender() {
    std::lock_guard<std::mutex> lock(oscMutex_);
    if (!sclangOpen_) sclangOpen_ = sclang_.connect("127.0.0.1", neb::SCLANG_PORT);
    if (!sclangOpen_) lastError_ = "could not open the sclang sender";
    return sclangOpen_ ? 0 : -1;
}

void SimNebio::sc_close_sender() {
    std::lock_guard<std::mutex> lock(oscMutex_);
    sclang_.disconnect();
    sclangOpen_ = false;
}

int SimNebio::sc_start_listener() {
    if (!listening_) listening_ = connect(neb::LISTEN_PORT);
    if (!listening_) lastError_ = "could not listen on the engine port";
    return listening_ ? 0 : -1;
}

void SimNebio::sc_stop_listener() {
    disconnect();
    listening_ = false;
}

void SimNebio::sc_send_path_int(const std::string &path, int value) {
    std::lock_guard<std::mutex> lock(oscMutex_);
    if (sclangOpen_) sclang_.send(juce::OSCAddressPattern(path), (juce::int32) value);
}

void SimNebio::sc_send_path_float(const std::string &path, double value) {
    std::lock_guard<std::mutex> lock(oscMutex_);
    if (sclangOpen_) sclang_.send(juce::OSCAddressPattern(path), (float) value);
}

void SimNebio::sc_load(const std::string &file, const std::string &routes) {
    std::lock_guard<std::mutex> lock(oscMutex_);
    if (sclangOpen_)
        sclang_.send(juce::OSCAddressPattern("/sclang/loadScFile"), juce::String(file), juce::String(routes));
}

int SimNebio::osc_open(int port) {
    std::lock_guard<std::mutex> lock(oscMutex_);
    engine_.disconnect();
    engineOpen_ = engine_.connect("127.0.0.1", port);
    if (!engineOpen_) lastError_ = "could not open the engine's OSC port";
    return engineOpen_ ? 0 : -1;
}

void SimNebio::osc_close() {
    std::lock_guard<std::mutex> lock(oscMutex_);
    engine_.disconnect();
    engineOpen_ = false;
}

void SimNebio::osc_send_float(const std::string &path, double value) {
    std::lock_guard<std::mutex> lock(oscMutex_);
    if (engineOpen_) engine_.send(juce::OSCAddressPattern(path), (float) value);
}

void SimNebio::scsynth_set(int bus, double value) {
    std::lock_guard<std::mutex> lock(oscMutex_);
    if (!scsynthOpen_) scsynthOpen_ = scsynth_.connect("127.0.0.1", kScsynthPort);
    if (scsynthOpen_) scsynth_.send(juce::OSCAddressPattern("/c_set"), (juce::int32) bus, (float) value);
}

void SimNebio::sendToEngine(const std::string &path, int value) {
    std::lock_guard<std::mutex> lock(oscMutex_);
    if (engineTarget_ == kEngineSclang) {
        if (sclangOpen_) sclang_.send(juce::OSCAddressPattern(path), (juce::int32) value);
    } else if (engineOpen_) {
        engine_.send(juce::OSCAddressPattern(path), (juce::int32) value);
    }
}

void SimNebio::oscMessageReceived(const juce::OSCMessage &message) {
    auto path = message.getAddressPattern().toString();
    if (path == "/neb/sc/up") {
        synthIsUp_ = true;
        return;
    }
    if (path == "/neb/led/point" && message.size() >= 1) {
        auto number = [&](int i) {
            auto &arg = message[i];
            if (arg.isFloat32()) return (double) arg.getFloat32();
            return arg.isInt32() ? (double) arg.getInt32() : -1.0;
        };
        // nebio's links.cpp: optional spread, optional seconds 1..10.
        double spread = message.size() > 1 ? number(1) : 0.0;
        double seconds = message.size() > 2 ? juce::jlimit(1.0, 10.0, number(2)) : 0.0;
        led_point(number(0), spread, seconds);
        return;
    }
    if (path == "/neb/led/progress" && message.size() >= 1) {
        auto number = [&](int i) {
            auto &arg = message[i];
            if (arg.isFloat32()) return (double) arg.getFloat32();
            return arg.isInt32() ? (double) arg.getInt32() : -1.0;
        };
        // nebio's links.cpp: optional seconds 1..10.
        double seconds = message.size() > 1 ? juce::jlimit(1.0, 10.0, number(1)) : 0.0;
        led_progress(number(0), seconds);
        return;
    }
    for (int id = 0; id < 4; ++id) {
        if (path != kLedPath[id] || message.size() < 3) continue;
        std::lock_guard<std::mutex> lock(ledMutex_);
        for (int k = 0; k < 3; ++k) {
            auto &arg = message[k];
            float v = arg.isFloat32() ? arg.getFloat32() : arg.isInt32() ? (float) arg.getInt32() : 0.0f;
            engineRgb_[id][k] = juce::jlimit(0.0f, 1.0f, v / 4095.0f);
        }
    }
}

}  // namespace sim

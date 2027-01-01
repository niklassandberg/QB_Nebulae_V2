#include "SimNebio.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "config/nebconfig.h"
#include "../../Code/nebio/include/nebio_bar.h"

namespace sim {

namespace {
constexpr int kClickPin[2] = {22, 26};  // ui.py: pitch, speed
const char *const kLedPath[4] = {"/neb/led/pitch_pos", "/neb/led/pitch_neg", "/neb/led/speed_pos",
                                 "/neb/led/speed_neg"};
}  // namespace

SimNebio::SimNebio() {
    // Knobs at noon; CV jacks unplugged (0 V reads 2048).
    for (auto &a : mAdc) a = 2048;
    // Pull-ups: an idle gate or encoder click reads 1.
    for (auto &g : mGpio) g = 1;
    addListener(this);
}

SimNebio::~SimNebio() {
    disconnect();
    mEngine.disconnect();
    for (auto &[port, sender] : mPortSenders) sender->disconnect();
}

void SimNebio::setPot(int channel, double value) {
    mAdc[8 + channel] = juce::jlimit(0, 4095, juce::roundToInt(value * 4095.0));
}

void SimNebio::setButton(int bit, bool down) {
    if (down)
        mSrBits |= 1 << bit;
    else
        mSrBits &= ~(1 << bit);
}

void SimNebio::setGate(int pin, bool high) { mGpio[pin] = high ? 0 : 1; }

void SimNebio::turnEncoder(int id, int steps) {
    if (mRaw[id])
        sendToEngine(mPrefix + "/enc/" + (id == kPitch ? "pitch" : "speed"), steps);
    else
        mSteps[id] += steps;
}

void SimNebio::setEncoderPressed(int id, bool down) {
    mGpio[kClickPin[id]] = down ? 0 : 1;
    if (mRaw[id] || mClick[id])
        sendToEngine(mPrefix + "/enc/" + (id == kPitch ? "pitch" : "speed") + "/click", down ? 1 : 0);
}

std::array<float, 3> SimNebio::rgbLed(int id) const {
    std::lock_guard<std::mutex> lock(mLedMutex);
    std::array<float, 3> out = mRaw[id / 2] ? mEngineRgb[id] : mRgb[id];
    if (mAnimating) {
        double t = juce::Time::getMillisecondCounterHiRes() / 1000.0;
        float level = 1.0f;
        if (mAnimBehavior == "pulse") level = (float) (0.5 + 0.5 * std::sin(t * 4.0));
        // One LED after the other.
        if (mAnimBehavior == "cycle") level = (int) (t * 6.0) % 4 == id ? 1.0f : 0.0f;
        out = {mAnimColor[0] * level, mAnimColor[1] * level, mAnimColor[2] * level};
        if (mAnimBehavior == "rainbow") {
            double hue = std::fmod(t * 0.3 + id * 0.25, 1.0);
            for (int k = 0; k < 3; ++k)
                out[k] = (float) juce::jlimit(0.0, 1.0, std::abs(std::fmod(hue * 6.0 + 4 - 2 * k, 6.0) - 3.0) - 1.0);
        }
    }
    for (auto &c : out) c *= mDim;
    return out;
}

// The brightest since the last call: a flash between two panel frames shows.
float SimNebio::buttonLed(int id) {
    std::lock_guard<std::mutex> lock(mLedMutex);
    float b = std::max(mButton[id], mButtonPeak[id]);
    mButtonPeak[id] = mButton[id];
    if (mProgressUntil > 0 && juce::Time::getMillisecondCounterHiRes() >= mProgressUntil) {
        mProgress = -1.0f;
        mProgressUntil = 0;
    }
    if (mProgress >= 0 && mProgressShown) {
        // NEBIO_LED_* id -> panel position (record, file, source, reset, freeze).
        const int kPos[5] = {0, 1, 2, 4, 3};
        b = (float) NebioBarBrightness(mProgress, mPointSpread, kPos[id]);
    }
    return b * mDim;
}

void SimNebio::LedProgress(double fraction, double seconds) { setBar(fraction, -1, seconds); }

void SimNebio::LedPoint(double position, double spread, double seconds) {
    setBar(position, spread >= 0 ? std::min(spread, 1.0) : 0.0, seconds);
}

void SimNebio::setBar(double fraction, double spread, double seconds) {
    std::lock_guard<std::mutex> lock(mLedMutex);
    mProgress = fraction >= 0 ? (float) std::min(fraction, 1.0) : -1.0f;
    mPointSpread = spread;
    mProgressUntil = 0;
    // Tenths of a second, as nebio.
    seconds = std::floor(seconds * 10.0) / 10.0;
    if (mProgress >= 0 && seconds > 0)
        mProgressUntil = juce::Time::getMillisecondCounterHiRes() + seconds * 1000.0;
}

void SimNebio::LedSetButton(int id, double brightness) {
    if (id < 0 || id > 4) return;
    std::lock_guard<std::mutex> lock(mLedMutex);
    float b = juce::jlimit(0.0f, 1.0f, (float) brightness);
    mStagedButton[id] = b;
    // The reset LED is immediate.
    if (id == 4) {
        mButton[id] = b;
        mButtonPeak[id] = std::max(mButtonPeak[id], b);
    }
}

void SimNebio::LedSetRgb(int id, double r, double g, double b, double brightness) {
    if (id < 0 || id > 3) return;
    std::lock_guard<std::mutex> lock(mLedMutex);
    double rgb[3] = {r, g, b};
    for (int k = 0; k < 3; ++k)
        mStagedRgb[id][k] = juce::jlimit(0.0f, 1.0f, (float) (rgb[k] / 4095.0 * brightness));
}

void SimNebio::LedCommit() {
    std::lock_guard<std::mutex> lock(mLedMutex);
    mRgb = mStagedRgb;
    for (int id = 0; id < 4; ++id) {
        mButton[id] = mStagedButton[id];
        mButtonPeak[id] = std::max(mButtonPeak[id], mButton[id]);
    }
}

// The colours of nebio's leds.cpp.
void SimNebio::LedAnimation(const std::string &color, const std::string &behavior) {
    static const std::map<std::string, std::array<float, 3>> kColors = {
        {"booting", {1, 1, 1}},   {"loading", {0, 0, 1}},          {"loadingusb", {0, 0.5f, 0.5f}},
        {"updating", {0, 1, 0}},  {"error", {1, 0, 0}},            {"calibration", {1, 0.83f, 0}},
        {"compiling", {1, 0, 0.63f}},
        {"wifi", {0.125f, 0, 1}}};
    std::lock_guard<std::mutex> lock(mLedMutex);
    auto it = kColors.find(color);
    mAnimColor = it != kColors.end() ? it->second : std::array<float, 3>{1, 0, 0.25f};
    mAnimBehavior = behavior;
    mAnimating = true;
}

void SimNebio::LedAnimationStop() {
    std::lock_guard<std::mutex> lock(mLedMutex);
    mAnimating = false;
}

void SimNebio::LedSetDim(double dim) {
    std::lock_guard<std::mutex> lock(mLedMutex);
    mDim = juce::jlimit(0.0f, 1.0f, (float) dim);
}

int SimNebio::AdcCodes(int *out, int n) {
    int count = std::min(n, 16);
    for (int k = 0; k < count; ++k) out[k] = mAdc[k];
    return count;
}

int SimNebio::GpioLevels(int *out, int n) {
    int count = std::min(n, 64);
    for (int k = 0; k < count; ++k) out[k] = mGpio[k];
    return count;
}

int SimNebio::EncoderId(int aPinA, int aPinB) {
    if (aPinA == 17 && aPinB == 27) return kPitch;
    if (aPinA == 6 && aPinB == 13) return kSpeed;
    return -1;
}

int SimNebio::EncoderSteps(int id) {
    if (id < 0 || id > 1 || mRaw[id]) return 0;
    return mSteps[id].exchange(0);
}

void SimNebio::EncoderSetRaw(int id, int on) {
    if (id < 0 || id > 1) return;
    mRaw[id] = on != 0;
    mSteps[id] = 0;
}

void SimNebio::EncoderSetClick(int id, int on) {
    if (id >= 0 && id < 2) mClick[id] = on != 0;
}

void SimNebio::EngineSet(const std::string &prefix) {
    std::lock_guard<std::mutex> lock(mOscMutex);
    mPrefix = prefix;
}

void SimNebio::LedClearEngine() {
    std::lock_guard<std::mutex> lock(mLedMutex);
    mEngineRgb = {};
}

int SimNebio::ListenerStart() {
    if (!mListening) mListening = connect(neb::kListenPort);
    if (!mListening) mLastError = "could not listen on the engine port";
    return mListening ? 0 : -1;
}

void SimNebio::ListenerStop() {
    disconnect();
    mListening = false;
}

int SimNebio::OscOpen(int port) {
    std::lock_guard<std::mutex> lock(mOscMutex);
    mEngine.disconnect();
    mEngineOpen = mEngine.connect("127.0.0.1", port);
    if (!mEngineOpen) mLastError = "could not open the engine's OSC port";
    return mEngineOpen ? 0 : -1;
}

void SimNebio::OscClose() {
    std::lock_guard<std::mutex> lock(mOscMutex);
    mEngine.disconnect();
    mEngineOpen = false;
}

void SimNebio::OscSendInt(const std::string &path, int value) {
    std::lock_guard<std::mutex> lock(mOscMutex);
    if (mEngineOpen) mEngine.send(juce::OSCAddressPattern(path), (juce::int32) value);
}

void SimNebio::OscSendFloat(const std::string &path, double value) {
    std::lock_guard<std::mutex> lock(mOscMutex);
    if (mEngineOpen) mEngine.send(juce::OSCAddressPattern(path), (float) value);
}

void SimNebio::OscSendStrings(int port, const std::string &path, const std::vector<std::string> &args) {
    juce::OSCMessage message{juce::OSCAddressPattern(path)};
    for (auto &a : args) message.addString(juce::String(a));
    juce::OSCSender sender;
    if (sender.connect("127.0.0.1", port)) sender.send(message);
}

void SimNebio::OscSendIntFloat(int port, const std::string &path, int i, double f) {
    std::lock_guard<std::mutex> lock(mOscMutex);
    auto &sender = mPortSenders[port];
    if (!sender) {
        sender = std::make_unique<juce::OSCSender>();
        sender->connect("127.0.0.1", port);
    }
    sender->send(juce::OSCAddressPattern(path), (juce::int32) i, (float) f);
}

void SimNebio::sendToEngine(const std::string &path, int value) {
    std::lock_guard<std::mutex> lock(mOscMutex);
    if (mEngineOpen) mEngine.send(juce::OSCAddressPattern(path), (juce::int32) value);
}

void SimNebio::ReadyWatch(const std::string &engine) {
    std::lock_guard<std::mutex> lock(mStateMutex);
    mReady[engine] = false;
    mIdle[engine] = false;
}

int SimNebio::Ready(const std::string &engine) {
    std::lock_guard<std::mutex> lock(mStateMutex);
    auto it = mReady.find(engine);
    return it != mReady.end() && it->second ? 1 : 0;
}

int SimNebio::Idle(const std::string &engine) {
    std::lock_guard<std::mutex> lock(mStateMutex);
    auto it = mIdle.find(engine);
    return it != mIdle.end() && it->second ? 1 : 0;
}

void SimNebio::oscMessageReceived(const juce::OSCMessage &message) {
    auto path = message.getAddressPattern().toString();
    // nebio's links.cpp: "/neb/<engine>/ready" and "/neb/<engine>/idle" from any engine.
    if (path.startsWith("/neb/") && (path.endsWith("/ready") || path.endsWith("/idle"))) {
        auto name = path.fromFirstOccurrenceOf("/neb/", false, false).upToLastOccurrenceOf("/", false, false);
        if (!name.containsChar('/')) {
            std::lock_guard<std::mutex> lock(mStateMutex);
            (path.endsWith("/ready") ? mReady : mIdle)[name.toStdString()] = true;
            return;
        }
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
        LedPoint(number(0), spread, seconds);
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
        LedProgress(number(0), seconds);
        return;
    }
    for (int id = 0; id < 4; ++id) {
        if (path != kLedPath[id] || message.size() < 3) continue;
        std::lock_guard<std::mutex> lock(mLedMutex);
        for (int k = 0; k < 3; ++k) {
            auto &arg = message[k];
            float v = arg.isFloat32() ? arg.getFloat32() : arg.isInt32() ? (float) arg.getInt32() : 0.0f;
            mEngineRgb[id][k] = juce::jlimit(0.0f, 1.0f, v / 4095.0f);
        }
    }
}

}  // namespace sim

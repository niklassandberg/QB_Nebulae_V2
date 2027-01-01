// nebio for the desktop: the panel's knobs, encoders, buttons and gates are
// nebio's inputs, OSC to the engines goes through JUCE instead of liblo.
// The panel writes from the message thread, Nebulae reads from its own.
#pragma once

#include <juce_osc/juce_osc.h>

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "host/nebio_api.h"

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
    bool encoderRaw(int id) const { return mRaw[id]; }
    bool synthUp() { return Ready("sc") != 0; }

    // ---- neb::NebioC ----------------------------------------------------
    int InputsInit() override { return 0; }
    std::string LastError() override { return mLastError; }
    long long Snapshot() override { return ++mSnapshots; }
    int SrBits() override { return mSrBits; }
    int AdcCodes(int *out, int n) override;
    int GpioLevels(int *out, int n) override;
    int EncoderId(int aPinA, int aPinB) override;
    int EncoderSteps(int id) override;
    void EncoderSetRaw(int id, int on) override;
    int EncoderRaw(int id) override { return id >= 0 && id < 2 && mRaw[id] ? 1 : 0; }
    void EncoderSetClick(int id, int on) override;
    void EngineSet(const std::string &prefix) override;
    void SetEol(int) override {}
    int SetInputRates(int, int, int) override { return 0; }
    int InputScanHz() override { return 1000; }
    int InputDigitalHz() override { return 1000; }
    int InputAdcHz() override { return 1000; }
    void SetScanJitter(double) override {}
    void SetScanTrigger(int) override {}
    void ScanTrigger() override {}
    int SetFastGpio(int) override { return -1; }
    int FastGpio() override { return 0; }
    int SetGateInterrupts(int) override { return -1; }
    int GateInterrupts() override { return 0; }
    void SetGateHoldoffUs(int) override {}
    std::string Stats() override { return "simulator"; }
    void LedClearEngine() override;
    int LedsInit() override { return 0; }
    void LedAnimationStop() override;
    void LedSetButton(int id, double brightness) override;
    void LedSetRgb(int id, double r, double g, double b, double brightness) override;
    void LedCommit() override;
    void LedAnimation(const std::string &color, const std::string &behavior) override;
    void LedSetDim(double dim) override;
    void LedSetNoPwm(int) override {}
    void LedSetStagger(int) override {}
    void LedProgress(double fraction, double seconds) override;
    void LedPoint(double position, double spread, double seconds) override;
    void LedProgressShown(int on) override {
        std::lock_guard<std::mutex> lock(mLedMutex);
        mProgressShown = on != 0;
    }
    void Shutdown() override {}
    int ListenerStart() override;
    void ListenerStop() override;
    int ListenerRunning() override { return mListening ? 1 : 0; }
    void ReadyWatch(const std::string &engine) override;
    int Ready(const std::string &engine) override;
    int Idle(const std::string &engine) override;
    int CardClipCount() override { return -1; }
    int OscOpen(int port) override;
    void OscClose() override;
    int OscIsOpen() override { return mEngineOpen ? 1 : 0; }
    void OscSendInt(const std::string &path, int value) override;
    void OscSendFloat(const std::string &path, double value) override;
    void OscSendStrings(int port, const std::string &path, const std::vector<std::string> &args) override;
    void OscSendIntFloat(int port, const std::string &path, int i, double f) override;

private:
    void oscMessageReceived(const juce::OSCMessage &message) override;
    void sendToEngine(const std::string &path, int value);

    std::array<std::atomic<int>, 16> mAdc;
    std::atomic<int> mSrBits{0};
    std::array<std::atomic<int>, 64> mGpio;
    std::array<std::atomic<int>, 2> mSteps{};
    std::array<std::atomic<bool>, 2> mRaw{};
    std::array<std::atomic<bool>, 2> mClick{};
    std::atomic<long long> mSnapshots{0};
    // Engine name -> "/neb/<name>/ready" and ".../idle" came since its ReadyWatch.
    std::mutex mStateMutex;
    std::map<std::string, bool> mReady, mIdle;
    std::string mLastError;

    std::mutex mOscMutex;
    juce::OSCSender mEngine;
    bool mEngineOpen = false, mListening = false;
    std::string mPrefix;
    // OscSendIntFloat's targets by port, kept open.
    std::map<int, std::unique_ptr<juce::OSCSender>> mPortSenders;

    mutable std::mutex mLedMutex;
    std::array<std::array<float, 3>, 4> mEngineRgb{}, mStagedRgb{}, mRgb{};
    std::array<float, 5> mStagedButton{}, mButton{}, mButtonPeak{};
    float mDim = 1.0f;
    void setBar(double fraction, double spread, double seconds);

    float mProgress = -1.0f;
    double mPointSpread = -1.0;  // < 0: a bar, else a point
    bool mProgressShown = true;
    double mProgressUntil = 0;  // ms counter; 0: no time limit
    bool mAnimating = false;
    std::array<float, 3> mAnimColor{};
    std::string mAnimBehavior;
};

}  // namespace sim

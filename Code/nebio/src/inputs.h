// Input thread: shift register, gate/click GPIOs, encoders, ADCs. A change
// between two snapshots is stretched so Nebulae sees it at least once.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "adc.h"
#include "gpio.h"
#include "inputlogic.h"
#include "targets.h"

namespace nebio {

class Inputs {
public:
    static Inputs &Instance();

    int Init();
    void Shutdown();
    bool Running() const { return mRunning; }

    long long Snapshot();
    int SrBits() const;
    int GpioLevel(int aPin) const;
    int AdcCode(int aDevice, int aChannel) const;
    int AdcCodes(int *aOut, int aN) const;
    int GpioLevels(int *aOut, int aN) const;
    int EncoderId(int aPinA, int aPinB) const;
    int EncoderSteps(int aId);
    // A target takes its steps (nebio_target_encoder).
    bool EncoderRaw(int aId) const;
    // What aTarget takes of encoder aId (targets.h); a press it got keeps its
    // release. False: no such target or encoder.
    bool SetTargetEncoder(const std::string &aTarget, int aId, EncoderMode aMode);
    // A target was removed: its encoders no longer count.
    void TargetEncodersChanged();
    void SetEol(int aHigh);
    void Stats(char *aBuf, size_t aLen);

    // See nebio_set_input_rates.
    int SetRates(int aScanHz, int aDigitalHz, int aAdcHz);
    int ScanHz() const;
    int DigitalHz() const;
    int AdcHz() const;

    // See nebio_set_fast_gpio.
    int SetFastGpio(bool aOn);
    bool FastGpio() const { return mFastGpio.load(std::memory_order_relaxed); }

    // See nebio_set_gate_interrupts / nebio_set_gate_holdoff_us.
    int SetGateInterrupts(bool aOn);
    bool GateInterrupts() const { return !mGatesPolled && mGateIrq.load(std::memory_order_relaxed); }
    void SetGateHoldoffUs(int aUs);
    int GateHoldoffUs() const { return mGateHoldoffUs.load(std::memory_order_relaxed); }

    // See nebio_set_scan_jitter / nebio_set_scan_trigger.
    void SetScanJitter(double aFraction);
    void SetScanTrigger(bool aExternal);
    void ScanTrigger();

private:
    Inputs() = default;
    void Run();
    void RunEdges();
    bool ReadShiftRegister(uint8_t &aBits);
    bool ReadShiftRegisterFast(uint8_t &aBits);
    uint32_t ReadPolledFast(const std::vector<unsigned> &aPins, std::vector<int> &aLevels);
    bool FastSelfCheck();
    int PinSlot(int aPin) const;
    void ApplyDebounce(int aScanPeriodUs, int aDigitalNth);
    bool ClickPressed(int aId) const;
    void SendRawEncoders(const int aClickLevel[2]);
    void RouteChanged(int aId, bool aClickBefore);
    bool ReadGates(const uint32_t *aGpioWord, const std::vector<unsigned> &aPolledPins,
                   const std::vector<int> &aLevels, int aOut[]);

    // Hardware
    GpioLines mSrOut;    // clock, latch
    GpioLines mSrIn;     // data (no pull)
    GpioLines mPolled;   // clicks, encoders (+ gates if no edge events)
    GpioLines mEdges;    // gates with edge events
    GpioLines mEolOut;
    Mcp3208 mAdc[2];     // 0 = CV, 1 = POT

    std::thread mThread;
    std::thread mEdgeThread;
    std::atomic<bool> mRunning{false};
    std::atomic<bool> mStop{false};
    bool mGatesPolled = false;  // no edge events at all: gates always polled
    std::atomic<bool> mGateIrq{true};     // edge events, else polled with hold-off
    std::atomic<int> mGateHoldoffUs{5000};
    std::mutex mGateSwitchMutex;

    std::atomic<int> mScanPeriodUs{1000};
    std::atomic<int> mDigitalEveryNth{1};
    std::atomic<int> mAdcEveryNth{2};

    std::atomic<double> mScanJitter{0.0};
    std::atomic<bool> mExternalTrigger{false};
    std::mutex mTriggerMutex;
    std::condition_variable mTriggerCv;
    int mTriggers = 0;  // pending, guarded by mTriggerMutex
    uint64_t mRng = 88172645463325252ULL;  // input thread only (xorshift)

    std::atomic<bool> mFastGpio{false};
    std::atomic<bool> mFastRequest{false};  // Nebulae asks the input thread to self-check
    std::atomic<int> mFastResult{0};        // 1 ok, -1 failed

    // Live state, guarded by mMutex
    mutable std::mutex mMutex;
    std::condition_variable mAdcCv;
    Debounce mSrDebounce[8];
    StretchBit mSrBits[8];
    static constexpr int kMaxPins = 32;
    int mSlotOfPin[64];
    int mSlotPin[kMaxPins];
    int mSlotCount = 0;
    Debounce mPinDebounce[kMaxPins];
    StretchBit mPinBits[kMaxPins];
    GateHoldoff mGateHold[4];  // per kGates entry
    uint16_t mAdcLive[2][8] = {};
    uint64_t mAdcGen = 0;

    // Last snapshot, guarded by mMutex
    int mSnapSr = 0;
    int mSnapPin[kMaxPins] = {};
    uint16_t mSnapAdc[2][8] = {};
    uint64_t mSnapAdcGen = 0;
    long long mSnapCount = 0;

    Encoder mEnc[2];  // 0 = pitch, 1 = speed (EncoderId)

    // Raw encoders, guarded by mRawMutex (taken before mMutex, never after).
    struct RawState {
        // A target takes the steps and click, or only the click.
        std::atomic<bool> on{false};
        std::atomic<bool> click{false};
        bool pressed = false;      // press sent to the engine, release not yet
        bool waitRelease = false;  // held when the click was routed: skip until released
        int lastDir = 0;
        bool SendsClick() const { return on || click; }
    };
    std::mutex mRawMutex;
    RawState mRaw[2];
    // mRawMutex held: to every target that takes it.
    void SendRaw(int aId, bool aClick, int aValue);
    void ApplyRaw(int aId);
    std::atomic<bool> mAnyRaw{false};  // any steps or clicks routed to the engine

    // Stats
    std::atomic<uint64_t> mScans{0};
    std::atomic<uint64_t> mSnapshots{0};
    std::atomic<int64_t> mWorstScanUs{0};
    uint64_t mLastStatScans = 0;
    uint64_t mLastStatSnaps = 0;
    int64_t mLastStatNs = 0;
};

}  // namespace nebio

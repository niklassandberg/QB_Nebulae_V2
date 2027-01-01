// Test builds only (cmake -DNEB_INJECT=ON): the panel's inputs from a script.
// Lines written to the FIFO kInjectFifo hold inputs as if from the hardware,
// until released; Nebulae reads them at every inputs snapshot.
//   pot <start|size|blend|density|overlap|window> <0..1>
//   cv <speed|pitch|start|size|blend|density|overlap|window> <-1..1>
//   button <record|file|source|reset|freeze> <1 pressed|0 released>
//   gate <record|file|source|reset|freeze> <1 high|0 low>
//   enc <speed|pitch> <steps>     added once, as turns of the encoder
//   release [pot|cv|button|gate <name>]   back to the hardware; alone: all
//   load <bank> <instr>           as an instrument chosen in the selector
// Example: echo "pot density 0.8" > /tmp/neb_inject
#pragma once

#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "host/nebio_api.h"
#include "util/classlogger.h"

namespace neb {

constexpr const char *kInjectFifo = "/tmp/neb_inject";

class InjectNebioC : public NebioC {
public:
    explicit InjectNebioC(NebioC &aReal);
    ~InjectNebioC() override;

    // A "load" line, once.
    std::optional<std::pair<std::string, std::string>> TakeLoad();

    int InputsInit() override { return mReal.InputsInit(); }
    std::string LastError() override { return mReal.LastError(); }
    long long Snapshot() override;
    int SrBits() override;
    int AdcCodes(int *aOut, int aN) override;
    int GpioLevels(int *aOut, int aN) override;
    int EncoderId(int aPinA, int aPinB) override;
    int EncoderSteps(int aId) override;
    int EncoderRaw(int aId) override { return mReal.EncoderRaw(aId); }
    void SetEol(int aHigh) override { mReal.SetEol(aHigh); }
    int SetInputRates(int aScan, int aDigital, int aAdc) override {
        return mReal.SetInputRates(aScan, aDigital, aAdc);
    }
    int InputScanHz() override { return mReal.InputScanHz(); }
    int InputDigitalHz() override { return mReal.InputDigitalHz(); }
    int InputAdcHz() override { return mReal.InputAdcHz(); }
    void SetScanJitter(double aFraction) override { mReal.SetScanJitter(aFraction); }
    void SetScanTrigger(int aExternal) override { mReal.SetScanTrigger(aExternal); }
    void ScanTrigger() override { mReal.ScanTrigger(); }
    int SetFastGpio(int aOn) override { return mReal.SetFastGpio(aOn); }
    int FastGpio() override { return mReal.FastGpio(); }
    int SetGateInterrupts(int aOn) override { return mReal.SetGateInterrupts(aOn); }
    int GateInterrupts() override { return mReal.GateInterrupts(); }
    void SetGateHoldoffUs(int aUs) override { mReal.SetGateHoldoffUs(aUs); }
    std::string Stats() override { return mReal.Stats(); }
    void LedClearEngine() override { mReal.LedClearEngine(); }
    int LedsInit() override { return mReal.LedsInit(); }
    void LedAnimationStop() override { mReal.LedAnimationStop(); }
    void LedSetButton(int aId, double aBrightness) override { mReal.LedSetButton(aId, aBrightness); }
    void LedSetRgb(int aId, double aR, double aG, double aB, double aBrightness) override {
        mReal.LedSetRgb(aId, aR, aG, aB, aBrightness);
    }
    void LedCommit() override { mReal.LedCommit(); }
    void LedAnimation(const std::string &aColor, const std::string &aBehavior) override {
        mReal.LedAnimation(aColor, aBehavior);
    }
    void LedSetDim(double aDim) override { mReal.LedSetDim(aDim); }
    void LedSetNoPwm(int aOn) override { mReal.LedSetNoPwm(aOn); }
    void LedSetStagger(int aOn) override { mReal.LedSetStagger(aOn); }
    void LedProgress(double aFraction, double aSeconds) override { mReal.LedProgress(aFraction, aSeconds); }
    void LedPoint(double aPosition, double aSpread, double aSeconds) override {
        mReal.LedPoint(aPosition, aSpread, aSeconds);
    }
    void LedProgressShown(int aOn) override { mReal.LedProgressShown(aOn); }
    void Shutdown() override { mReal.Shutdown(); }
    int ListenerStart() override { return mReal.ListenerStart(); }
    void ListenerStop() override { mReal.ListenerStop(); }
    int ListenerRunning() override { return mReal.ListenerRunning(); }
    int Idle(const std::string &aEngine) override { return mReal.Idle(aEngine); }
    void ReadyWatch(const std::string &aEngine) override { mReal.ReadyWatch(aEngine); }
    int Ready(const std::string &aEngine) override { return mReal.Ready(aEngine); }
    int CardClipCount() override { return mReal.CardClipCount(); }
    int TargetAdd(const std::string &aT, int aPort, int aForm, const std::string &aPrefix,
                  const std::string &aOwnPrefix) override {
        return mReal.TargetAdd(aT, aPort, aForm, aPrefix, aOwnPrefix);
    }
    int TargetBus(const std::string &aT, const std::string &aName, int aBus) override {
        return mReal.TargetBus(aT, aName, aBus);
    }
    void TargetRemove(const std::string &aT) override { mReal.TargetRemove(aT); }
    void TargetClear() override { mReal.TargetClear(); }
    void TargetSendFloat(const std::string &aT, const std::string &aName, double aV) override {
        mReal.TargetSendFloat(aT, aName, aV);
    }
    void TargetSendInt(const std::string &aT, const std::string &aName, int aV) override {
        mReal.TargetSendInt(aT, aName, aV);
    }
    void TargetSendOwnInt(const std::string &aT, const std::string &aName, int aV) override {
        mReal.TargetSendOwnInt(aT, aName, aV);
    }
    void TargetSendOwnFloat(const std::string &aT, const std::string &aName, double aV) override {
        mReal.TargetSendOwnFloat(aT, aName, aV);
    }
    void TargetSendOwnStrings(const std::string &aT, const std::string &aName,
                              const std::vector<std::string> &aArgs) override {
        mReal.TargetSendOwnStrings(aT, aName, aArgs);
    }
    int TargetEncoder(const std::string &aT, int aId, int aMode) override {
        return mReal.TargetEncoder(aT, aId, aMode);
    }

private:
    static constexpr int kAdcs = 16;
    static constexpr int kPins = 64;
    static constexpr int kEncoders = 2;

    void ReadFifo();
    void Apply(const std::string &aLine);
    bool Set(const std::string &aKind, const std::string &aName, std::optional<double> aValue);

    NebioC &mReal;
    Logger mLog{"Inject"};
    std::mutex mMutex;
    int mFd = -1;
    // Keeps the FIFO open for writing, so a writer that closes is no end of file.
    int mKeepFd = -1;
    std::string mPartial;
    // -1: the hardware's.
    int mAdc[kAdcs];
    int mGpio[kPins];
    int mSr[8];
    int mEncoderId[kEncoders] = {-1, -1};
    int mEncoderSteps[kEncoders] = {};
    std::optional<std::pair<std::string, std::string>> mLoad;
};

}  // namespace neb

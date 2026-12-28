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
    void EncoderSetRaw(int aId, int aOn) override { mReal.EncoderSetRaw(aId, aOn); }
    int EncoderRaw(int aId) override { return mReal.EncoderRaw(aId); }
    void EncoderSetClick(int aId, int aOn) override { mReal.EncoderSetClick(aId, aOn); }
    void EngineSet(int aTarget, const std::string &aPrefix) override { mReal.EngineSet(aTarget, aPrefix); }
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
    void LedClearSc() override { mReal.LedClearSc(); }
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
    int ScOpenSender() override { return mReal.ScOpenSender(); }
    void ScCloseSender() override { mReal.ScCloseSender(); }
    int ScSenderOpen() override { return mReal.ScSenderOpen(); }
    int ScStartListener() override { return mReal.ScStartListener(); }
    void ScStopListener() override { mReal.ScStopListener(); }
    int ScListenerRunning() override { return mReal.ScListenerRunning(); }
    void ScSendPathInt(const std::string &aPath, int aValue) override { mReal.ScSendPathInt(aPath, aValue); }
    void ScSendPathFloat(const std::string &aPath, double aValue) override {
        mReal.ScSendPathFloat(aPath, aValue);
    }
    void ScLoad(const std::string &aFile, const std::string &aRoutes) override { mReal.ScLoad(aFile, aRoutes); }
    int ScSynthIsUp() override { return mReal.ScSynthIsUp(); }
    void ScSetSynthDown() override { mReal.ScSetSynthDown(); }
    std::optional<bool> ScWaitSynthUp(double aTimeout) override { return mReal.ScWaitSynthUp(aTimeout); }
    int ScIdle() override { return mReal.ScIdle(); }
    int CardClipCount() override { return mReal.CardClipCount(); }
    int OscOpen(int aPort) override { return mReal.OscOpen(aPort); }
    void OscClose() override { mReal.OscClose(); }
    void OscSendFloat(const std::string &aPath, double aValue) override { mReal.OscSendFloat(aPath, aValue); }
    void ScsynthSet(int aBus, double aValue) override { mReal.ScsynthSet(aBus, aValue); }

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

// What Nebulae needs from outside: nebio's C functions (Code/nebio/include/
// nebio.h), Csound's channels, the clock and random numbers. Production code
// passes the real ones (nebio_c_real.cpp); tests pass fakes.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "util/textnum.h"

namespace neb {

class NebioC {
public:
    virtual ~NebioC() = default;
    virtual int InputsInit() = 0;
    virtual std::string LastError() = 0;
    virtual long long Snapshot() = 0;
    virtual int SrBits() = 0;
    virtual int AdcCodes(int *aOut, int aN) = 0;
    virtual int GpioLevels(int *aOut, int aN) = 0;
    virtual int EncoderId(int aPinA, int aPinB) = 0;
    virtual int EncoderSteps(int aId) = 0;
    virtual void EncoderSetRaw(int aId, int aOn) = 0;
    virtual int EncoderRaw(int aId) = 0;
    virtual void EncoderSetClick(int aId, int aOn) = 0;
    virtual void EngineSet(int aTarget, const std::string &aPrefix) = 0;
    virtual void SetEol(int aHigh) = 0;
    virtual int SetInputRates(int aScan, int aDigital, int aAdc) = 0;
    virtual int InputScanHz() = 0;
    virtual int InputDigitalHz() = 0;
    virtual int InputAdcHz() = 0;
    virtual void SetScanJitter(double aFraction) = 0;
    virtual void SetScanTrigger(int aExternal) = 0;
    virtual void ScanTrigger() = 0;
    virtual int SetFastGpio(int aOn) = 0;
    virtual int FastGpio() = 0;
    virtual int SetGateInterrupts(int aOn) = 0;
    virtual int GateInterrupts() = 0;
    virtual void SetGateHoldoffUs(int aUs) = 0;
    virtual std::string Stats() = 0;
    virtual void LedClearSc() = 0;
    virtual int LedsInit() = 0;
    virtual void LedAnimationStop() = 0;
    virtual void LedSetButton(int aId, double aBrightness) = 0;
    virtual void LedSetRgb(int aId, double aR, double aG, double aB, double aBrightness) = 0;
    virtual void LedCommit() = 0;
    virtual void LedAnimation(const std::string &aColor, const std::string &aBehavior) = 0;
    virtual void LedSetDim(double aDim) = 0;
    virtual void LedSetNoPwm(int aOn) = 0;
    virtual void LedSetStagger(int aOn) = 0;
    virtual void LedProgress(double aFraction, double aSeconds) = 0;
    virtual void LedPoint(double aPosition, double aSpread, double aSeconds) = 0;
    virtual void LedProgressShown(int aOn) = 0;
    virtual void Shutdown() = 0;
    virtual int ScOpenSender() = 0;
    virtual void ScCloseSender() = 0;
    virtual int ScSenderOpen() = 0;
    virtual int ScStartListener() = 0;
    virtual void ScStopListener() = 0;
    virtual int ScListenerRunning() = 0;
    virtual void ScSendPathInt(const std::string &aPath, int aValue) = 0;
    virtual void ScSendPathFloat(const std::string &aPath, double aValue) = 0;
    virtual void ScLoad(const std::string &aFile, const std::string &aRoutes) = 0;
    virtual int ScSynthIsUp() = 0;
    virtual void ScSetSynthDown() = 0;
    // Woken by /neb/sc/ready (nebio); nullopt: not here, nebio.cpp polls ScSynthIsUp.
    virtual std::optional<bool> ScWaitSynthUp(double) { return std::nullopt; }
    // /neb/sc/idle came (nebio); 0 where there is none: the mix waits from the ready.
    virtual int ScIdle() { return 0; }
    virtual int CardClipCount() = 0;
    virtual int OscOpen(int aPort) = 0;
    virtual void OscClose() = 0;
    virtual void OscSendFloat(const std::string &aPath, double aValue) = 0;
    virtual void ScsynthSet(int aBus, double aValue) = 0;
};

// time.time() and time.sleep().
class Clock {
public:
    virtual ~Clock() = default;
    virtual double Time() = 0;
    virtual void Sleep(double aSeconds) = 0;
};

// random.randint(a, b) and random.random().
class Random {
public:
    virtual ~Random() = default;
    virtual int RandInt(int aA, int aB) = 0;
    virtual double RandUnit() = 0;
};

// Csound's control channels (ctcsound channelPtr / setControlChannel) and
// function tables (table).
class Csound {
public:
    virtual ~Csound() = default;
    virtual double *ChannelPtr(const std::string &aName, int aFlags) = 0;
    virtual void SetControlChannel(const std::string &aName, double aValue) = 0;
    virtual std::vector<double> Table(int aNumber) = 0;
};

constexpr int kCsoundControlChannel = 1;
constexpr int kCsoundInputChannel = 16;
constexpr int kCsoundOutputChannel = 32;

// The process-wide ones.
NebioC &TheNebioC();
Clock &TheClock();
Random &TheRandom();
void SetNebioC(NebioC *aC);
void SetClock(Clock *aC);
void SetRandom(Random *aR);

}  // namespace neb

// What Nebulae needs from outside: nebio's C functions (Code/nebio/include/
// nebio.h), Csound's channels, the clock and random numbers. Production code
// passes the real ones (nebio_c_real.cpp); tests pass fakes.
#pragma once

#include <optional>
#include <string>
#include <utility>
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
    virtual int EncoderRaw(int aId) = 0;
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
    virtual void LedClearEngine() = 0;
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
    virtual int ListenerStart() = 0;
    virtual void ListenerStop() = 0;
    virtual int ListenerRunning() = 0;
    // "/neb/<engine>/ready" and ".../idle" (nebio): watched from ReadyWatch
    // on. Where there is no nebio: ready at once, never idle (the mix waits
    // from the ready).
    virtual void ReadyWatch(const std::string &) {}
    virtual int Ready(const std::string &) { return 1; }
    virtual int Idle(const std::string &) { return 0; }
    virtual int CardClipCount() = 0;
    // The engines' targets by name (nebio_target_*); aForm 0 path, 1 bus.
    virtual int TargetAdd(const std::string &aTarget, int aPort, int aForm,
                          const std::string &aPrefix, const std::string &aOwnPrefix) = 0;
    virtual int TargetBus(const std::string &aTarget, const std::string &aName, int aBus) = 0;
    virtual void TargetRemove(const std::string &aTarget) = 0;
    virtual void TargetClear() = 0;
    virtual void TargetSendFloat(const std::string &aTarget, const std::string &aName, double aValue) = 0;
    virtual void TargetSendInt(const std::string &aTarget, const std::string &aName, int aValue) = 0;
    virtual void TargetSendOwnInt(const std::string &aTarget, const std::string &aName,
                                  int aValue) = 0;
    virtual void TargetSendOwnFloat(const std::string &aTarget, const std::string &aName,
                                    double aValue) = 0;
    virtual void TargetSendOwnStrings(const std::string &aTarget, const std::string &aName,
                                      const std::vector<std::string> &aArgs) = 0;
    // aMode 0 off, 1 raw, 2 click only.
    virtual int TargetEncoder(const std::string &aTarget, int aId, int aMode) = 0;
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

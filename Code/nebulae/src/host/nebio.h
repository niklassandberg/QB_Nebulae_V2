// nebio without the LEDs (the UI's): the inputs snapshot and the SC,
// OSC and gate settings over nebio's C functions (NebioC).
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "host/nebio_api.h"
#include "util/textnum.h"

namespace neb::nebio {

constexpr int kAdcCv = 0;
constexpr int kAdcPot = 1;
constexpr double kSnapshotMaxAge = 0.25;
constexpr int kGpioPins = 64;

NebioC &Inputs();
NebioC &Leds();  // the LED driver set up on first use, as nebio.leds()
long long Snapshot();
int SrBits();
int GpioLevel(int aPin);
int AdcCode(int aDevice, int aChannel);
const int *AdcCodes();  // filled in place by every snapshot()
int EncoderId(int aPinA, int aPinB);
int EncoderSteps(int aId);
void EncoderSetRaw(const std::string &aName, bool aOn);  // NEB_ASSERT: unknown name
bool EncoderRaw(const std::string &aName);
void EncoderSetClick(const std::string &aName, bool aOn);
// The bank's engine, "sclang" or "osc" (ENGINE_TARGETS): where the raw
// encoders go, as "<prefix>/enc/<name>".
void EngineSet(const std::string &aTarget, const std::string &aPrefix);  // NEB_ASSERT: unknown target
// The engine's LED colours (/neb/led/...) and sclang's /neb/sc/ready, on 3011.
void EngineStartListener();
void SetEol(bool aHigh);
std::tuple<int, int, int> SetInputRates(int aScan, int aDigital, int aAdc);
std::tuple<int, int, int> InputRates();
void SetScanJitter(double aFraction);
void SetScanTrigger(bool aExternal);
void ScanTrigger();
bool SetFastGpio(bool aOn);
bool FastGpio();
bool SetGateInterrupts(bool aOn, double aHoldoffMs);
std::string Stats();
void LedClearSc();
void LedAnimation(const std::string &aColor, const std::string &aBehavior = "cycle");
void LedAnimationStop();
void LedSetDim(double aDim);
void LedSetNoPwm(bool aOn);
void LedSetStagger(bool aOn);
// The button LEDs as a bar, 0..1 (nebio_led_progress); < 0: off; seconds > 0:
// off by itself that long after the call.
void LedProgress(double aFraction, double aSeconds = 0);
// One point instead of a bar (nebio_led_point): position 0..1, spread 0..1.
void LedPoint(double aPosition, double aSpread, double aSeconds = 0);
// false while Nebulae needs the button LEDs itself: the bar or point is kept,
// not shown (nebio_led_progress_shown).
void LedProgressShown(bool aOn);

// Color(r, g, b), 0-4095 each, white without arguments.
struct Color {
    double mR = 4095, mG = 4095, mB = 4095;
    double Red() const { return mR; }
    double Green() const { return mG; }
    double Blue() const { return mB; }
};

// Staged values become visible on update(); a value only goes to nebio
// when it changed (the last ones are shared by every LedDriver).
class LedDriver {
public:
    LedDriver();
    void Update();
    void SetButtonLed(std::string_view aName, double aValue);  // record next source freeze reset
    void SetRgb(std::string_view aName, double aR, double aG, double aB, double aBright);  // pitch_pos ...
    void Cleanup() {}

private:
    NebioC *mLib;
    bool mStaged = true;
};
bool ScOpen();
void ScClose();
bool ScIsOpen();
// Nebulae's own "/sclang/<name> <value>" (kSclangReserved).
void ScSend(const std::string &aName, int aValue = 0);
void ScSetSynthDown();
// True as soon as sclang sent /neb/sc/ready, false after timeout seconds.
bool ScWaitSynthUp(double aTimeout);
// True when sclang sent /neb/sc/idle since the last ScSetSynthDown.
bool ScIdle();
void ScLoad(const std::string &aFile, const std::string &aRoutes);
void ScSendPathFloat(const std::string &aPath, double aValue);
bool OscOpen(int aPort);
void OscClose();
void OscSend(const std::string &aPath, double aValue);
// /c_set on scsynth's control bus (the "/scsynth/<name>" lines of an .scd).
void ScsynthSet(int aBus, double aValue);
int CardClipCount();
std::string LastError();

void ResetForTests();  // the state as at program start

}  // namespace neb::nebio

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
// The bank's engine: the raw encoders go to its port (OscOpen) as
// "<prefix>/enc/<name>".
void EngineSet(const std::string &aPrefix);
// The engines' LED colours (/neb/led/...), ready and idle, on 3011.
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
void LedClearEngine();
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
// From now on "/neb/<aEngine>/ready" and ".../idle" count; Ready, Idle: it
// came since.
void ReadyWatch(const std::string &aEngine);
bool Ready(const std::string &aEngine);
bool Idle(const std::string &aEngine);
// True as soon as "/neb/<aEngine>/ready" came, false after aTimeout seconds.
bool WaitReady(const std::string &aEngine, double aTimeout);
bool OscOpen(int aPort);
void OscClose();
bool OscIsOpen();
// To the engine's port (OscOpen).
void OscSend(const std::string &aPath, double aValue);
void OscSendInt(const std::string &aPath, int aValue);
// Any engine, to 127.0.0.1:aPort (its target kept open: never blocks).
void OscSendIntFloat(int aPort, const std::string &aPath, int aI, double aF);
// Any engine: strings to 127.0.0.1:aPort.
void OscSendStrings(int aPort, const std::string &aPath, const std::vector<std::string> &aArgs);
int CardClipCount();
std::string LastError();

void ResetForTests();  // the state as at program start

}  // namespace neb::nebio

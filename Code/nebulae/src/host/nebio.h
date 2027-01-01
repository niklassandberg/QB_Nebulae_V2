// nebio without the LEDs (the UI's): the inputs snapshot and the SC,
// OSC and gate settings over nebio's C functions (NebioC).
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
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
// A target takes the encoder's steps (TargetEncoder). NEB_ASSERT: unknown name.
bool EncoderRaw(const std::string &aName);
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

// The engines' targets by name: one per running engine, its port and form.
// A send names a target and a control, never an engine or a port; to a target
// that is not there it is dropped.
enum class TargetForm {
    // "<prefix>/<name> value"
    kPath = 0,
    // "/c_set <bus> value", the name's bus (TargetBus)
    kBus = 1,
};
// A target as its engine describes it (Engine::Targets): the handler resolves
// the instrument's addresses with it, the engine adds it at its start.
struct TargetSpec {
    // As the nebconfig's addresses name it: "sclang" in sclang:<name>.
    std::string name;
    int port = 0;
    TargetForm form = TargetForm::kPath;
    std::string prefix, ownPrefix;
    // Its own messages under ownPrefix: an instrument sending there is refused.
    std::vector<std::string> ownMessages;
    // kBus: each control's bus.
    std::vector<std::pair<std::string, int>> buses;
};
// Replaces a target of the same name. aPrefix for its controls, aOwnPrefix
// for its own messages and raw encoders (Pd: "" and "/pd"). False (logged):
// not added.
bool TargetAdd(const std::string &aTarget, int aPort, TargetForm aForm, const std::string &aPrefix,
               const std::string &aOwnPrefix);
bool TargetBus(const std::string &aTarget, const std::string &aName, int aBus);
// Its socket closed at once.
void TargetRemove(const std::string &aTarget);
void TargetClear();
void TargetSend(const std::string &aTarget, const std::string &aName, double aValue);
void TargetSendInt(const std::string &aTarget, const std::string &aName, int aValue);
// The engine's own message: "<own prefix>/<name>" (save, loadScFile).
void TargetSendOwnInt(const std::string &aTarget, const std::string &aName, int aValue);
void TargetSendOwn(const std::string &aTarget, const std::string &aName, double aValue);
void TargetSendOwnStrings(const std::string &aTarget, const std::string &aName,
                          const std::vector<std::string> &aArgs);
// What aTarget takes of the encoder aEncoder ("pitch", "speed"): its steps
// and click as "<own prefix>/enc/<name>[/click]", only the click, or nothing.
// An encoder is raw while any target takes it. False: no such target.
enum class EncoderUse { kOff = 0, kRaw = 1, kClick = 2 };
bool TargetEncoder(const std::string &aTarget, const std::string &aEncoder, EncoderUse aUse);
int CardClipCount();
std::string LastError();

void ResetForTests();  // the state as at program start

}  // namespace neb::nebio

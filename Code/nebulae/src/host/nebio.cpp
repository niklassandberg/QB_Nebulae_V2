#include "host/nebio.h"
#include "util/nebassert.h"

#include <array>
#include <cmath>
#include <cstdlib>

#include "util/classlogger.h"

namespace neb::nebio {

namespace {
Logger gLog("Nebio");
bool gInputsReady = false;
bool gLedsReady = false;
// The LED chip's I2C bus can come after the program at boot: tried again.
bool gLedsTried = false;
double gNextLedTry = 0.0;
double gLastSnapshot = 0.0;
int gAdc[16] = {};
int gGpio[kGpioPins] = {};

int EncoderIndex(const std::string &aName) {
    if (aName == "pitch") return 0;
    NEB_ASSERT(aName == "speed", "no encoder %s", aName.c_str());
    return 1;
}

}  // namespace

NebioC &Inputs() {
    if (!gInputsReady) {
        if (TheNebioC().InputsInit() != 0)
            NLOG(gLog, ERROR, "nebio inputs init failed: %s", LastError().c_str());
        gInputsReady = true;
    }
    return TheNebioC();
}

long long Snapshot() {
    NebioC &l = gInputsReady ? TheNebioC() : Inputs();
    long long n = l.Snapshot();
    l.AdcCodes(gAdc, 16);
    l.GpioLevels(gGpio, kGpioPins);
    gLastSnapshot = TheClock().Time();
    return n;
}

int SrBits() { return (gInputsReady ? TheNebioC() : Inputs()).SrBits(); }

int GpioLevel(int aPin) {
    if (TheClock().Time() - gLastSnapshot > kSnapshotMaxAge) Snapshot();
    int level = (0 <= aPin && aPin < kGpioPins) ? gGpio[aPin] : -1;
    if (level < 0) {
        NLOG(gLog, ERROR, "nebio: GPIO %d is not an input handled by nebio", aPin);
        return 1;
    }
    return level;
}

int AdcCode(int aDevice, int aChannel) {
    if (!gInputsReady) Inputs();
    int k = aDevice * 8 + aChannel;
    NEB_ASSERT(k >= 0 && k < 16, "ADC %d channel %d", aDevice, aChannel);
    return gAdc[k];
}

const int *AdcCodes() {
    if (!gInputsReady) Inputs();
    return gAdc;
}

int EncoderId(int aPinA, int aPinB) { return Inputs().EncoderId(aPinA, aPinB); }
int EncoderSteps(int aId) { return Inputs().EncoderSteps(aId); }

namespace {
const std::map<std::string, int, std::less<>> kButtonLeds = {{"record", 0}, {"next", 1}, {"source", 2}, {"freeze", 3}, {"reset", 4}};
const std::map<std::string, int, std::less<>> kRgbLeds = {{"pitch_pos", 0}, {"pitch_neg", 1}, {"speed_pos", 2}, {"speed_neg", 3}};
// The values last sent, by LED number: an unchanged LED is not sent again.
std::array<std::optional<double>, 5> gButtonLast;
std::array<std::optional<std::array<double, 4>>, 4> gRgbLast;
}  // namespace

void EncoderSetRaw(const std::string &aName, bool aOn) {
    NebioC &l = Inputs();
    l.EncoderSetRaw(EncoderIndex(aName), aOn ? 1 : 0);
    // nebio showed the engine's colours meanwhile.
    gRgbLast.fill(std::nullopt);
}

bool EncoderRaw(const std::string &aName) {
    NebioC &l = Inputs();
    return l.EncoderRaw(EncoderIndex(aName)) != 0;
}

void EncoderSetClick(const std::string &aName, bool aOn) {
    NebioC &l = Inputs();
    l.EncoderSetClick(EncoderIndex(aName), aOn ? 1 : 0);
}

namespace {
int EngineTarget(const std::string &aTarget) {
    if (aTarget == "sclang") return 1;
    NEB_ASSERT(aTarget == "osc", "no engine target %s", aTarget.c_str());
    return 2;
}
}  // namespace

void EngineSet(const std::string &aTarget, const std::string &aPrefix) {
    TheNebioC().EngineSet(EngineTarget(aTarget), aPrefix);
}

void EngineStartListener() {
    if (TheNebioC().ScStartListener() != 0) NLOG(gLog, ERROR, "nebio: %s", LastError().c_str());
}

void SetEol(bool aHigh) { Inputs().SetEol(aHigh ? 1 : 0); }

std::tuple<int, int, int> SetInputRates(int aS, int aD, int aA) {
    if (TheNebioC().SetInputRates(aS, aD, aA) != 0)
        NLOG(gLog, ERROR, "nebio: %s", LastError().c_str());
    return InputRates();
}

std::tuple<int, int, int> InputRates() {
    NebioC &l = TheNebioC();
    int s = l.InputScanHz();
    int d = l.InputDigitalHz();
    int a = l.InputAdcHz();
    return {s, d, a};
}

void SetScanJitter(double aFraction) { TheNebioC().SetScanJitter(aFraction); }
void SetScanTrigger(bool aExternal) { TheNebioC().SetScanTrigger(aExternal ? 1 : 0); }
void ScanTrigger() { TheNebioC().ScanTrigger(); }

bool SetFastGpio(bool aOn) {
    if (Inputs().SetFastGpio(aOn ? 1 : 0) != 0)
        NLOG(gLog, ERROR, "nebio: %s", LastError().c_str());
    return FastGpio();
}

bool FastGpio() { return TheNebioC().FastGpio() != 0; }

bool SetGateInterrupts(bool aOn, double aHoldoffMs) {
    NebioC &l = Inputs();
    // lround: to the nearest whole number, halves away from zero.
    l.SetGateHoldoffUs(static_cast<int>(std::lround(aHoldoffMs * 1000)));
    if (l.SetGateInterrupts(aOn ? 1 : 0) != 0)
        NLOG(gLog, ERROR, "nebio: %s", LastError().c_str());
    return l.GateInterrupts() != 0;
}

std::string Stats() { return TheNebioC().Stats(); }
void LedClearSc() { TheNebioC().LedClearSc(); }

NebioC &Leds() {
    if (!gLedsReady && TheClock().Time() >= gNextLedTry) {
        if (!gLedsTried) {
            std::system("pkill -1 -x bootleds");
            TheClock().Sleep(0.05);
        }
        if (TheNebioC().LedsInit() == 0) {
            gLedsReady = true;
            if (gLedsTried) NLOG(gLog, INFO, "nebio LEDs ready");
        } else {
            if (!gLedsTried)
                NLOG(gLog, WARNING, "nebio LED init failed (trying again): %s", LastError().c_str());
            gNextLedTry = TheClock().Time() + 0.5;
        }
        gLedsTried = true;
    }
    return TheNebioC();
}

void LedAnimation(const std::string &aColor, const std::string &aBehavior) { Leds().LedAnimation(aColor, aBehavior); }
void LedAnimationStop() { Leds().LedAnimationStop(); }
void LedSetDim(double aDim) { Leds().LedSetDim(aDim); }
void LedSetNoPwm(bool aOn) { Leds().LedSetNoPwm(aOn ? 1 : 0); }
void LedSetStagger(bool aOn) { Leds().LedSetStagger(aOn ? 1 : 0); }
void LedProgress(double aFraction, double aSeconds) { Leds().LedProgress(aFraction, aSeconds); }
void LedPoint(double aPosition, double aSpread, double aSeconds) {
    Leds().LedPoint(aPosition, aSpread, aSeconds);
}
// Only a flag: no reason to start the LEDs (leds()) for it.
void LedProgressShown(bool aOn) { TheNebioC().LedProgressShown(aOn ? 1 : 0); }

LedDriver::LedDriver() : mLib(&Leds()) {}

void LedDriver::Update() {
    Leds();
    if (mStaged) {
        mStaged = false;
        mLib->LedCommit();
    }
}

void LedDriver::SetButtonLed(std::string_view aName, double aValue) {
    auto it = kButtonLeds.find(aName);
    if (it == kButtonLeds.end()) return;
    auto &last = gButtonLast[it->second];
    if (last == aValue) return;
    last = aValue;
    mStaged = true;
    mLib->LedSetButton(it->second, aValue);
}

void LedDriver::SetRgb(std::string_view aName, double aR, double aG, double aB, double aBright) {
    auto it = kRgbLeds.find(aName);
    if (it == kRgbLeds.end()) return;
    std::array<double, 4> v{aR, aG, aB, aBright};
    auto &last = gRgbLast[it->second];
    if (last == v) return;
    last = v;
    mStaged = true;
    mLib->LedSetRgb(it->second, aR, aG, aB, aBright);
}
bool ScOpen() {
    if (TheNebioC().ScSenderOpen()) return true;
    if (TheNebioC().ScOpenSender() != 0) {
        NLOG(gLog, ERROR, "nebio: %s", LastError().c_str());
        return false;
    }
    return true;
}

void ScClose() { TheNebioC().ScCloseSender(); }

bool ScIsOpen() { return TheNebioC().ScSenderOpen() != 0; }

void ScSend(const std::string &aName, int aValue) { TheNebioC().ScSendPathInt("/sclang/" + aName, aValue); }

void ScSetSynthDown() { TheNebioC().ScSetSynthDown(); }

bool ScWaitSynthUp(double aTimeout) {
    if (auto up = TheNebioC().ScWaitSynthUp(aTimeout)) return *up;
    double end = TheClock().Time() + aTimeout;
    while (!TheNebioC().ScSynthIsUp()) {
        if (TheClock().Time() >= end) return false;
        TheClock().Sleep(0.01);
    }
    return true;
}

bool ScIdle() { return TheNebioC().ScIdle() != 0; }

void ScLoad(const std::string &aFile, const std::string &aRoutes) { TheNebioC().ScLoad(aFile, aRoutes); }
void ScSendPathFloat(const std::string &aPath, double aValue) { TheNebioC().ScSendPathFloat(aPath, aValue); }

bool OscOpen(int aPort) {
    if (TheNebioC().OscOpen(aPort) != 0) {
        NLOG(gLog, ERROR, "nebio: %s", LastError().c_str());
        return false;
    }
    return true;
}

void OscClose() { TheNebioC().OscClose(); }
void OscSend(const std::string &aPath, double aValue) { TheNebioC().OscSendFloat(aPath, aValue); }
void ScsynthSet(int aBus, double aValue) { TheNebioC().ScsynthSet(aBus, aValue); }
int CardClipCount() { return TheNebioC().CardClipCount(); }

std::string LastError() { return TheNebioC().LastError(); }

void ResetForTests() {
    gInputsReady = false;
    gLedsReady = false;
    gLedsTried = false;
    gNextLedTry = 0.0;
    gLastSnapshot = 0.0;
    for (int &v : gAdc) v = 0;
    for (int &v : gGpio) v = 0;
    gButtonLast.fill(std::nullopt);
    gRgbLast.fill(std::nullopt);
}

}  // namespace neb::nebio

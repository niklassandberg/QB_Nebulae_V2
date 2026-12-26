// ui.py: the encoders and LEDs on top of the control handler: pitch and speed,
// encoder pages, secondary controls, the instr selector and the configsettings
// page.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "classlogger.h"
#include "controlhandler.h"
#include "encoder.h"
#include "encoderpages.h"
#include "filehandler.h"
#include "inputs.h"
#include "nebio.h"
#include "scripts.h"

namespace neb {

// Longer than one clip report period, so steady clipping stays red.
constexpr long long kClipHoldMs = 8;
// Drawing the encoder LEDs every update cost a fifth of the main loop's CPU.
constexpr long long kLedDrawMs = 10;
extern const std::vector<std::string> kBanks;
extern const std::vector<std::string> kEngineModes;
constexpr double kLedDimStep = 0.02;
// How often a change from the web page (/config) is looked for.
constexpr long long kWebRequestMs = 500;
// Configsettings pages: one colour per pair of pages, pitch_pos the first.
constexpr long long kConfigPageSize = 5;
constexpr long long kConfigPageSteps = 4;
constexpr long long kPowerSteps = 4;
extern const std::vector<std::string> kPowerOrder;

// The speed encoder pressed and turned: the rate one octave along 4, 2, 1 ..
// 1/8, 0, -1/8 .. -4 (direction 1 toward 4). A fine detune stays: a step below
// the smallest lands on 0 and keeps that magnitude in zeroMagnitude, the next
// step goes on from it, mirrored. Past 4 there is no step.
double SpeedOctaveStep(double aRate, int aDirection, double &aZeroMagnitude);

namespace ui {
// subprocess.Popen(command): systemctl reboot / restart nebulae.service.
extern std::function<void(const std::vector<std::string> &)> gPopen;
}  // namespace ui

class EncoderControlHandler;

class UserInterface {
public:
    explicit UserInterface(ControlHandler *aControlhandler);

    void Update();
    void TrackInputClip();
    bool InputClipped() const { return now - clipTime < kClipHoldMs; }
    void ShowInputClip(bool aShow);
    void ClearAllLeDs();
    void DisplayInstrSel();
    void AnimateEditFunction(const std::string &aName);
    void AnimateBufferWrite();
    void AnimateBufferFailure();
    void AnimateRestoration();
    bool PressedPitch() const { return pitchClick.State(); }
    bool PressedSpeed() const { return speedClick.State(); }
    int ClickedPitch();
    int ClickedSpeed();
    int GetDelta(const std::string &aName) const;
    void SetSpeedAmount();
    void SetAltSpeedAmount();
    void UpdateButtonCombo(const std::string &aMode);
    void ShowInputLevel();
    EncoderPages *PagedEncoder(const std::string &aName, const std::string &aMode);
    void UpdatePagedEncoder(const std::string &aName);
    void DrawPageLeds(const std::string &aName, EncoderPages &aPages);
    void SetSpeedLeds(const std::string &aMode);
    void UpdateSpeed(const std::string &aMode);
    void UpdateLedDim();
    void ApplyLeds();
    void ApplyGates();
    void ApplyFastGpio();
    void ApplyWebRequest();
    void RestartNebulae(const std::string &aSource);
    void UpdatePowerSelect();
    void SetInstrSelBank(const std::string &aBank, FileList &aFHandle);
    void SetPitchAmount();
    void SetAltPitchAmount();
    void SetPitchLeds(const std::string &aMode);
    // (neg colour, neg brightness, pos colour, pos brightness)
    std::tuple<nebio::Color, double, nebio::Color, double> SpeedFactorLeds(double aTranslatedSpeed);
    std::tuple<nebio::Color, double, nebio::Color, double> PitchLeds(double aPitchAmt);
    void TurnConfigPage();
    void UpdatePitch(const std::string &aMode);
    void SetRgb(std::string_view aName, double aR, double aG, double aB, double aBright = 1.0) {
        ledDriver.SetRgb(aName, aR, aG, aB, aBright);
    }
    void SetButtonLed(std::string_view aName, double aBright) { ledDriver.SetButtonLed(aName, aBright); }
    void Cleanup();
    bool GetReloadRequest() const { return reloadFlag; }
    void SetAltNextLed(double aMode);
    FileList &InstrSelHandle() { return BankHandle(controlhandler->GetInstrSelBank()); }
    FileList &BankHandle(const std::string &aBank);
    std::optional<std::string> GetNewInstr();  // none past the bank's files
    void RefreshFileHandlers();
    void SetCurrentInstr(const std::string &aInstr);
    nebio::Color BlendColor(const nebio::Color &aA, const nebio::Color &aB, double aAmount) const;

    ControlHandler *controlhandler;
    std::optional<std::string> currentInstr;
    int ledState = 1;
    nebio::LedDriver ledDriver;
    Switch pitchClick{22};  // pitch encoder click GPIO
    Switch speedClick{26};  // speed encoder click GPIO
    EncoderWorker encoderPitch{17, 27};
    EncoderWorker encoderSpeed{6, 13};
    long long pitchDelay = 0, speedDelay = 0;
    int pitchIncDir = 0, speedIncDir = 0;
    long long encoderDelayTime = 500;
    long long now;
    bool pitchBlinkAnimFlag = false;
    long long pitchBlinkTimer;
    int deltaP = 0, deltaS = 0;
    double speedAmount = 0, altSpeedAmount = 0, pitchAmount = 0, altPitchAmount = 0;
    double speedZeroMagnitude = 0.125;
    std::string mode = "normal";
    std::unique_ptr<ScriptHandler> scriptFhandle;
    bool scriptsShown = false;
    std::unique_ptr<FileHandler> instrFhandle, scFhandle, puredataFhandle, progFhandle;
    int bankShiftCounter = 0;
    std::map<std::string, std::pair<long long, long long>> instrSelSaved;  // bank -> (idx, offset)
    bool reloadFlag = false;  // reload the whole program
    double altFileBright = 0.0, altFileCnt = 0.0;
    int blinkCounter = 0;
    bool prevBlink = false, blink = false;
    long long timePressedPitch, timePressedSpeed;
    bool speedTurnedHeld = false;  // blocks the instr selector (button combination)
    std::map<std::string, long long> pageJumpDelay{{"speed", 0}, {"pitch", 0}};
    std::map<std::string, int> pageIncDir{{"speed", 0}, {"pitch", 0}};
    bool ignoreNextPitchClick = false, ignoreNextSpeedClick = false;
    bool restoreDefaultsFlag = false;
    ControlHandler *clipHandler = nullptr;
    int clipCount = 0;
    long long clipTime = -kClipHoldMs;
    bool clipShown = false;
    long long ledDrawTime = -kLedDrawMs;
    bool drawLeds = true;
    bool ledDimMode = false;
    double ledDim;
    bool powerSelectMode = false;
    int powerSelect = 0, powerSelectAcc = 0;
    long long configPageAcc = 0;
    long long webRequestTime = 0;

private:
    EncoderControlHandler *Encoders();  // nullptr: a bank without encoder pages
    Logger mLog{"UserInterface"};
};

}  // namespace neb

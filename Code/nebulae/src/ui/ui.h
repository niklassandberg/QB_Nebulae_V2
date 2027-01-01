// The encoders and LEDs on top of the control handler: pitch and speed,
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

#include "controls/controlhandler.h"
#include "controls/encoder.h"
#include "controls/encoderpages.h"
#include "controls/inputs.h"
#include "host/filehandler.h"
#include "host/nebio.h"
#include "ui/configpage.h"
#include "util/classlogger.h"

namespace neb {

// Longer than one clip report period, so steady clipping stays red.
constexpr long long kClipHoldMs = 8;
// Drawing the encoder LEDs every update cost a fifth of the main loop's CPU.
constexpr long long kLedDrawMs = 10;
extern const std::vector<std::string> kBanks;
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
    bool InputClipped() const { return mNow - mClipTime < kClipHoldMs; }
    void ShowInputClip(bool aShow);
    void ClearAllLeDs();
    void DisplayInstrSel();
    void AnimateEditFunction(const std::string &aName);
    void AnimateBufferWrite();
    void AnimateBufferFailure();
    void AnimateRestoration();
    bool PressedPitch() const { return mPitchClick.State(); }
    bool PressedSpeed() const { return mSpeedClick.State(); }
    int ClickedPitch();
    int ClickedSpeed();
    int GetDelta(const std::string &aName) const;
    void SetSpeedAmount();
    void SetAltSpeedAmount();
    void UpdateButtonCombo(ControlMode aMode);
    void ShowInputLevel();
    EncoderPages *PagedEncoder(const std::string &aName, ControlMode aMode);
    void UpdatePagedEncoder(const std::string &aName);
    void DrawPageLeds(const std::string &aName, EncoderPages &aPages);
    void SetSpeedLeds(ControlMode aMode);
    void UpdateSpeed(ControlMode aMode);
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
    void SetPitchLeds(ControlMode aMode);
    // (neg colour, neg brightness, pos colour, pos brightness)
    std::tuple<nebio::Color, double, nebio::Color, double> SpeedFactorLeds(double aTranslatedSpeed);
    std::tuple<nebio::Color, double, nebio::Color, double> PitchLeds(double aPitchAmt);
    void TurnConfigPage();
    void UpdatePitch(ControlMode aMode);
    void SetRgb(std::string_view aName, double aR, double aG, double aB, double aBright = 1.0) {
        mLedDriver.SetRgb(aName, aR, aG, aB, aBright);
    }
    void SetButtonLed(std::string_view aName, double aBright) { mLedDriver.SetButtonLed(aName, aBright); }
    void Cleanup();
    bool GetReloadRequest() const { return mReloadFlag; }
    void SetAltNextLed(double aMode);
    FileList &InstrSelHandle() { return BankHandle(mControlhandler->GetInstrSelBank()); }
    FileList &BankHandle(const std::string &aBank);
    std::optional<std::string> GetNewInstr();  // none past the bank's files
    void RefreshFileHandlers();
    void SetCurrentInstr(const std::string &aInstr);
    nebio::Color BlendColor(const nebio::Color &aA, const nebio::Color &aB, double aAmount) const;

    ControlHandler *mControlhandler;
    // Before every restart of Nebulae or the Pi from here: what the next start
    // needs is written with the settings now (Nebulae::WriteBootInstr).
    std::function<void()> mBeforeRestart;
    std::optional<std::string> mCurrentInstr;
    int mLedState = 1;
    nebio::LedDriver mLedDriver;
    Switch mPitchClick{22};  // pitch encoder click GPIO
    Switch mSpeedClick{26};  // speed encoder click GPIO
    EncoderWorker mEncoderPitch{17, 27};
    EncoderWorker mEncoderSpeed{6, 13};
    long long mPitchDelay = 0, mSpeedDelay = 0;
    int mPitchIncDir = 0, mSpeedIncDir = 0;
    long long mEncoderDelayTime = 500;
    long long mNow;
    bool mPitchBlinkAnimFlag = false;
    long long mPitchBlinkTimer;
    int mDeltaP = 0, mDeltaS = 0;
    double mSpeedAmount = 0, mAltSpeedAmount = 0, mPitchAmount = 0, mAltPitchAmount = 0;
    double mSpeedZeroMagnitude = 0.125;
    ControlMode mMode = ControlMode::Normal;
    std::unique_ptr<ScriptHandler> mScriptFhandle;
    bool mScriptsShown = false;
    std::unique_ptr<FileHandler> mInstrFhandle, mScFhandle, mPuredataFhandle, mProgFhandle;
    int mBankShiftCounter = 0;
    std::map<std::string, std::pair<long long, long long>> mInstrSelSaved;  // bank -> (idx, offset)
    bool mReloadFlag = false;  // reload the whole program
    double mAltFileBright = 0.0, mAltFileCnt = 0.0;
    int mBlinkCounter = 0;
    bool mPrevBlink = false, mBlink = false;
    long long mTimePressedPitch, mTimePressedSpeed;
    bool mSpeedTurnedHeld = false;  // blocks the instr selector (button combination)
    std::map<std::string, long long> mPageJumpDelay{{"speed", 0}, {"pitch", 0}};
    std::map<std::string, int> mPageIncDir{{"speed", 0}, {"pitch", 0}};
    bool mIgnoreNextPitchClick = false, mIgnoreNextSpeedClick = false;
    bool mRestoreDefaultsFlag = false;
    ControlHandler *mClipHandler = nullptr;
    int mClipCount = 0;
    long long mClipTime = -kClipHoldMs;
    bool mClipShown = false;
    long long mLedDrawTime = -kLedDrawMs;
    bool mDrawLeds = true;
    bool mLedDimMode = false;
    double mLedDim;
    bool mPowerSelectMode = false;
    int mPowerSelect = 0, mPowerSelectAcc = 0;
    long long mConfigPageAcc = 0;
    long long mWebRequestTime = 0;

private:
    EncoderControlHandler *Encoders();  // nullptr: a bank without encoder pages
    Logger mLog{"UserInterface"};
};

}  // namespace neb

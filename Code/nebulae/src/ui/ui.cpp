#include "ui/ui.h"

#include "util/fastmath.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "config/configsettings.h"
#include "config/nebconfig.h"
#include "controls/controlhandlerEncoders.h"

namespace neb {

const std::vector<std::string> kBanks = {"instr", "supercollider", "puredata", "programs", "configsettings"};
const std::vector<std::string> kPowerOrder = {"off", "yield", "shell", "nohlt"};

namespace {

const Colour kConfigPageColors[] = {{4095, 4095, 4095}, {4095, 2800, 0}, {4095, 0, 0},
                                     {0, 4095, 0},       {0, 0, 4095},    {3037, 200, 3825}};
constexpr long long kConfigPageColorCount = 6;

struct PowerColor {
    double r, g, b, bright;
};
PowerColor PowerLevelColour(const std::string &aLevel) {
    if (aLevel == "off") return {4095, 0, 0, 1.0};
    if (aLevel == "yield") return {0, 4095, 0, 1.0};
    if (aLevel == "shell") return {0, 0, 4095, 1.0};
    return {4095, 2800, 0, 1.0};  // nohlt
}

bool Contains(const std::vector<std::string> &aList, const std::string &aX) {
    return std::find(aList.begin(), aList.end(), aX) != aList.end();
}

// lround: to the nearest whole number, halves away from zero.
long long NowMs() { return std::llround(TheClock().Time() * 1000); }

void RunCommand(const std::vector<std::string> &aCommand) {
    std::string line;
    for (auto &a : aCommand) line += (line.empty() ? "" : " ") + a;
    std::system((line + " &").c_str());
}

}  // namespace

std::function<void(const std::vector<std::string> &)> ui::gPopen = RunCommand;

UserInterface::UserInterface(ControlHandler *aControlhandler) : mControlhandler(aControlhandler) {
    mEncoderPitch.Start();  // start interrupt in a separate thread
    mEncoderSpeed.Start();
    mNow = NowMs();
    mPitchBlinkTimer = mNow;
    mSpeedAmount = mControlhandler->GetStaticVal("speed").value_or(0);
    mPitchAmount = mControlhandler->GetStaticVal("pitch").value_or(0);
    RefreshFileHandlers();
    mControlhandler->SetInstrSelNumFiles(InstrSelHandle().NumFiles());
    mTimePressedPitch = mNow;
    mTimePressedSpeed = mNow;
    ClearAllLeDs();
    mLedDim = TheConfigSettings().LedDim();
    NLOG(mLog, INFO, "LED dim %.2f", mLedDim);
    nebio::LedSetDim(mLedDim);
    ApplyLeds();
}

EncoderControlHandler *UserInterface::Encoders() { return dynamic_cast<EncoderControlHandler *>(mControlhandler); }

void UserInterface::Update() {
    mNow = NowMs();
    mDrawLeds = mNow - mLedDrawTime >= kLedDrawMs;
    if (mDrawLeds) mLedDrawTime = mNow;
    if (!mReloadFlag) mLedDriver.Update();
    mPitchClick.Update();
    mSpeedClick.Update();
    mDeltaP = mEncoderPitch.GetSteps();
    mDeltaS = mEncoderSpeed.GetSteps();
    mMode = mControlhandler->Mode();
    TrackInputClip();
    if (mNow - mWebRequestTime >= kWebRequestMs) {
        mWebRequestTime = mNow;
        ApplyWebRequest();
    }
    bool shown = mMode == ControlMode::InstrSelector && !mLedDimMode && !mPowerSelectMode &&
                 mControlhandler->GetInstrSelBank() == "configsettings";
    if (shown != mScriptsShown) {
        mScriptsShown = shown;
        if (shown)
            mScriptFhandle->StartPolling();
        else
            mScriptFhandle->StopPolling();
    }
    if (mLedDimMode) {
        UpdateLedDim();
        return;
    }
    if (mPowerSelectMode) {
        UpdatePowerSelect();
        return;
    }

    if (mMode == ControlMode::Secondary) {
        if (mRestoreDefaultsFlag) {
            AnimateRestoration();
        } else if (mControlhandler->GetEditFunctionFlag("reset")) {
            AnimateEditFunction("reset");
        } else {
            SetButtonLed("freeze", mControlhandler->GetAltLedValue("freeze_alt"));
            SetButtonLed("source", mControlhandler->GetAltLedValue("source_alt"));
            SetButtonLed("record", mControlhandler->GetAltLedValue("record_alt"));
            SetButtonLed("reset", mControlhandler->GetAltLedValue("reset_alt"));
            if (mCurrentInstr == "a_granularlooper")
                SetAltNextLed(mControlhandler->GetAltValue("file_alt"));
            else
                SetButtonLed("next", mControlhandler->GetAltLedValue("file_alt"));
        }
    } else if (mMode == ControlMode::InstrSelector) {
        DisplayInstrSel();
    } else {
        if (mRestoreDefaultsFlag) {
            AnimateRestoration();
        } else {
            SetButtonLed("freeze", mControlhandler->GetLedValue("freeze"));
            SetButtonLed("source", mControlhandler->GetLedValue("source"));
            SetButtonLed("record", mControlhandler->GetLedValue("record"));
            SetButtonLed("next", mControlhandler->GetLedValue("file"));
        }
        if (mControlhandler->GetEditFunctionFlag("reset")) {
            AnimateEditFunction("reset");
        } else if (mControlhandler->GetEditFunctionFlag("record")) {
            AnimateEditFunction("record");
        } else if (mControlhandler->GetEditFunctionFlag("source")) {
            AnimateEditFunction("source");
            long long tempidx = -1;
            const std::string &bank = mControlhandler->mCurrentBank;
            if (bank == "instr")
                tempidx = mInstrFhandle->GetIndex(mControlhandler->mCurrentInstr);
            else if (bank == "supercollider")
                tempidx = mScFhandle->GetIndex(mControlhandler->mCurrentInstr);
            else if (bank == "puredata")
                tempidx = mPuredataFhandle->GetIndex(mControlhandler->mCurrentInstr);
            else if (bank == "programs")
                tempidx = mProgFhandle->GetIndex(mControlhandler->mCurrentInstr);
            if (tempidx < 0) {
                // Not in its bank (removed from the stick, or the factory fallback).
                NLOG(mLog, WARNING, "%s is not in the %s bank: not reloaded", mControlhandler->mCurrentInstr.c_str(),
                     bank.c_str());
                mControlhandler->ClearEditFunctionFlag("source");
            } else {
                mControlhandler->SetInstrSelIdx(tempidx);
                mControlhandler->SetInstrSelBank(bank);
                mReloadFlag = true;
            }
        } else if (mControlhandler->mWritingBuffer) {
            AnimateBufferWrite();
        } else if (mControlhandler->mBufferFailure) {
            AnimateBufferFailure();
        } else if (!mRestoreDefaultsFlag) {
            if (mCurrentInstr == "a_granularlooper") {
                if (mControlhandler->SizeStatusComm().GetState() == 0) {
                    if (mControlhandler->EolComm().GetState() > 0)
                        SetButtonLed("reset", 1.0);
                    else
                        SetButtonLed("reset", 0.0);
                } else {
                    SetButtonLed("reset", 1.0);
                }
            } else {
                SetButtonLed("reset", mControlhandler->GetLedValue("reset") == 1 ? 1.0 : 0.0);
            }
        }
    }

    bool combo = mControlhandler->ComboHeld() && mMode != ControlMode::InstrSelector;
    if (combo) {
        UpdateButtonCombo(mMode);
    } else {
        UpdateSpeed(mMode);
        UpdatePitch(mMode);
    }
    // With the input level, behind the button combination.
    ShowInputClip(combo);
}

// Every update, so an old clip never shows on holding the combination.
// A new control handler only takes the count over.
void UserInterface::TrackInputClip() {
    int count = mControlhandler->InputClipCount();
    if (mClipHandler != mControlhandler)
        mClipHandler = mControlhandler;
    else if (count != mClipCount)
        mClipTime = mNow;
    mClipCount = count;
}

void UserInterface::ShowInputClip(bool aShow) {
    if (aShow && InputClipped()) {
        for (const char *name : {"speed_pos", "speed_neg", "pitch_pos", "pitch_neg"}) SetRgb(name, 4095, 0, 0, 1.0);
        mClipShown = true;
    } else if (mClipShown) {
        mClipShown = false;
        mLedDrawTime = -kLedDrawMs;
        // A rawencoder pitch is not redrawn under the combination.
        if (mControlhandler->IsRaw("pitch")) {
            SetRgb("pitch_pos", 4095, 4095, 4095, 0.0);
            SetRgb("pitch_neg", 4095, 4095, 4095, 0.0);
        }
    }
}

void UserInterface::ClearAllLeDs() {
    SetRgb("pitch_pos", 4095, 4095, 4095, 0.0);
    SetRgb("pitch_neg", 4095, 4095, 4095, 0.0);
    SetRgb("speed_pos", 4095, 4095, 4095, 0.0);
    SetRgb("speed_neg", 4095, 4095, 4095, 0.0);
    SetButtonLed("reset", 0.0);
    SetButtonLed("record", 0.0);
    SetButtonLed("freeze", 0.0);
    SetButtonLed("source", 0.0);
    SetButtonLed("next", 0.0);
}

void UserInterface::DisplayInstrSel() {
    double values[5] = {0, 0, 0, 0, 0};
    bool blinkOn = (mNow & 500) > 250;
    const double lowBright = 0.3;
    FileList &fHandle = InstrSelHandle();
    long long idx = mControlhandler->GetInstrSelIdx();
    long long offset = mControlhandler->GetInstrSelOffset();
    long long led = idx - offset;
    bool paged = &fHandle == mScriptFhandle.get();
    if (paged) {
        for (long long i = 0; i < 5; ++i) {
            if (offset + i < fHandle.NumFiles()) {
                bool on = mScriptFhandle->State(offset + i) == scripts::kOn;
                values[i] = on ? 1.0 : lowBright;
            }
        }
        if (led >= 0 && led <= 4 && !blinkOn) values[led] = 0.0;
    } else {
        for (long long i = 0; i < 5; ++i)
            if (i < fHandle.NumFiles()) values[i] = lowBright;
        if (led >= 0 && led <= 4) values[led] = 1;
    }
    if (offset > 0 && !paged) {
        double val;
        if (blinkOn)
            val = idx == offset ? 1.0 : 0.0;  // bright blink
        else
            val = idx < offset ? 1.0 : lowBright;
        values[0] = val;
    }
    if (offset + 5 < fHandle.NumFiles() && !paged) {
        double val;
        if (blinkOn)
            val = idx == offset + 4 ? 1.0 : 0.0;  // bright blink
        else
            val = idx > offset + 4 ? 1.0 : lowBright;
        values[4] = val;
    }
    SetButtonLed("record", values[0]);
    SetButtonLed("next", values[1]);
    SetButtonLed("source", values[2]);
    SetButtonLed("reset", values[3]);
    SetButtonLed("freeze", values[4]);
}

void UserInterface::AnimateEditFunction(const std::string &aName) {
    if (mControlhandler->GetEditFunctionFlag(aName)) {
        if (mBlinkCounter < 5) {
            mPrevBlink = mBlink;
            mBlink = (mNow & 100) < 50;
            if (!mBlink && mPrevBlink) mBlinkCounter += 1;
            SetButtonLed(aName, mBlink ? 1 : 0);
        } else {
            mControlhandler->ClearEditFunctionFlag(aName);
            mBlinkCounter = 0;
            SetButtonLed(aName, 0);
        }
    } else {
        mPrevBlink = mBlink;
        mBlink = false;
    }
}

void UserInterface::AnimateBufferWrite() {
    mPrevBlink = mBlink;
    mBlink = (mNow & 500) < 250;
    SetButtonLed("freeze", mBlink ? 1 : 0);
    SetButtonLed("record", mBlink ? 1 : 0);
}

void UserInterface::AnimateBufferFailure() {
    static const char *const kAll[] = {"record", "next", "source", "reset", "freeze"};
    mPrevBlink = mBlink;
    if (mControlhandler->mBufferFailure) {
        if (mBlinkCounter < 10) {
            mBlink = (mNow & 250) < 125;
            if (mBlink) {
                if (!mPrevBlink) mBlinkCounter += 1;
                for (auto *n : kAll) SetButtonLed(n, 1);
            } else {
                for (auto *n : kAll) SetButtonLed(n, 0);
            }
        } else {
            mControlhandler->mBufferFailure = false;
            mBlinkCounter = 0;
            for (auto *n : kAll) SetButtonLed(n, 0);
        }
    } else {
        mBlink = false;
    }
}

void UserInterface::AnimateRestoration() {
    if (mBlinkCounter < 4) {
        mPrevBlink = mBlink;
        mBlink = (mNow & 100) < 50;
        if (!mBlink && mPrevBlink) mBlinkCounter += 1;
        for (const char *name : {"reset", "record", "next", "source", "freeze"}) SetButtonLed(name, mBlink ? 1 : 0);
    } else {
        mRestoreDefaultsFlag = false;
        mBlinkCounter = 0;
        // "file" is no LED name (nebio.LedDriver ignores it): next keeps its value.
        for (const char *name : {"reset", "record", "file", "source", "freeze"}) SetButtonLed(name, 0);
    }
}

int UserInterface::ClickedPitch() {
    if (!mPitchClick.FallingEdge()) return 0;
    if (!mIgnoreNextPitchClick) return 1;
    mIgnoreNextPitchClick = false;
    return 0;
}

int UserInterface::ClickedSpeed() {
    if (!mSpeedClick.FallingEdge()) return 0;
    if (!mIgnoreNextSpeedClick) return 1;
    mIgnoreNextSpeedClick = false;
    return 0;
}

int UserInterface::GetDelta(const std::string &aName) const {
    // speed or pitch
    return aName == "speed" ? mDeltaS : mDeltaP;
}

double SpeedOctaveStep(double aRate, int aDirection, double &aZeroMagnitude) {
    const double smallest = 0.125 / std::sqrt(2.0);
    if (std::fabs(aRate) < smallest / 2) return aDirection * aZeroMagnitude;
    if ((aRate > 0) != (aDirection > 0)) {
        if (std::fabs(aRate / 2) >= smallest) return aRate / 2;
        aZeroMagnitude = std::fabs(aRate);
        return 0;
    }
    return std::fabs(aRate * 2) <= 4.0 + 1e-9 ? aRate * 2 : aRate;
}

void UserInterface::SetSpeedAmount() {
    mSpeedAmount = mControlhandler->GetStaticVal("speed").value_or(0);
    int inc = GetDelta("speed");
    if (mSpeedClick.State()) {
        // Turned while pressed, even by an ignored step: the release is no click.
        if (inc != 0) mIgnoreNextSpeedClick = true;
        // As pitch: octave steps, the first one after a change of direction ignored.
        if (inc != 0 && mSpeedDelay == -1) {
            int direction = inc > 0 ? 1 : -1;
            if (mSpeedIncDir == direction) {
                double rate = SpeedOctaveStep(mSpeedAmount * 8.0 - 4.0, direction, mSpeedZeroMagnitude);
                mSpeedAmount = (rate + 4.0) / 8.0;
                mIgnoreNextSpeedClick = true;
                mSpeedDelay = mNow + 125;
            }
            mSpeedIncDir = direction;
        }
        inc = 0;
    }
    if (mSpeedDelay == -1) {
        if (inc != 0) {
            int direction = inc > 0 ? 1 : -1;
            // the first step after a direction change is ignored
            if (mSpeedIncDir == direction) mSpeedAmount += 0.001 * inc * inc * inc;
            mSpeedIncDir = direction;
        }
    } else {
        if (mNow > mSpeedDelay) mSpeedDelay = -1;
    }
    mSpeedAmount = ClampTo(mSpeedAmount, 0.0, 1.0);
    if (ClickedSpeed() == 1) {
        mSpeedDelay = mNow + mEncoderDelayTime;
        mSpeedAmount = mSpeedAmount > 0.62 && mSpeedAmount < 0.63 ? .375 : .625;
    }
    mControlhandler->SetValue("speed", mSpeedAmount);
}

// As set_alt_pitch_amount.
void UserInterface::SetAltSpeedAmount() {
    mAltSpeedAmount = mControlhandler->GetAltStaticVal("speed_alt").value_or(0);
    int inc = GetDelta("speed");
    mAltSpeedAmount += 0.002 * inc;
    if (mSpeedClick.State()) inc = 0;
    if (mSpeedDelay == -1) {
        if (inc != 0) {
            int direction = inc > 0 ? 1 : -1;
            if (mSpeedIncDir == direction) mAltSpeedAmount += 0.001 * inc * inc * inc;
            mSpeedIncDir = direction;
        }
    } else if (mNow > mSpeedDelay) {
        mSpeedDelay = -1;
    }
    ClickedSpeed();
    mControlhandler->SetAltValue("speed_alt", ClampTo(mAltSpeedAmount, 0.0, 1.0));
}

// The button combination held: speed sets the input level (a click: 0 dB,
// held 1.5 s: the instrument selector), pitch puts every alt value back.
void UserInterface::UpdateButtonCombo(ControlMode aMode) {
    if (mSpeedClick.RisingEdge()) {
        mTimePressedSpeed = mNow;
        mSpeedTurnedHeld = false;
        mIgnoreNextSpeedClick = true;
    }
    // Turned: the input level, one step per reading however fast. Not while
    // pressed: a pressed encoder often moves a step by itself.
    int inc = GetDelta("speed");
    if (inc != 0 && !mSpeedClick.State())
        mControlhandler->SetInputLevel(mControlhandler->mInTicks + (inc > 0 ? 1 : -1));
    if (mSpeedClick.State() && !mSpeedTurnedHeld && mNow - mTimePressedSpeed > 1500) {
        mSpeedTurnedHeld = true;
        mControlhandler->EnterInstrSelMode();
        return;
    }
    if (mSpeedClick.FallingEdge() && mIgnoreNextSpeedClick) {
        mIgnoreNextSpeedClick = false;
        if (!mSpeedTurnedHeld) mControlhandler->SetInputLevel(kInputLevel0Db);
    }
    // The click, also when it ends after the combination, is not the mode's.
    if (mPitchClick.RisingEdge()) {
        mIgnoreNextPitchClick = true;
        mRestoreDefaultsFlag = true;
        mControlhandler->RestoreAltToDefault();
    }
    if (mPitchClick.FallingEdge()) mIgnoreNextPitchClick = false;
    if (!mDrawLeds) return;
    ShowInputLevel();
    if (!((IsEngineMode(aMode) || aMode == ControlMode::Secondary) && mControlhandler->IsRaw("pitch")))
        SetPitchLeds(aMode);
}

// Green at 0 dB, else brighter on the side away from the middle.
void UserInterface::ShowInputLevel() {
    double level = mControlhandler->mInTicks / kInputLevelMax;
    double posBright = std::max(0.0, (level - 0.5) * 2.0);
    double negBright = std::max(0.0, ((1.0 - level) - 0.5) * 2.0);
    nebio::Color tempc = mControlhandler->mInTicks == kInputLevel0Db ? nebio::Color{0, 4095, 0}
                                                                     : nebio::Color{3037, 200, 3825};
    SetRgb("speed_neg", tempc.Red(), tempc.Green(), tempc.Blue(), negBright);
    SetRgb("speed_pos", tempc.Red(), tempc.Green(), tempc.Blue(), posBright);
}

EncoderPages *UserInterface::PagedEncoder(const std::string &aName, ControlMode aMode) {
    // Normal: a Csound instrument's pages.
    if (!IsEngineMode(aMode) && aMode != ControlMode::Normal) return nullptr;
    auto *enc = Encoders();
    return enc ? enc->GetEncoderPages(aName) : nullptr;
}

// Turns like SetPitchAmount; a click shows the next page.
void UserInterface::UpdatePagedEncoder(const std::string &aName) {
    auto &enc = *Encoders();
    int inc = GetDelta(aName);
    bool pressed;
    long long since;
    int clicked;
    if (aName == "speed") {
        pressed = mSpeedClick.State();
        since = mTimePressedSpeed;
        clicked = ClickedSpeed();
    } else {
        pressed = mPitchClick.State();
        since = mTimePressedPitch;
        clicked = ClickedPitch();
    }
    if (enc.CvAssignActive()) {
        if (inc != 0) enc.SetCvOn(aName, inc > 0);
        if (clicked == 1) enc.NextPage(aName);
        return;
    }
    if (inc != 0 && !pressed) {
        int direction = inc > 0 ? 1 : -1;
        if (mPageIncDir[aName] == direction) enc.PageStep(aName, static_cast<double>(inc) * inc * inc);
        mPageIncDir[aName] = direction;
    } else if (inc != 0 && mNow >= mPageJumpDelay[aName]) {
        int direction = inc > 0 ? 1 : -1;
        if (mPageIncDir[aName] == direction) {
            enc.PageJump(aName, static_cast<double>(inc) * inc * inc);
            mPageJumpDelay[aName] = mNow + kPageJumpDelayMs;
            if (aName == "speed") {
                mIgnoreNextSpeedClick = true;
                mSpeedTurnedHeld = true;
            } else {
                mIgnoreNextPitchClick = true;
            }
        }
        mPageIncDir[aName] = direction;
    }
    if (clicked == 1 && mNow - since < 1000) enc.NextPage(aName);
}

// The value as pitch shows it; the dark LED pulses in the page colour.
void UserInterface::DrawPageLeds(const std::string &aName, EncoderPages &aPages) {
    auto &enc = *Encoders();
    long long index = static_cast<long long>(aPages.mCurrent);
    if (enc.CvAssignActive()) {
        // White: the CV goes to the page shown. Dark (page colour pulsing): not.
        Colour colour{0, 0, 0};
        double bright = 0.0;
        if (aPages.CandidateShown()) {
            colour = {4095, 4095, 4095};
            bright = kChooseBright;
        } else if (aPages.Marked(index)) {
            colour = aPages.PageColour(index);
            bright = Pulse(mNow);
        }
        SetRgb(aName + "_neg", colour[0], colour[1], colour[2], bright);
        SetRgb(aName + "_pos", colour[0], colour[1], colour[2], bright);
        return;
    }
    double value = aPages.WithCv(aPages.CurrentPage(), enc.EncoderCv(aName));
    auto [negColor, negBright, posColor, posBright] = PitchLeds(RoundDecimals<4>(value));
    if (aPages.Marked(index)) {
        Colour c = aPages.PageColour(index);
        nebio::Color page{static_cast<double>(c[0]), static_cast<double>(c[1]), static_cast<double>(c[2])};
        double dim = Pulse(mNow);
        if (negBright == 0.0) {
            negColor = page;
            negBright = dim;
        }
        if (posBright == 0.0) {
            posColor = page;
            posBright = dim;
        }
    }
    SetRgb(aName + "_neg", negColor.Red(), negColor.Green(), negColor.Blue(), negBright);
    SetRgb(aName + "_pos", posColor.Red(), posColor.Green(), posColor.Blue(), posBright);
}

void UserInterface::SetSpeedLeds(ControlMode aMode) {
    if (auto *pages = PagedEncoder("speed", aMode)) {
        DrawPageLeds("speed", *pages);
    } else if (IsEngineMode(aMode)) {
        auto speed = Encoders()->PlaybackSpeed();
        if (!speed) {
            SetRgb("speed_neg", 0, 0, 0, 0.0);
            SetRgb("speed_pos", 0, 0, 0, 0.0);
        } else {
            auto [colorNeg, negBright, colorPos, posBright] = SpeedFactorLeds(*speed);
            SetRgb("speed_neg", colorNeg.Red(), colorNeg.Green(), colorNeg.Blue(), negBright);
            SetRgb("speed_pos", colorPos.Red(), colorPos.Green(), colorPos.Blue(), posBright);
        }
    } else if (aMode == ControlMode::Normal) {
        nebio::Color red{4095, 0, 0};  // octave 0 / record
        double speedAmt = mControlhandler->Channel("speed").mCurVal;
        double translatedSpeed = speedAmt * 8.0 - 4.0;
        auto [colorNeg, negBright, colorPos, posBright] = SpeedFactorLeds(translatedSpeed);
        if (mCurrentInstr == "a_granularlooper") {
            if (mControlhandler->Channel("record").mCurVal == 1 && mControlhandler->AltChannel("record_alt").mCurVal == 0) {
                colorNeg = red;
                colorPos = red;
                negBright = 1.0;
                posBright = 1.0;
            }
        }
        SetRgb("speed_neg", colorNeg.Red(), colorNeg.Green(), colorNeg.Blue(), negBright);
        SetRgb("speed_pos", colorPos.Red(), colorPos.Green(), colorPos.Blue(), posBright);
    } else if (aMode == ControlMode::Secondary) {
        // As pitch_alt shows it, in the speed's own colour.
        double amt = RoundDecimals<3>(mControlhandler->GetAltValue("speed_alt"));
        double posBright = ClampTo((amt - 0.5) * 2.0, 0.0, 1.0);
        double negBright = ClampTo(((1.0 - amt) - 0.5) * 2.0, 0.0, 1.0);
        nebio::Color tempc{3037, 200, 3825};
        SetRgb("speed_neg", tempc.Red(), tempc.Green(), tempc.Blue(), negBright);
        SetRgb("speed_pos", tempc.Red(), tempc.Green(), tempc.Blue(), posBright);
    } else if (aMode == ControlMode::InstrSelector) {
        nebio::Color tempc{0, 4095, 0};
        std::string bank = mControlhandler->GetInstrSelBank();
        if (bank == "instr") {
            SetRgb("speed_neg", tempc.Red(), tempc.Green(), tempc.Blue(), 1.0);
            SetRgb("speed_pos", tempc.Red(), tempc.Green(), tempc.Blue(), 1.0);
        } else if (bank == "supercollider") {
            SetRgb("speed_neg", tempc.Red(), tempc.Green(), tempc.Blue(), 1.0);
            SetRgb("speed_pos", tempc.Red(), tempc.Green(), tempc.Blue(), 0.0);
        } else if (bank == "puredata") {
            SetRgb("speed_neg", tempc.Red(), tempc.Green(), tempc.Blue(), 0.0);
            SetRgb("speed_pos", tempc.Red(), tempc.Green(), tempc.Blue(), 1.0);
        } else if (bank == "programs") {
            SetRgb("speed_neg", 0, 0, 0, 0.0);
            SetRgb("speed_pos", 0, 0, 0, 0.0);
        } else if (bank == "configsettings") {
            tempc = {4095, 1200, 0};  // orange: not an instrument page
            SetRgb("speed_neg", tempc.Red(), tempc.Green(), tempc.Blue(), 1.0);
            SetRgb("speed_pos", tempc.Red(), tempc.Green(), tempc.Blue(), 1.0);
        }
    }
}

void UserInterface::UpdateSpeed(ControlMode aMode) {
    if (aMode == ControlMode::Normal || IsEngineMode(aMode)) {
        if (mSpeedClick.RisingEdge()) {
            mTimePressedSpeed = mNow;
            mSpeedTurnedHeld = false;
        }
        if (PagedEncoder("speed", aMode))
            UpdatePagedEncoder("speed");
        else if (!mControlhandler->IsRaw("speed"))
            SetSpeedAmount();
    } else if (aMode == ControlMode::Secondary) {
        SetAltSpeedAmount();
    } else if (aMode == ControlMode::InstrSelector) {
        // Set the bank
        std::string curBank = mControlhandler->GetInstrSelBank();
        int inc = GetDelta("speed");
        const int thresh = 8;
        mBankShiftCounter += inc;
        if (mBankShiftCounter > thresh)
            mBankShiftCounter = thresh;
        else if (mBankShiftCounter < -1 * thresh)
            mBankShiftCounter = -1 * thresh;
        if (mBankShiftCounter >= thresh || mBankShiftCounter <= -1 * thresh) {
            // Left goes back through the banks, right forward.
            long long dir = mBankShiftCounter > 0 ? 1 : -1;
            mBankShiftCounter = 0;
            long long n = static_cast<long long>(kBanks.size());
            auto at = std::find(kBanks.begin(), kBanks.end(), curBank);
            long long start = at == kBanks.end() ? 0 : at - kBanks.begin();
            for (long long step = 1; step < n; ++step) {
                const std::string &bank = kBanks[static_cast<size_t>((start + dir * step + n) % n)];
                FileList &fHandle = BankHandle(bank);
                if (fHandle.NumFiles() > 0) {
                    SetInstrSelBank(bank, fHandle);
                    break;
                }
            }
        }
        if (ClickedSpeed() == 1) {
            NLOG(mLog, DEBUG, "Clicked Speed from Instr Sel");
            if (mControlhandler->GetInstrSelIdx() < InstrSelHandle().NumFiles()) {
                if (mControlhandler->GetInstrSelBank() == "configsettings") {
                    long long idx = mControlhandler->GetInstrSelIdx();
                    auto uiMode = mScriptFhandle->UiMode(idx);
                    auto &cs = TheConfigSettings();
                    if (uiMode == "wifi") {
                        cs.SetWifiOn(!cs.WifiOn());
                        mScriptFhandle->Refresh();
                        mControlhandler->EnterNormalMode();
                    } else if (uiMode == "web_server") {
                        cs.SetWebServer(!cs.WebServer());
                        mScriptFhandle->Refresh();
                        mControlhandler->EnterNormalMode();
                    } else if (uiMode == "no_pwm") {
                        cs.SetNoPwm(!cs.NoPwm());
                        ApplyLeds();
                        mScriptFhandle->Refresh();
                        mControlhandler->EnterNormalMode();
                    } else if (uiMode == "led_stagger") {
                        cs.SetLedStagger(!cs.LedStagger());
                        ApplyLeds();
                        mScriptFhandle->Refresh();
                        mControlhandler->EnterNormalMode();
                    } else if (uiMode == "services_quiet") {
                        cs.SetServicesQuiet(!cs.ServicesQuiet());
                        mScriptFhandle->Refresh();
                        mControlhandler->EnterNormalMode();
                    } else if (uiMode == "gate_interrupts") {
                        cs.SetGateInterrupts(!cs.GateInterrupts());
                        ApplyGates();
                        mScriptFhandle->Refresh();
                        mControlhandler->EnterNormalMode();
                    } else if (uiMode == "nebio_fast_gpio") {
                        cs.SetNebioFastGpio(!cs.NebioFastGpio());
                        ApplyFastGpio();
                        mScriptFhandle->Refresh();
                        mControlhandler->EnterNormalMode();
                    } else if (uiMode == "led_dim") {
                        mLedDimMode = true;
                    } else if (uiMode == "power_regulator") {
                        mPowerSelectMode = true;
                        auto it = std::find(kPowerOrder.begin(), kPowerOrder.end(), cs.PowerRegulator());
                        mPowerSelect = it == kPowerOrder.end() ? 0 : static_cast<int>(it - kPowerOrder.begin());
                        mPowerSelectAcc = 0;
                    } else if (uiMode == "restart_nebulae") {
                        RestartNebulae("the configsettings page");
                    } else {
                        mScriptFhandle->Run(idx);
                        mControlhandler->EnterNormalMode();
                    }
                } else {
                    mReloadFlag = true;
                }
            }
        }
    }
    if (mDrawLeds && !(IsEngineMode(aMode) && mControlhandler->IsRaw("speed"))) SetSpeedLeds(aMode);
}

void UserInterface::UpdateLedDim() {
    int inc = GetDelta("speed");
    if (inc != 0) {
        mLedDim = ClampTo(RoundDecimals<2>(mLedDim + kLedDimStep * inc), 0.0, 1.0);
        nebio::LedSetDim(mLedDim);
    }
    if (mDrawLeds) {
        for (const char *name : {"speed_pos", "speed_neg", "pitch_pos", "pitch_neg"}) SetRgb(name, 4095, 4095, 4095, 1.0);
        for (const char *name : {"record", "next", "source", "reset", "freeze"}) SetButtonLed(name, 1.0);
    }
    if (ClickedSpeed() == 1 || ClickedPitch() == 1) {
        mLedDimMode = false;
        TheConfigSettings().SetLedDim(mLedDim);
        ClearAllLeDs();
        mLedDrawTime = -kLedDrawMs;
        mControlhandler->EnterNormalMode();
    }
}

void UserInterface::ApplyLeds() {
    nebio::LedSetNoPwm(TheConfigSettings().NoPwm());
    nebio::LedSetStagger(TheConfigSettings().LedStagger());
}

void UserInterface::ApplyGates() {
    nebio::SetGateInterrupts(TheConfigSettings().GateInterrupts(), TheConfigSettings().GateHoldoffMs());
}

void UserInterface::ApplyFastGpio() {
    bool on = nebio::SetFastGpio(TheConfigSettings().NebioFastGpio());
    if (TheConfigSettings().NebioFastGpio() && !on) NLOG(mLog, WARNING, "nebio fast GPIO refused (self-check), using libgpiod");
}

void UserInterface::ApplyWebRequest() {
    config::Request request = config::TakeRequest();
    if (request.empty()) return;
    std::string text;
    for (auto &[k, v] : request) text += (text.empty() ? "" : ", ") + k + ": " + v;
    NLOG(mLog, INFO, "Config from the web page: {%s}", text.c_str());
    auto has = [&](const std::string &aKey) { return request.count(aKey) > 0; };
    auto on = [&](const std::string &aKey) { return request.at(aKey) == "on"; };
    auto rate = [&](const std::string &aKey) { return has(aKey) ? ParseInt(request.at(aKey)) : std::nullopt; };
    auto &cs = TheConfigSettings();
    config::Request before = cs.Values();
    if (has("led_dim")) {
        mLedDim = *ParseDouble(request.at("led_dim"));
        nebio::LedSetDim(mLedDim);
        cs.SetLedDim(mLedDim);
    }
    if (has("no_pwm")) cs.SetNoPwm(on("no_pwm"));
    if (has("led_stagger")) cs.SetLedStagger(on("led_stagger"));
    ApplyLeds();
    if (has("services_quiet")) cs.SetServicesQuiet(on("services_quiet"));
    if (std::any_of(config::kNebioRates.begin(), config::kNebioRates.end(), has)) {
        auto [scan, digital, adc] = cs.SetNebioRates(rate("nebio_scan_hz"), rate("nebio_digital_hz"), rate("nebio_adc_hz"));
        nebio::SetInputRates(scan, digital, adc);
    }
    if (has("gate_interrupts") || has("gate_holdoff_ms")) {
        if (has("gate_interrupts")) cs.SetGateInterrupts(on("gate_interrupts"));
        if (has("gate_holdoff_ms")) cs.SetGateHoldoffMs(*ParseDouble(request.at("gate_holdoff_ms")));
        ApplyGates();
    }
    if (has("nebio_fast_gpio")) {
        cs.SetNebioFastGpio(on("nebio_fast_gpio"));
        ApplyFastGpio();
    }
    if (has("power_regulator")) cs.SetPowerRegulator(request.at("power_regulator"));
    // Last: off cuts the page's own connection.
    if (has("web_server")) cs.SetWebServer(on("web_server"));
    if (has("wifi")) cs.SetWifiOn(on("wifi"));
    if (has("buffer_16bit")) cs.SetBuffer16Bit(on("buffer_16bit"));
    if (has("run_as_jack")) cs.SetRunAsJack(on("run_as_jack"));
    if (std::any_of(live::kKeys.begin(), live::kKeys.end(), has)) cs.SetLive(live::Read(request, cs.Live()));
    if (has("button_combo")) cs.SetButtonCombo(request.at("button_combo"));
    if (has("selector_combo")) cs.SetSelectorCombo(request.at("selector_combo"));
    if (mScriptFhandle) mScriptFhandle->Refresh();
    auto [effect, why] = cs.ActionSince(before);
    if (effect == config::Effect::RebootPi) {
        NLOG(mLog, INFO, "%s: restarting the Pi", why.c_str());
        mControlhandler->SaveInstrument();
        if (mBeforeRestart) mBeforeRestart();
        ui::gPopen({"systemctl", "reboot"});
    } else if (has("restart") && request.at("restart") == "nebulae") {
        RestartNebulae("the web page");
    } else if (effect == config::Effect::RestartNebulae) {
        RestartNebulae(why);
    }
}

// For a jammed instrument: it comes back after the restart (bootinstr.txt).
void UserInterface::RestartNebulae(const std::string &aSource) {
    NLOG(mLog, INFO, "Restart from %s: saving the instrument, restarting Nebulae", aSource.c_str());
    mControlhandler->SaveInstrument();
    if (mBeforeRestart) mBeforeRestart();
    // --no-block: systemctl is in Nebulae's own cgroup and is stopped with it.
    ui::gPopen({"systemctl", "--no-block", "restart", "nebulae.service"});
}

// Speed click sets it, pitch click cancels.
void UserInterface::UpdatePowerSelect() {
    mPowerSelectAcc += GetDelta("speed");
    if (mPowerSelectAcc >= kPowerSteps) {
        mPowerSelect = std::min(static_cast<int>(kPowerOrder.size()) - 1, mPowerSelect + 1);
        mPowerSelectAcc = 0;
    } else if (mPowerSelectAcc <= -kPowerSteps) {
        mPowerSelect = std::max(0, mPowerSelect - 1);
        mPowerSelectAcc = 0;
    }
    const std::string &level = kPowerOrder[static_cast<size_t>(mPowerSelect)];
    if (mDrawLeds) {
        auto c = PowerLevelColour(level);
        for (const char *name : {"speed_pos", "speed_neg"}) SetRgb(name, c.r, c.g, c.b, c.bright);
        for (const char *name : {"pitch_pos", "pitch_neg"}) SetRgb(name, 4095, 4095, 4095, 0.0);
        for (const char *name : {"record", "next", "source", "reset", "freeze"}) SetButtonLed(name, 0.0);
    }
    bool setIt = ClickedSpeed() == 1;
    if (setIt || ClickedPitch() == 1) {
        mPowerSelectMode = false;
        bool restart = setIt && TheConfigSettings().SetPowerRegulator(level);
        ClearAllLeDs();
        mLedDrawTime = -kLedDrawMs;
        mControlhandler->EnterNormalMode();
        if (restart) {
            NLOG(mLog, INFO, "Power regulator %s: restarting the Pi (nohlt)", level.c_str());
            mControlhandler->SaveInstrument();
            ui::gPopen({"systemctl", "reboot"});
        }
    }
}

// Each bank gets back the slot it had when it was left.
void UserInterface::SetInstrSelBank(const std::string &aBank, FileList &aFHandle) {
    long long numfiles = aFHandle.NumFiles();
    long long idx = mControlhandler->GetInstrSelIdx();
    long long offset = mControlhandler->GetInstrSelOffset();
    mInstrSelSaved[mControlhandler->GetInstrSelBank()] = {idx, offset};
    auto saved = mInstrSelSaved.find(aBank);
    if (saved != mInstrSelSaved.end()) std::tie(idx, offset) = saved->second;
    if (idx >= numfiles) {
        idx = 0;
        offset = 0;
    }
    if (&aFHandle == mScriptFhandle.get()) {
        long long lastPage = std::max(0LL, FloorDiv(numfiles - 1, kConfigPageSize));
        offset = std::min(FloorDiv(offset, kConfigPageSize), lastPage) * kConfigPageSize;
        mConfigPageAcc = 0;
    } else {
        offset = std::min(offset, std::max(0LL, numfiles - 5));
    }
    mControlhandler->SetInstrSelBank(aBank);
    mControlhandler->SetInstrSelNumFiles(numfiles);
    mControlhandler->SetInstrSelIdx(idx);
    mControlhandler->SetInstrSelOffset(offset);
}

void UserInterface::SetPitchAmount() {
    mPitchAmount = mControlhandler->GetStaticVal("pitch").value_or(0);
    int inc = GetDelta("pitch");
    double incSize = 0.001;
    if (mPitchClick.State()) incSize = 0.2;
    if (mPitchDelay == -1) {
        if (inc > 0) {
            if (mPitchIncDir == 1) {
                if (incSize == 0.2) {
                    mIgnoreNextPitchClick = true;
                    mPitchDelay = mNow + 125;
                }
                mPitchAmount += incSize * inc * inc * inc;
                mPitchIncDir = 1;
            } else {
                mPitchIncDir = 1;
            }
        } else if (inc < 0) {
            if (mPitchIncDir == -1) {
                if (incSize == 0.2) {
                    mIgnoreNextPitchClick = true;
                    mPitchDelay = mNow + 125;
                }
                mPitchAmount -= incSize * (-1 * inc) * (-1 * inc) * (-1 * inc);
                mPitchIncDir = -1;
            } else {
                mPitchIncDir = -1;
            }
        }
    } else {
        if (mNow > mPitchDelay) mPitchDelay = -1;
    }
    mPitchAmount = ClampTo(mPitchAmount, 0.0, 1.0);
    if (ClickedPitch() == 1) {
        mPitchDelay = mNow + mEncoderDelayTime;
        mPitchAmount = 0.60;
    }
    mControlhandler->SetValue("pitch", mPitchAmount);
}

void UserInterface::SetAltPitchAmount() {
    mAltPitchAmount = mControlhandler->GetAltStaticVal("pitch_alt").value_or(0);
    int inc = GetDelta("pitch");
    if (inc > 0)
        mAltPitchAmount += 0.002 * inc;
    else if (inc < 0)
        mAltPitchAmount -= 0.002 * (-1 * inc);
    if (mPitchClick.State()) inc = 0;
    if (mPitchDelay == -1) {
        if (inc > 0) {
            if (mPitchIncDir == 1) mAltPitchAmount += 0.001 * inc * inc * inc;
            mPitchIncDir = 1;
        } else if (inc < 0) {
            if (mPitchIncDir == -1)
                mAltPitchAmount -= 0.001 * (-1 * inc) * (-1 * inc) * (-1 * inc);
            mPitchIncDir = -1;
        }
    } else {
        if (mNow > mPitchDelay) mPitchDelay = -1;
    }
    if (mAltPitchAmount > 1.0 || mAltPitchAmount < 0) {
        mPitchBlinkAnimFlag = true;
        mPitchBlinkTimer = mNow;
        mAltPitchAmount = mAltPitchAmount > 1.0 ? 1.0 : 0.0;
    }
    mControlhandler->SetAltValue("pitch_alt", mAltPitchAmount);
}

void UserInterface::SetPitchLeds(ControlMode aMode) {
    if (auto *pages = PagedEncoder("pitch", aMode)) {
        DrawPageLeds("pitch", *pages);
        return;
    }
    nebio::Color purple{511, 0, 4095};  // octave 5 (5V)
    if (aMode == ControlMode::Normal || IsEngineMode(aMode)) {
        auto [negColor, negBright, posColor, posBright] = PitchLeds(RoundDecimals<4>(mControlhandler->GetValue("pitch")));
        SetRgb("pitch_neg", negColor.Red(), negColor.Green(), negColor.Blue(), negBright);
        SetRgb("pitch_pos", posColor.Red(), posColor.Green(), posColor.Blue(), posBright);
    } else if (aMode == ControlMode::Secondary) {
        nebio::Color tempc = purple;
        double amt = RoundDecimals<3>(mControlhandler->GetAltValue("pitch_alt"));
        double posBright = (amt - 0.5) * 2.0;
        double negBright = ((1.0 - amt) - 0.5) * 2.0;
        if (posBright < 0.0)
            posBright = 0.0;
        else if (posBright > 1.0)
            posBright = 1.0;
        if (negBright < 0.0)
            negBright = 0.0;
        else if (negBright > 1.0)
            negBright = 1.0;
        bool blinkOn = (mNow & 150) > 75;
        if (amt < 0.001 && mPitchBlinkAnimFlag) {
            if (blinkOn) {
                negBright = 1.0;
            } else {
                negBright = 0.0;
                if (mNow - mPitchBlinkTimer > 450) mPitchBlinkAnimFlag = false;
            }
        }
        if (amt > 0.99 && mPitchBlinkAnimFlag) {
            if (blinkOn) {
                posBright = 1.0;
            } else {
                posBright = 0.0;
                if (mNow - mPitchBlinkTimer > 450) mPitchBlinkAnimFlag = false;
            }
        }
        SetRgb("pitch_neg", tempc.Red(), tempc.Green(), tempc.Blue(), negBright);
        SetRgb("pitch_pos", tempc.Red(), tempc.Green(), tempc.Blue(), posBright);
    } else if (aMode == ControlMode::InstrSelector) {
        if (&InstrSelHandle() == mScriptFhandle.get()) {
            long long page = FloorDiv(mControlhandler->GetInstrSelOffset(), kConfigPageSize);
            const Colour &c = kConfigPageColors[FloorMod(FloorDiv(page, 2), kConfigPageColorCount)];
            bool first = FloorMod(page, 2) == 0;
            SetRgb("pitch_pos", c[0], c[1], c[2], first ? 1.0 : 0.0);
            SetRgb("pitch_neg", c[0], c[1], c[2], first ? 0.0 : 1.0);
            return;
        }
        nebio::Color tempc{0, 4095, 0};
        SetRgb("pitch_neg", tempc.Red(), tempc.Green(), tempc.Blue(), 1.0);
        SetRgb("pitch_pos", tempc.Red(), tempc.Green(), tempc.Blue(), 1.0);
    }
}

// A playback speed as the granular looper shows it: right LED forward, left
// backward; white 1/8, orange 1/4, yellow 1/2, blue 1, green 2, lilac 4,
// full on those speeds, blended between them.
std::tuple<nebio::Color, double, nebio::Color, double> UserInterface::SpeedFactorLeds(double aTranslatedSpeed) {
    nebio::Color white{4095, 4095, 4095};
    nebio::Color orange{4095, 1100, 0};  // octave 1 (1V)
    nebio::Color yellow{4095, 3395, 0};  // octave 2 (2V)
    nebio::Color blue{0, 0, 4095};       // octave 3 (3V original pitch)
    nebio::Color green{0, 4095, 0};      // octave 4 (4V)
    // #6A3E98 at full brightness: the brightness is set apart.
    nebio::Color lilac{2856, 1670, 4095};  // octave 5 (5V)
    const nebio::Color colororder[6] = {white, orange, yellow, blue, green, lilac};
    const double factors[6] = {0.125, 0.25, 0.5, 1.0, 2.0, 4.0};
    nebio::Color colorPos = white, colorNeg = white;
    double speedPosBright, speedNegBright;
    if (aTranslatedSpeed > 0) {
        speedPosBright = 1.0;
        speedNegBright = 0.0;
    } else {
        speedPosBright = 0.0;
        speedNegBright = 1.0;
    }
    speedPosBright *= 0.33;
    speedNegBright *= 0.33;
    int highestFactor = 0;
    double absSpeed = std::fabs(aTranslatedSpeed);
    if (absSpeed < factors[0])
        highestFactor = 0;
    else if (absSpeed < factors[1])
        highestFactor = 1;
    else if (absSpeed < factors[2])
        highestFactor = 2;
    else if (absSpeed < factors[3])
        highestFactor = 3;
    else if (absSpeed < factors[4])
        highestFactor = 4;
    else if (absSpeed < factors[5])
        highestFactor = 5;

    if (highestFactor < 1) {
        double scalar = absSpeed / factors[0];
        colorPos = colororder[0];
        colorNeg = colororder[0];
        if (aTranslatedSpeed < 0)
            speedNegBright = scalar * 0.33;
        else
            speedPosBright = scalar * 0.33;
    } else {
        double scalarRange = factors[highestFactor] / 2.0;
        double scalar = (absSpeed - factors[highestFactor - 1]) / scalarRange;
        nebio::Color newcolor = BlendColor(colororder[highestFactor - 1], colororder[highestFactor], scalar);
        colorPos = newcolor;
        colorNeg = newcolor;
    }
    for (int idx = 0; idx < 6; ++idx) {
        double factor = factors[idx];
        if (std::fabs(aTranslatedSpeed) > factor - 0.0075 && std::fabs(aTranslatedSpeed) < factor + 0.0075) {
            if (aTranslatedSpeed > 0) {
                colorPos = colororder[idx];
                speedPosBright = 1.0;
            } else {
                colorNeg = colororder[idx];
                speedNegBright = 1.0;
            }
        }
    }
    if (aTranslatedSpeed == 0) {
        speedPosBright = 0;
        speedNegBright = 0;
    }
    if (speedPosBright < 0) speedPosBright = 0;
    if (speedNegBright < 0) speedNegBright = 0;
    return {colorNeg, speedNegBright, colorPos, speedPosBright};
}

// Pitch input 0-1.0 neg | 1.0-4.0 pos.
std::tuple<nebio::Color, double, nebio::Color, double> UserInterface::PitchLeds(double aPitchAmt) {
    nebio::Color white{4095, 4095, 4095};
    nebio::Color orange{4095, 1100, 0};  // octave 1 (1V)
    nebio::Color yellow{4095, 3395, 0};  // octave 2 (2V)
    nebio::Color blue{0, 0, 4095};       // octave 3 (3V original pitch)
    nebio::Color green{0, 4095, 0};      // octave 4 (4V)
    nebio::Color purple{511, 0, 4095};   // octave 5 (5V)
    const nebio::Color colororder[6] = {white, orange, yellow, blue, green, purple};
    const double octaves[6] = {0.0, 0.2, 0.4, 0.6, 0.8, 1.0};
    const double originalPitch = 0.6;
    const double tolerance = 0.001;
    nebio::Color negColor = white, posColor = white;
    double pitchNegBright = 0.0, pitchPosBright = 0.0;
    if (aPitchAmt > originalPitch + tolerance) {
        // blending upward
        if (aPitchAmt > octaves[5]) {
            double scalar = (aPitchAmt - octaves[5]) * 5.00;
            posColor = BlendColor(colororder[5], colororder[0], scalar);
        } else if (aPitchAmt > octaves[4]) {
            double scalar = (aPitchAmt - octaves[4]) * 5.00;  // green to purple
            posColor = BlendColor(colororder[4], colororder[5], scalar);
        } else {
            double scalar = (aPitchAmt - octaves[3]) * 5.00;
            posColor = BlendColor(colororder[3], colororder[4], scalar);
        }
        negColor = white;
        pitchPosBright = 0.33;
        pitchNegBright = 0.0;
    } else if (aPitchAmt < originalPitch - tolerance) {
        if (aPitchAmt < octaves[1]) {
            double scalar = (aPitchAmt - octaves[0]) * 5.0;
            negColor = BlendColor(colororder[0], colororder[1], scalar);
        } else if (aPitchAmt < octaves[2]) {
            double scalar = (aPitchAmt - octaves[1]) * 5.0;
            negColor = BlendColor(colororder[1], colororder[2], scalar);
        } else if (aPitchAmt < octaves[3]) {
            double scalar = (aPitchAmt - octaves[2]) * 5.0;
            negColor = BlendColor(colororder[2], colororder[3], scalar);
        }
        posColor = white;
        pitchPosBright = 0.0;
        pitchNegBright = 0.33;
    }
    for (int idx = 0; idx < 6; ++idx) {
        double octave = octaves[idx];
        if (aPitchAmt >= octave - tolerance && aPitchAmt <= octave + tolerance) {
            if (octave < 0.6) {
                pitchNegBright = 1.0;
                negColor = colororder[idx];
            } else if (octave > 0.6) {
                pitchPosBright = 1.0;
                posColor = colororder[idx];
            } else {
                pitchPosBright = 1.0;
                pitchNegBright = 1.0;
                posColor = colororder[idx];
                negColor = colororder[idx];
            }
        }
    }
    return {negColor, pitchNegBright, posColor, pitchPosBright};
}

void UserInterface::TurnConfigPage() {
    long long pages = std::max(1LL, CeilDiv(mScriptFhandle->NumFiles(), kConfigPageSize));
    mConfigPageAcc += GetDelta("pitch");
    long long page = FloorDiv(mControlhandler->GetInstrSelOffset(), kConfigPageSize);
    // int(acc / steps): toward zero
    long long turned = static_cast<long long>(static_cast<double>(mConfigPageAcc) / kConfigPageSteps);
    mConfigPageAcc -= turned * kConfigPageSteps;
    page = std::min(std::max(page + turned, 0LL), pages - 1);
    if ((page == 0 && mConfigPageAcc < 0) || (page == pages - 1 && mConfigPageAcc > 0)) mConfigPageAcc = 0;
    mControlhandler->SetInstrSelOffset(page * kConfigPageSize);
}

void UserInterface::UpdatePitch(ControlMode aMode) {
    if (aMode == ControlMode::Normal || IsEngineMode(aMode)) {
        if (mPitchClick.RisingEdge()) mTimePressedPitch = mNow;
        if (PagedEncoder("pitch", aMode))
            UpdatePagedEncoder("pitch");
        else if (!mControlhandler->IsRaw("pitch"))
            SetPitchAmount();
    } else if (aMode == ControlMode::Secondary) {
        if (!mControlhandler->IsRaw("pitch")) SetAltPitchAmount();
    } else if (aMode == ControlMode::InstrSelector) {
        FileList &fHandle = InstrSelHandle();
        if (&fHandle == mScriptFhandle.get()) {
            TurnConfigPage();
        } else if (fHandle.NumFiles() <= 5) {
            // offset stays
        } else {
            long long offset = mControlhandler->GetInstrSelOffset();
            int inc = GetDelta("pitch");
            offset += inc;
            if (offset >= fHandle.NumFiles() - 5) offset = fHandle.NumFiles() - 5;
            if (offset < 0) offset = 0;
            mControlhandler->SetInstrSelOffset(offset);
        }
    }
    if (aMode == ControlMode::InstrSelector) {
        if (ClickedPitch()) mControlhandler->EnterNormalMode();
    }
    if (mDrawLeds && !((IsEngineMode(aMode) || aMode == ControlMode::Secondary) && mControlhandler->IsRaw("pitch")))
        SetPitchLeds(aMode);
}

void UserInterface::Cleanup() {
    mEncoderPitch.Stop();
    mEncoderSpeed.Stop();
    mLedDriver.Cleanup();
}

void UserInterface::SetAltNextLed(double aModeValue) {
    const double fadeInc = 0.009;
    if (aModeValue == 0) {
        mAltFileBright += fadeInc;
        if (mAltFileBright > 1.0) mAltFileBright = 0.0;
    } else if (aModeValue == 1) {
        mAltFileBright -= fadeInc;
        if (mAltFileBright < 0.0) mAltFileBright = 1.0;
    } else if (aModeValue == 2) {
        mAltFileCnt += fadeInc;
        if (mAltFileCnt > 0.2) {
            mAltFileCnt = 0.0;
            mAltFileBright = TheRandom().RandUnit();
        }
    }
    SetButtonLed("next", mAltFileBright);
}

FileList &UserInterface::BankHandle(const std::string &aBank) {
    if (aBank == "supercollider") return *mScFhandle;
    if (aBank == "puredata") return *mPuredataFhandle;
    if (aBank == "programs") return *mProgFhandle;
    if (aBank == "configsettings") return *mScriptFhandle;
    return *mInstrFhandle;
}

std::optional<std::string> UserInterface::GetNewInstr() {
    long long idx = mControlhandler->GetInstrSelIdx();
    std::string bank = mControlhandler->GetInstrSelBank();
    FileHandler *f = nullptr;
    if (bank == "instr")
        f = mInstrFhandle.get();
    else if (bank == "supercollider")
        f = mScFhandle.get();
    else if (bank == "puredata")
        f = mPuredataFhandle.get();
    else if (bank == "programs")
        f = mProgFhandle.get();
    if (!f || idx < 0 || idx >= f->NumFiles()) return std::nullopt;
    return f->GetFilename(idx);
}

void UserInterface::RefreshFileHandlers() {
    mInstrFhandle = std::make_unique<FileHandler>(InstrumentDir("instr"), std::vector<std::string>{".instr"});
    mScFhandle = std::make_unique<FileHandler>(InstrumentDir("supercollider"), std::vector<std::string>{".scd"});
    mPuredataFhandle = std::make_unique<FileHandler>(InstrumentDir("puredata"), std::vector<std::string>{".pd"});
    mProgFhandle = std::make_unique<FileHandler>(InstrumentDir("programs"), std::vector<std::string>{".prog"});
    if (mScriptFhandle) {
        mScriptFhandle->StopPolling();
        mScriptsShown = false;
    }
    mScriptFhandle = std::make_unique<ScriptHandler>();
}

void UserInterface::SetCurrentInstr(const std::string &aInstr) {
    RefreshFileHandlers();
    mCurrentInstr = aInstr;
    mControlhandler->SetCurrentInstr(aInstr);
    struct Bank {
        FileHandler *handle;
        const char *name;
    };
    const Bank banks[] = {{mInstrFhandle.get(), "instr"},
                          {mScFhandle.get(), "supercollider"},
                          {mPuredataFhandle.get(), "puredata"},
                          {mProgFhandle.get(), "programs"}};
    for (auto &b : banks) {
        long long tempidx = b.handle->GetIndex(aInstr);
        if (tempidx < 0) continue;
        // Only update if the instr is found.
        mControlhandler->SetInstrSelIdx(tempidx);
        mControlhandler->SetInstrSelOffset(tempidx < 5 ? 0 : tempidx - 4);
        mControlhandler->SetInstrSelBank(b.name);
        mControlhandler->SetInstrSelNumFiles(b.handle->NumFiles());
        break;
    }
}

nebio::Color UserInterface::BlendColor(const nebio::Color &aA, const nebio::Color &aB, double aAmount) const {
    double newred = (aA.Red() * (1.0 - aAmount)) + (aB.Red() * aAmount);
    double newgreen = (aA.Green() * (1.0 - aAmount)) + (aB.Green() * aAmount);
    double newblue = (aA.Blue() * (1.0 - aAmount)) + (aB.Blue() * aAmount);
    return {newred, newgreen, newblue};
}

}  // namespace neb

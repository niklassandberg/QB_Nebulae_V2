#include "ui.h"

#include "fastmath.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "configsettings.h"
#include "controlhandlerEncoders.h"
#include "nebconfig.h"

namespace neb {

const std::vector<std::string> kBanks = {"instr", "supercollider", "puredata", "programs", "configsettings"};
const std::vector<std::string> kEngineModes = {"supercollider", "programs", "puredata"};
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
long long NowMs() { return std::llround(TheClock().time() * 1000); }

void RunCommand(const std::vector<std::string> &aCommand) {
    std::string line;
    for (auto &a : aCommand) line += (line.empty() ? "" : " ") + a;
    std::system((line + " &").c_str());
}

}  // namespace

std::function<void(const std::vector<std::string> &)> ui::gPopen = RunCommand;

UserInterface::UserInterface(ControlHandler *aControlhandler) : controlhandler(aControlhandler) {
    encoderPitch.Start();  // start interrupt in a separate thread
    encoderSpeed.Start();
    now = NowMs();
    pitchBlinkTimer = now;
    speedAmount = controlhandler->GetStaticVal("speed").value_or(0);
    pitchAmount = controlhandler->GetStaticVal("pitch").value_or(0);
    RefreshFileHandlers();
    controlhandler->SetInstrSelNumFiles(InstrSelHandle().NumFiles());
    timePressedPitch = now;
    timePressedSpeed = now;
    ClearAllLeDs();
    ledDim = TheConfigSettings().LedDim();
    NLOG(mLog, INFO, "LED dim %.2f", ledDim);
    nebio::led_set_dim(ledDim);
    ApplyLeds();
}

EncoderControlHandler *UserInterface::Encoders() { return dynamic_cast<EncoderControlHandler *>(controlhandler); }

void UserInterface::Update() {
    now = NowMs();
    drawLeds = now - ledDrawTime >= kLedDrawMs;
    if (drawLeds) ledDrawTime = now;
    if (!reloadFlag) ledDriver.Update();
    pitchClick.Update();
    speedClick.Update();
    deltaP = encoderPitch.GetSteps();
    deltaS = encoderSpeed.GetSteps();
    mode = controlhandler->Mode();
    TrackInputClip();
    if (now - webRequestTime >= kWebRequestMs) {
        webRequestTime = now;
        ApplyWebRequest();
    }
    bool shown = mode == "instr selector" && !ledDimMode && !powerSelectMode &&
                 controlhandler->GetInstrSelBank() == "configsettings";
    if (shown != scriptsShown) {
        scriptsShown = shown;
        if (shown)
            scriptFhandle->StartPolling();
        else
            scriptFhandle->StopPolling();
    }
    if (ledDimMode) {
        UpdateLedDim();
        return;
    }
    if (powerSelectMode) {
        UpdatePowerSelect();
        return;
    }

    if (mode == "secondary controls") {
        if (restoreDefaultsFlag) {
            AnimateRestoration();
        } else if (controlhandler->GetEditFunctionFlag("reset")) {
            AnimateEditFunction("reset");
        } else {
            SetButtonLed("freeze", controlhandler->GetAltLedValue("freeze_alt"));
            SetButtonLed("source", controlhandler->GetAltLedValue("source_alt"));
            SetButtonLed("record", controlhandler->GetAltLedValue("record_alt"));
            SetButtonLed("reset", controlhandler->GetAltLedValue("reset_alt"));
            if (currentInstr == "a_granularlooper")
                SetAltNextLed(controlhandler->GetAltValue("file_alt"));
            else
                SetButtonLed("next", controlhandler->GetAltLedValue("file_alt"));
        }
    } else if (mode == "instr selector") {
        DisplayInstrSel();
    } else {
        if (restoreDefaultsFlag) {
            AnimateRestoration();
        } else {
            SetButtonLed("freeze", controlhandler->GetLedValue("freeze"));
            SetButtonLed("source", controlhandler->GetLedValue("source"));
            SetButtonLed("record", controlhandler->GetLedValue("record"));
            SetButtonLed("next", controlhandler->GetLedValue("file"));
        }
        if (controlhandler->GetEditFunctionFlag("reset")) {
            AnimateEditFunction("reset");
        } else if (controlhandler->GetEditFunctionFlag("record")) {
            AnimateEditFunction("record");
        } else if (controlhandler->GetEditFunctionFlag("source")) {
            AnimateEditFunction("source");
            long long tempidx = -1;
            const std::string &bank = controlhandler->currentBank;
            if (bank == "instr")
                tempidx = instrFhandle->GetIndex(controlhandler->currentInstr);
            else if (bank == "supercollider")
                tempidx = scFhandle->GetIndex(controlhandler->currentInstr);
            else if (bank == "puredata")
                tempidx = puredataFhandle->GetIndex(controlhandler->currentInstr);
            else if (bank == "programs")
                tempidx = progFhandle->GetIndex(controlhandler->currentInstr);
            if (tempidx < 0) {
                // Not in its bank (removed from the stick, or the factory fallback).
                NLOG(mLog, WARNING, "%s is not in the %s bank: not reloaded", controlhandler->currentInstr.c_str(),
                     bank.c_str());
                controlhandler->ClearEditFunctionFlag("source");
            } else {
                controlhandler->SetInstrSelIdx(tempidx);
                controlhandler->SetInstrSelBank(bank);
                reloadFlag = true;
            }
        } else if (controlhandler->writingBuffer) {
            AnimateBufferWrite();
        } else if (controlhandler->bufferFailure) {
            AnimateBufferFailure();
        } else if (!restoreDefaultsFlag) {
            if (currentInstr == "a_granularlooper") {
                if (controlhandler->SizeStatusComm().GetState() == 0) {
                    if (controlhandler->EolComm().GetState() > 0)
                        SetButtonLed("reset", 1.0);
                    else
                        SetButtonLed("reset", 0.0);
                } else {
                    SetButtonLed("reset", 1.0);
                }
            } else {
                SetButtonLed("reset", controlhandler->GetLedValue("reset") == 1 ? 1.0 : 0.0);
            }
        }
    }

    bool combo = controlhandler->ComboHeld() && mode != "instr selector";
    if (combo) {
        UpdateButtonCombo(mode);
    } else {
        UpdateSpeed(mode);
        UpdatePitch(mode);
    }
    // With the input level, behind the button combination.
    ShowInputClip(combo);
}

// Every update, so an old clip never shows on holding the combination.
// A new controlhandler only takes the count over.
void UserInterface::TrackInputClip() {
    int count = controlhandler->InputClipCount();
    if (clipHandler != controlhandler)
        clipHandler = controlhandler;
    else if (count != clipCount)
        clipTime = now;
    clipCount = count;
}

void UserInterface::ShowInputClip(bool aShow) {
    if (aShow && InputClipped()) {
        for (const char *name : {"speed_pos", "speed_neg", "pitch_pos", "pitch_neg"}) SetRgb(name, 4095, 0, 0, 1.0);
        clipShown = true;
    } else if (clipShown) {
        clipShown = false;
        ledDrawTime = -kLedDrawMs;
        // A rawencoder pitch is not redrawn under the combination.
        if (controlhandler->IsRaw("pitch")) {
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
    bool blinkOn = (now & 500) > 250;
    const double low_bright = 0.3;
    FileList &f_handle = InstrSelHandle();
    long long idx = controlhandler->GetInstrSelIdx();
    long long offset = controlhandler->GetInstrSelOffset();
    long long led = idx - offset;
    bool paged = &f_handle == scriptFhandle.get();
    if (paged) {
        for (long long i = 0; i < 5; ++i) {
            if (offset + i < f_handle.NumFiles()) {
                bool on = scriptFhandle->State(offset + i) == scripts::kOn;
                values[i] = on ? 1.0 : low_bright;
            }
        }
        if (led >= 0 && led <= 4 && !blinkOn) values[led] = 0.0;
    } else {
        for (long long i = 0; i < 5; ++i)
            if (i < f_handle.NumFiles()) values[i] = low_bright;
        if (led >= 0 && led <= 4) values[led] = 1;
    }
    if (offset > 0 && !paged) {
        double val;
        if (blinkOn)
            val = idx == offset ? 1.0 : 0.0;  // bright blink
        else
            val = idx < offset ? 1.0 : low_bright;
        values[0] = val;
    }
    if (offset + 5 < f_handle.NumFiles() && !paged) {
        double val;
        if (blinkOn)
            val = idx == offset + 4 ? 1.0 : 0.0;  // bright blink
        else
            val = idx > offset + 4 ? 1.0 : low_bright;
        values[4] = val;
    }
    SetButtonLed("record", values[0]);
    SetButtonLed("next", values[1]);
    SetButtonLed("source", values[2]);
    SetButtonLed("reset", values[3]);
    SetButtonLed("freeze", values[4]);
}

void UserInterface::AnimateEditFunction(const std::string &aName) {
    if (controlhandler->GetEditFunctionFlag(aName)) {
        if (blinkCounter < 5) {
            prevBlink = blink;
            blink = (now & 100) < 50;
            if (!blink && prevBlink) blinkCounter += 1;
            SetButtonLed(aName, blink ? 1 : 0);
        } else {
            controlhandler->ClearEditFunctionFlag(aName);
            blinkCounter = 0;
            SetButtonLed(aName, 0);
        }
    } else {
        prevBlink = blink;
        blink = false;
    }
}

void UserInterface::AnimateBufferWrite() {
    prevBlink = blink;
    blink = (now & 500) < 250;
    SetButtonLed("freeze", blink ? 1 : 0);
    SetButtonLed("record", blink ? 1 : 0);
}

void UserInterface::AnimateBufferFailure() {
    static const char *const kAll[] = {"record", "next", "source", "reset", "freeze"};
    prevBlink = blink;
    if (controlhandler->bufferFailure) {
        if (blinkCounter < 10) {
            blink = (now & 250) < 125;
            if (blink) {
                if (!prevBlink) blinkCounter += 1;
                for (auto *n : kAll) SetButtonLed(n, 1);
            } else {
                for (auto *n : kAll) SetButtonLed(n, 0);
            }
        } else {
            controlhandler->bufferFailure = false;
            blinkCounter = 0;
            for (auto *n : kAll) SetButtonLed(n, 0);
        }
    } else {
        blink = false;
    }
}

void UserInterface::AnimateRestoration() {
    if (blinkCounter < 4) {
        prevBlink = blink;
        blink = (now & 100) < 50;
        if (!blink && prevBlink) blinkCounter += 1;
        for (const char *name : {"reset", "record", "next", "source", "freeze"}) SetButtonLed(name, blink ? 1 : 0);
    } else {
        restoreDefaultsFlag = false;
        blinkCounter = 0;
        // "file" is no LED name (nebio.LedDriver ignores it): next keeps its value.
        for (const char *name : {"reset", "record", "file", "source", "freeze"}) SetButtonLed(name, 0);
    }
}

int UserInterface::ClickedPitch() {
    if (!pitchClick.FallingEdge()) return 0;
    if (!ignoreNextPitchClick) return 1;
    ignoreNextPitchClick = false;
    return 0;
}

int UserInterface::ClickedSpeed() {
    if (!speedClick.FallingEdge()) return 0;
    if (!ignoreNextSpeedClick) return 1;
    ignoreNextSpeedClick = false;
    return 0;
}

int UserInterface::GetDelta(const std::string &aName) const {
    // speed or pitch
    return aName == "speed" ? deltaS : deltaP;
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
    speedAmount = controlhandler->GetStaticVal("speed").value_or(0);
    int inc = GetDelta("speed");
    if (speedClick.State()) {
        // Turned while pressed, even by an ignored step: the release is no click.
        if (inc != 0) ignoreNextSpeedClick = true;
        // As pitch: octave steps, the first one after a change of direction ignored.
        if (inc != 0 && speedDelay == -1) {
            int direction = inc > 0 ? 1 : -1;
            if (speedIncDir == direction) {
                double rate = SpeedOctaveStep(speedAmount * 8.0 - 4.0, direction, speedZeroMagnitude);
                speedAmount = (rate + 4.0) / 8.0;
                ignoreNextSpeedClick = true;
                speedDelay = now + 125;
            }
            speedIncDir = direction;
        }
        inc = 0;
    }
    if (speedDelay == -1) {
        if (inc != 0) {
            int direction = inc > 0 ? 1 : -1;
            // the first step after a direction change is ignored
            if (speedIncDir == direction) speedAmount += 0.001 * inc * inc * inc;
            speedIncDir = direction;
        }
    } else {
        if (now > speedDelay) speedDelay = -1;
    }
    speedAmount = ClampTo(speedAmount, 0.0, 1.0);
    if (ClickedSpeed() == 1) {
        speedDelay = now + encoderDelayTime;
        speedAmount = speedAmount > 0.62 && speedAmount < 0.63 ? .375 : .625;
    }
    controlhandler->SetValue("speed", speedAmount);
}

// As set_alt_pitch_amount.
void UserInterface::SetAltSpeedAmount() {
    altSpeedAmount = controlhandler->GetAltStaticVal("speed_alt").value_or(0);
    int inc = GetDelta("speed");
    altSpeedAmount += 0.002 * inc;
    if (speedClick.State()) inc = 0;
    if (speedDelay == -1) {
        if (inc != 0) {
            int direction = inc > 0 ? 1 : -1;
            if (speedIncDir == direction) altSpeedAmount += 0.001 * inc * inc * inc;
            speedIncDir = direction;
        }
    } else if (now > speedDelay) {
        speedDelay = -1;
    }
    ClickedSpeed();
    controlhandler->SetAltValue("speed_alt", ClampTo(altSpeedAmount, 0.0, 1.0));
}

// The button combination held: speed sets the input level (a click: 0 dB,
// held 1.5 s: the instrument selector), pitch puts every alt value back.
void UserInterface::UpdateButtonCombo(const std::string &aMode) {
    if (speedClick.RisingEdge()) {
        timePressedSpeed = now;
        speedTurnedHeld = false;
        ignoreNextSpeedClick = true;
    }
    // Turned: the input level, one step per reading however fast. Not while
    // pressed: a pressed encoder often moves a step by itself.
    int inc = GetDelta("speed");
    if (inc != 0 && !speedClick.State())
        controlhandler->SetInputLevel(controlhandler->inTicks + (inc > 0 ? 1 : -1));
    if (speedClick.State() && !speedTurnedHeld && now - timePressedSpeed > 1500) {
        speedTurnedHeld = true;
        controlhandler->EnterInstrSelMode();
        return;
    }
    if (speedClick.FallingEdge() && ignoreNextSpeedClick) {
        ignoreNextSpeedClick = false;
        if (!speedTurnedHeld) controlhandler->SetInputLevel(kInputLevel0Db);
    }
    // The click, also when it ends after the combination, is not the mode's.
    if (pitchClick.RisingEdge()) {
        ignoreNextPitchClick = true;
        restoreDefaultsFlag = true;
        controlhandler->RestoreAltToDefault();
    }
    if (pitchClick.FallingEdge()) ignoreNextPitchClick = false;
    if (!drawLeds) return;
    ShowInputLevel();
    if (!((Contains(kEngineModes, aMode) || aMode == "secondary controls") && controlhandler->IsRaw("pitch")))
        SetPitchLeds(aMode);
}

// Green at 0 dB, else brighter on the side away from the middle.
void UserInterface::ShowInputLevel() {
    double level = controlhandler->inTicks / kInputLevelMax;
    double pos_bright = std::max(0.0, (level - 0.5) * 2.0);
    double neg_bright = std::max(0.0, ((1.0 - level) - 0.5) * 2.0);
    nebio::Color tempc = controlhandler->inTicks == kInputLevel0Db ? nebio::Color{0, 4095, 0}
                                                                     : nebio::Color{3037, 200, 3825};
    SetRgb("speed_neg", tempc.Red(), tempc.Green(), tempc.Blue(), neg_bright);
    SetRgb("speed_pos", tempc.Red(), tempc.Green(), tempc.Blue(), pos_bright);
}

EncoderPages *UserInterface::PagedEncoder(const std::string &aName, const std::string &aMode) {
    if (!Contains(kEngineModes, aMode)) return nullptr;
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
        pressed = speedClick.State();
        since = timePressedSpeed;
        clicked = ClickedSpeed();
    } else {
        pressed = pitchClick.State();
        since = timePressedPitch;
        clicked = ClickedPitch();
    }
    if (enc.CvAssignActive()) {
        if (inc != 0) enc.SetCvOn(aName, inc > 0);
        if (clicked == 1) enc.NextPage(aName);
        return;
    }
    if (inc != 0 && !pressed) {
        int direction = inc > 0 ? 1 : -1;
        if (pageIncDir[aName] == direction) enc.PageStep(aName, static_cast<double>(inc) * inc * inc);
        pageIncDir[aName] = direction;
    } else if (inc != 0 && now >= pageJumpDelay[aName]) {
        int direction = inc > 0 ? 1 : -1;
        if (pageIncDir[aName] == direction) {
            enc.PageJump(aName, static_cast<double>(inc) * inc * inc);
            pageJumpDelay[aName] = now + kPageJumpDelayMs;
            if (aName == "speed") {
                ignoreNextSpeedClick = true;
                speedTurnedHeld = true;
            } else {
                ignoreNextPitchClick = true;
            }
        }
        pageIncDir[aName] = direction;
    }
    if (clicked == 1 && now - since < 1000) enc.NextPage(aName);
}

// The value as pitch shows it; the dark LED pulses in the page colour.
void UserInterface::DrawPageLeds(const std::string &aName, EncoderPages &aPages) {
    auto &enc = *Encoders();
    long long index = static_cast<long long>(aPages.current);
    if (enc.CvAssignActive()) {
        // White: the CV goes to the page shown. Dark (page colour pulsing): not.
        Colour colour{0, 0, 0};
        double bright = 0.0;
        if (aPages.CandidateShown()) {
            colour = {4095, 4095, 4095};
            bright = kChooseBright;
        } else if (aPages.Marked(index)) {
            colour = aPages.PageColour(index);
            bright = Pulse(now);
        }
        SetRgb(aName + "_neg", colour[0], colour[1], colour[2], bright);
        SetRgb(aName + "_pos", colour[0], colour[1], colour[2], bright);
        return;
    }
    double value = aPages.WithCv(aPages.CurrentPage(), enc.EncoderCv(aName));
    auto [neg_color, neg_bright, pos_color, pos_bright] = PitchLeds(RoundDecimals<4>(value));
    if (aPages.Marked(index)) {
        Colour c = aPages.PageColour(index);
        nebio::Color page{static_cast<double>(c[0]), static_cast<double>(c[1]), static_cast<double>(c[2])};
        double dim = Pulse(now);
        if (neg_bright == 0.0) {
            neg_color = page;
            neg_bright = dim;
        }
        if (pos_bright == 0.0) {
            pos_color = page;
            pos_bright = dim;
        }
    }
    SetRgb(aName + "_neg", neg_color.Red(), neg_color.Green(), neg_color.Blue(), neg_bright);
    SetRgb(aName + "_pos", pos_color.Red(), pos_color.Green(), pos_color.Blue(), pos_bright);
}

void UserInterface::SetSpeedLeds(const std::string &aMode) {
    if (auto *pages = PagedEncoder("speed", aMode)) {
        DrawPageLeds("speed", *pages);
    } else if (Contains(kEngineModes, aMode)) {
        auto speed = Encoders()->PlaybackSpeed();
        if (!speed) {
            SetRgb("speed_neg", 0, 0, 0, 0.0);
            SetRgb("speed_pos", 0, 0, 0, 0.0);
        } else {
            auto [color_neg, neg_bright, color_pos, pos_bright] = SpeedFactorLeds(*speed);
            SetRgb("speed_neg", color_neg.Red(), color_neg.Green(), color_neg.Blue(), neg_bright);
            SetRgb("speed_pos", color_pos.Red(), color_pos.Green(), color_pos.Blue(), pos_bright);
        }
    } else if (aMode == "normal") {
        nebio::Color red{4095, 0, 0};  // octave 0 / record
        double speed_amt = controlhandler->Channel("speed").curVal;
        double translated_speed = speed_amt * 8.0 - 4.0;
        auto [color_neg, neg_bright, color_pos, pos_bright] = SpeedFactorLeds(translated_speed);
        if (currentInstr == "a_granularlooper") {
            if (controlhandler->Channel("record").curVal == 1 && controlhandler->AltChannel("record_alt").curVal == 0) {
                color_neg = red;
                color_pos = red;
                neg_bright = 1.0;
                pos_bright = 1.0;
            }
        }
        SetRgb("speed_neg", color_neg.Red(), color_neg.Green(), color_neg.Blue(), neg_bright);
        SetRgb("speed_pos", color_pos.Red(), color_pos.Green(), color_pos.Blue(), pos_bright);
    } else if (aMode == "secondary controls") {
        // As pitch_alt shows it, in the speed's own colour.
        double amt = RoundDecimals<3>(controlhandler->GetAltValue("speed_alt"));
        double pos_bright = ClampTo((amt - 0.5) * 2.0, 0.0, 1.0);
        double neg_bright = ClampTo(((1.0 - amt) - 0.5) * 2.0, 0.0, 1.0);
        nebio::Color tempc{3037, 200, 3825};
        SetRgb("speed_neg", tempc.Red(), tempc.Green(), tempc.Blue(), neg_bright);
        SetRgb("speed_pos", tempc.Red(), tempc.Green(), tempc.Blue(), pos_bright);
    } else if (aMode == "instr selector") {
        nebio::Color tempc{0, 4095, 0};
        std::string bank = controlhandler->GetInstrSelBank();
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

void UserInterface::UpdateSpeed(const std::string &aMode) {
    if (aMode == "normal" || aMode == "puredata" || aMode == "supercollider" || aMode == "programs") {
        if (speedClick.RisingEdge()) {
            timePressedSpeed = now;
            speedTurnedHeld = false;
        }
        if (PagedEncoder("speed", aMode))
            UpdatePagedEncoder("speed");
        else if (!controlhandler->IsRaw("speed"))
            SetSpeedAmount();
    } else if (aMode == "secondary controls") {
        SetAltSpeedAmount();
    } else if (aMode == "instr selector") {
        // Set the bank
        std::string cur_bank = controlhandler->GetInstrSelBank();
        int inc = GetDelta("speed");
        const int thresh = 8;
        bankShiftCounter += inc;
        if (bankShiftCounter > thresh)
            bankShiftCounter = thresh;
        else if (bankShiftCounter < -1 * thresh)
            bankShiftCounter = -1 * thresh;
        if (bankShiftCounter >= thresh || bankShiftCounter <= -1 * thresh) {
            // Left goes back through the banks, right forward.
            long long dir = bankShiftCounter > 0 ? 1 : -1;
            bankShiftCounter = 0;
            long long n = static_cast<long long>(kBanks.size());
            auto at = std::find(kBanks.begin(), kBanks.end(), cur_bank);
            long long start = at == kBanks.end() ? 0 : at - kBanks.begin();
            for (long long step = 1; step < n; ++step) {
                const std::string &bank = kBanks[static_cast<size_t>((start + dir * step + n) % n)];
                FileList &f_handle = BankHandle(bank);
                if (f_handle.NumFiles() > 0) {
                    SetInstrSelBank(bank, f_handle);
                    break;
                }
            }
        }
        if (ClickedSpeed() == 1) {
            NLOG(mLog, DEBUG, "Clicked Speed from Instr Sel");
            if (controlhandler->GetInstrSelIdx() < InstrSelHandle().NumFiles()) {
                if (controlhandler->GetInstrSelBank() == "configsettings") {
                    long long idx = controlhandler->GetInstrSelIdx();
                    auto ui_mode = scriptFhandle->UiMode(idx);
                    auto &cs = TheConfigSettings();
                    if (ui_mode == "wifi") {
                        cs.SetWifiOn(!cs.WifiOn());
                        scriptFhandle->Refresh();
                        controlhandler->EnterNormalMode();
                    } else if (ui_mode == "web_server") {
                        cs.SetWebServer(!cs.WebServer());
                        scriptFhandle->Refresh();
                        controlhandler->EnterNormalMode();
                    } else if (ui_mode == "no_pwm") {
                        cs.SetNoPwm(!cs.NoPwm());
                        ApplyLeds();
                        scriptFhandle->Refresh();
                        controlhandler->EnterNormalMode();
                    } else if (ui_mode == "led_stagger") {
                        cs.SetLedStagger(!cs.LedStagger());
                        ApplyLeds();
                        scriptFhandle->Refresh();
                        controlhandler->EnterNormalMode();
                    } else if (ui_mode == "services_quiet") {
                        cs.SetServicesQuiet(!cs.ServicesQuiet());
                        scriptFhandle->Refresh();
                        controlhandler->EnterNormalMode();
                    } else if (ui_mode == "gate_interrupts") {
                        cs.SetGateInterrupts(!cs.GateInterrupts());
                        ApplyGates();
                        scriptFhandle->Refresh();
                        controlhandler->EnterNormalMode();
                    } else if (ui_mode == "nebio_fast_gpio") {
                        cs.SetNebioFastGpio(!cs.NebioFastGpio());
                        ApplyFastGpio();
                        scriptFhandle->Refresh();
                        controlhandler->EnterNormalMode();
                    } else if (ui_mode == "led_dim") {
                        ledDimMode = true;
                    } else if (ui_mode == "power_regulator") {
                        powerSelectMode = true;
                        auto it = std::find(kPowerOrder.begin(), kPowerOrder.end(), cs.PowerRegulator());
                        powerSelect = it == kPowerOrder.end() ? 0 : static_cast<int>(it - kPowerOrder.begin());
                        powerSelectAcc = 0;
                    } else if (ui_mode == "restart_nebulae") {
                        RestartNebulae("the configsettings page");
                    } else {
                        scriptFhandle->Run(idx);
                        controlhandler->EnterNormalMode();
                    }
                } else {
                    reloadFlag = true;
                }
            }
        }
    }
    if (drawLeds && !(Contains(kEngineModes, aMode) && controlhandler->IsRaw("speed"))) SetSpeedLeds(aMode);
}

void UserInterface::UpdateLedDim() {
    int inc = GetDelta("speed");
    if (inc != 0) {
        ledDim = ClampTo(RoundDecimals<2>(ledDim + kLedDimStep * inc), 0.0, 1.0);
        nebio::led_set_dim(ledDim);
    }
    if (drawLeds) {
        for (const char *name : {"speed_pos", "speed_neg", "pitch_pos", "pitch_neg"}) SetRgb(name, 4095, 4095, 4095, 1.0);
        for (const char *name : {"record", "next", "source", "reset", "freeze"}) SetButtonLed(name, 1.0);
    }
    if (ClickedSpeed() == 1 || ClickedPitch() == 1) {
        ledDimMode = false;
        TheConfigSettings().SetLedDim(ledDim);
        ClearAllLeDs();
        ledDrawTime = -kLedDrawMs;
        controlhandler->EnterNormalMode();
    }
}

void UserInterface::ApplyLeds() {
    nebio::led_set_no_pwm(TheConfigSettings().NoPwm());
    nebio::led_set_stagger(TheConfigSettings().LedStagger());
}

void UserInterface::ApplyGates() {
    nebio::set_gate_interrupts(TheConfigSettings().GateInterrupts(), TheConfigSettings().GateHoldoffMs());
}

void UserInterface::ApplyFastGpio() {
    bool on = nebio::set_fast_gpio(TheConfigSettings().NebioFastGpio());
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
    if (has("led_dim")) {
        ledDim = *ParseDouble(request.at("led_dim"));
        nebio::led_set_dim(ledDim);
        cs.SetLedDim(ledDim);
    }
    if (has("no_pwm")) cs.SetNoPwm(on("no_pwm"));
    if (has("led_stagger")) cs.SetLedStagger(on("led_stagger"));
    ApplyLeds();
    if (has("services_quiet")) cs.SetServicesQuiet(on("services_quiet"));
    if (std::any_of(config::kNebioRates.begin(), config::kNebioRates.end(), has)) {
        auto [scan, digital, adc] = cs.SetNebioRates(rate("nebio_scan_hz"), rate("nebio_digital_hz"), rate("nebio_adc_hz"));
        nebio::set_input_rates(scan, digital, adc);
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
    bool restart = has("power_regulator") && cs.SetPowerRegulator(request.at("power_regulator"));
    // Last: off cuts the page's own connection.
    if (has("web_server")) cs.SetWebServer(on("web_server"));
    if (has("wifi")) cs.SetWifiOn(on("wifi"));
    if (has("buffer_16bit")) cs.SetBuffer16Bit(on("buffer_16bit"));
    if (has("csound_jack")) cs.SetCsoundJack(on("csound_jack"));
    if (has("button_combo")) cs.SetButtonCombo(request.at("button_combo"));
    if (has("selector_combo")) cs.SetSelectorCombo(request.at("selector_combo"));
    if (scriptFhandle) scriptFhandle->Refresh();
    if (restart) {
        NLOG(mLog, INFO, "Power regulator %s: restarting the Pi (nohlt)", request.at("power_regulator").c_str());
        controlhandler->SaveInstrument();
        ui::gPopen({"systemctl", "reboot"});
    } else if (has("restart") && request.at("restart") == "nebulae") {
        RestartNebulae("the web page");
    }
}

// For a jammed instrument: it comes back after the restart (bootinstr.txt).
void UserInterface::RestartNebulae(const std::string &aSource) {
    NLOG(mLog, INFO, "Restart from %s: saving the instrument, restarting Nebulae", aSource.c_str());
    controlhandler->SaveInstrument();
    // --no-block: systemctl is in Nebulae's own cgroup and is stopped with it.
    ui::gPopen({"systemctl", "--no-block", "restart", "nebulae.service"});
}

// Speed click sets it, pitch click cancels.
void UserInterface::UpdatePowerSelect() {
    powerSelectAcc += GetDelta("speed");
    if (powerSelectAcc >= kPowerSteps) {
        powerSelect = std::min(static_cast<int>(kPowerOrder.size()) - 1, powerSelect + 1);
        powerSelectAcc = 0;
    } else if (powerSelectAcc <= -kPowerSteps) {
        powerSelect = std::max(0, powerSelect - 1);
        powerSelectAcc = 0;
    }
    const std::string &level = kPowerOrder[static_cast<size_t>(powerSelect)];
    if (drawLeds) {
        auto c = PowerLevelColour(level);
        for (const char *name : {"speed_pos", "speed_neg"}) SetRgb(name, c.r, c.g, c.b, c.bright);
        for (const char *name : {"pitch_pos", "pitch_neg"}) SetRgb(name, 4095, 4095, 4095, 0.0);
        for (const char *name : {"record", "next", "source", "reset", "freeze"}) SetButtonLed(name, 0.0);
    }
    bool set_it = ClickedSpeed() == 1;
    if (set_it || ClickedPitch() == 1) {
        powerSelectMode = false;
        bool restart = set_it && TheConfigSettings().SetPowerRegulator(level);
        ClearAllLeDs();
        ledDrawTime = -kLedDrawMs;
        controlhandler->EnterNormalMode();
        if (restart) {
            NLOG(mLog, INFO, "Power regulator %s: restarting the Pi (nohlt)", level.c_str());
            controlhandler->SaveInstrument();
            ui::gPopen({"systemctl", "reboot"});
        }
    }
}

// Each bank gets back the slot it had when it was left.
void UserInterface::SetInstrSelBank(const std::string &aBank, FileList &aFHandle) {
    long long numfiles = aFHandle.NumFiles();
    long long idx = controlhandler->GetInstrSelIdx();
    long long offset = controlhandler->GetInstrSelOffset();
    instrSelSaved[controlhandler->GetInstrSelBank()] = {idx, offset};
    auto saved = instrSelSaved.find(aBank);
    if (saved != instrSelSaved.end()) std::tie(idx, offset) = saved->second;
    if (idx >= numfiles) {
        idx = 0;
        offset = 0;
    }
    if (&aFHandle == scriptFhandle.get()) {
        long long last_page = std::max(0LL, FloorDiv(numfiles - 1, kConfigPageSize));
        offset = std::min(FloorDiv(offset, kConfigPageSize), last_page) * kConfigPageSize;
        configPageAcc = 0;
    } else {
        offset = std::min(offset, std::max(0LL, numfiles - 5));
    }
    controlhandler->SetInstrSelBank(aBank);
    controlhandler->SetInstrSelNumFiles(numfiles);
    controlhandler->SetInstrSelIdx(idx);
    controlhandler->SetInstrSelOffset(offset);
}

void UserInterface::SetPitchAmount() {
    pitchAmount = controlhandler->GetStaticVal("pitch").value_or(0);
    int inc = GetDelta("pitch");
    double inc_size = 0.001;
    if (pitchClick.State()) inc_size = 0.2;
    if (pitchDelay == -1) {
        if (inc > 0) {
            if (pitchIncDir == 1) {
                if (inc_size == 0.2) {
                    ignoreNextPitchClick = true;
                    pitchDelay = now + 125;
                }
                pitchAmount += inc_size * inc * inc * inc;
                pitchIncDir = 1;
            } else {
                pitchIncDir = 1;
            }
        } else if (inc < 0) {
            if (pitchIncDir == -1) {
                if (inc_size == 0.2) {
                    ignoreNextPitchClick = true;
                    pitchDelay = now + 125;
                }
                pitchAmount -= inc_size * (-1 * inc) * (-1 * inc) * (-1 * inc);
                pitchIncDir = -1;
            } else {
                pitchIncDir = -1;
            }
        }
    } else {
        if (now > pitchDelay) pitchDelay = -1;
    }
    pitchAmount = ClampTo(pitchAmount, 0.0, 1.0);
    if (ClickedPitch() == 1) {
        pitchDelay = now + encoderDelayTime;
        pitchAmount = 0.60;
    }
    controlhandler->SetValue("pitch", pitchAmount);
}

void UserInterface::SetAltPitchAmount() {
    altPitchAmount = controlhandler->GetAltStaticVal("pitch_alt").value_or(0);
    int inc = GetDelta("pitch");
    if (inc > 0)
        altPitchAmount += 0.002 * inc;
    else if (inc < 0)
        altPitchAmount -= 0.002 * (-1 * inc);
    if (pitchClick.State()) inc = 0;
    if (pitchDelay == -1) {
        if (inc > 0) {
            if (pitchIncDir == 1) altPitchAmount += 0.001 * inc * inc * inc;
            pitchIncDir = 1;
        } else if (inc < 0) {
            if (pitchIncDir == -1)
                altPitchAmount -= 0.001 * (-1 * inc) * (-1 * inc) * (-1 * inc);
            pitchIncDir = -1;
        }
    } else {
        if (now > pitchDelay) pitchDelay = -1;
    }
    if (altPitchAmount > 1.0 || altPitchAmount < 0) {
        pitchBlinkAnimFlag = true;
        pitchBlinkTimer = now;
        altPitchAmount = altPitchAmount > 1.0 ? 1.0 : 0.0;
    }
    controlhandler->SetAltValue("pitch_alt", altPitchAmount);
}

void UserInterface::SetPitchLeds(const std::string &aMode) {
    if (auto *pages = PagedEncoder("pitch", aMode)) {
        DrawPageLeds("pitch", *pages);
        return;
    }
    nebio::Color purple{511, 0, 4095};  // octave 5 (5V)
    if (aMode == "normal" || aMode == "puredata" || aMode == "supercollider" || aMode == "programs") {
        auto [neg_color, neg_bright, pos_color, pos_bright] = PitchLeds(RoundDecimals<4>(controlhandler->GetValue("pitch")));
        SetRgb("pitch_neg", neg_color.Red(), neg_color.Green(), neg_color.Blue(), neg_bright);
        SetRgb("pitch_pos", pos_color.Red(), pos_color.Green(), pos_color.Blue(), pos_bright);
    } else if (aMode == "secondary controls") {
        nebio::Color tempc = purple;
        double amt = RoundDecimals<3>(controlhandler->GetAltValue("pitch_alt"));
        double pos_bright = (amt - 0.5) * 2.0;
        double neg_bright = ((1.0 - amt) - 0.5) * 2.0;
        if (pos_bright < 0.0)
            pos_bright = 0.0;
        else if (pos_bright > 1.0)
            pos_bright = 1.0;
        if (neg_bright < 0.0)
            neg_bright = 0.0;
        else if (neg_bright > 1.0)
            neg_bright = 1.0;
        bool blinkOn = (now & 150) > 75;
        if (amt < 0.001 && pitchBlinkAnimFlag) {
            if (blinkOn) {
                neg_bright = 1.0;
            } else {
                neg_bright = 0.0;
                if (now - pitchBlinkTimer > 450) pitchBlinkAnimFlag = false;
            }
        }
        if (amt > 0.99 && pitchBlinkAnimFlag) {
            if (blinkOn) {
                pos_bright = 1.0;
            } else {
                pos_bright = 0.0;
                if (now - pitchBlinkTimer > 450) pitchBlinkAnimFlag = false;
            }
        }
        SetRgb("pitch_neg", tempc.Red(), tempc.Green(), tempc.Blue(), neg_bright);
        SetRgb("pitch_pos", tempc.Red(), tempc.Green(), tempc.Blue(), pos_bright);
    } else if (aMode == "instr selector") {
        if (&InstrSelHandle() == scriptFhandle.get()) {
            long long page = FloorDiv(controlhandler->GetInstrSelOffset(), kConfigPageSize);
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
    nebio::Color color_pos = white, color_neg = white;
    double speed_pos_bright, speed_neg_bright;
    if (aTranslatedSpeed > 0) {
        speed_pos_bright = 1.0;
        speed_neg_bright = 0.0;
    } else {
        speed_pos_bright = 0.0;
        speed_neg_bright = 1.0;
    }
    speed_pos_bright *= 0.33;
    speed_neg_bright *= 0.33;
    int highest_factor = 0;
    double abs_speed = std::fabs(aTranslatedSpeed);
    if (abs_speed < factors[0])
        highest_factor = 0;
    else if (abs_speed < factors[1])
        highest_factor = 1;
    else if (abs_speed < factors[2])
        highest_factor = 2;
    else if (abs_speed < factors[3])
        highest_factor = 3;
    else if (abs_speed < factors[4])
        highest_factor = 4;
    else if (abs_speed < factors[5])
        highest_factor = 5;

    if (highest_factor < 1) {
        double scalar = abs_speed / factors[0];
        color_pos = colororder[0];
        color_neg = colororder[0];
        if (aTranslatedSpeed < 0)
            speed_neg_bright = scalar * 0.33;
        else
            speed_pos_bright = scalar * 0.33;
    } else {
        double scalarRange = factors[highest_factor] / 2.0;
        double scalar = (abs_speed - factors[highest_factor - 1]) / scalarRange;
        nebio::Color newcolor = BlendColor(colororder[highest_factor - 1], colororder[highest_factor], scalar);
        color_pos = newcolor;
        color_neg = newcolor;
    }
    for (int idx = 0; idx < 6; ++idx) {
        double factor = factors[idx];
        if (std::fabs(aTranslatedSpeed) > factor - 0.0075 && std::fabs(aTranslatedSpeed) < factor + 0.0075) {
            if (aTranslatedSpeed > 0) {
                color_pos = colororder[idx];
                speed_pos_bright = 1.0;
            } else {
                color_neg = colororder[idx];
                speed_neg_bright = 1.0;
            }
        }
    }
    if (aTranslatedSpeed == 0) {
        speed_pos_bright = 0;
        speed_neg_bright = 0;
    }
    if (speed_pos_bright < 0) speed_pos_bright = 0;
    if (speed_neg_bright < 0) speed_neg_bright = 0;
    return {color_neg, speed_neg_bright, color_pos, speed_pos_bright};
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
    const double original_pitch = 0.6;
    const double tolerance = 0.001;
    nebio::Color neg_color = white, pos_color = white;
    double pitch_neg_bright = 0.0, pitch_pos_bright = 0.0;
    if (aPitchAmt > original_pitch + tolerance) {
        // blending upward
        if (aPitchAmt > octaves[5]) {
            double scalar = (aPitchAmt - octaves[5]) * 5.00;
            pos_color = BlendColor(colororder[5], colororder[0], scalar);
        } else if (aPitchAmt > octaves[4]) {
            double scalar = (aPitchAmt - octaves[4]) * 5.00;  // green to purple
            pos_color = BlendColor(colororder[4], colororder[5], scalar);
        } else {
            double scalar = (aPitchAmt - octaves[3]) * 5.00;
            pos_color = BlendColor(colororder[3], colororder[4], scalar);
        }
        neg_color = white;
        pitch_pos_bright = 0.33;
        pitch_neg_bright = 0.0;
    } else if (aPitchAmt < original_pitch - tolerance) {
        if (aPitchAmt < octaves[1]) {
            double scalar = (aPitchAmt - octaves[0]) * 5.0;
            neg_color = BlendColor(colororder[0], colororder[1], scalar);
        } else if (aPitchAmt < octaves[2]) {
            double scalar = (aPitchAmt - octaves[1]) * 5.0;
            neg_color = BlendColor(colororder[1], colororder[2], scalar);
        } else if (aPitchAmt < octaves[3]) {
            double scalar = (aPitchAmt - octaves[2]) * 5.0;
            neg_color = BlendColor(colororder[2], colororder[3], scalar);
        }
        pos_color = white;
        pitch_pos_bright = 0.0;
        pitch_neg_bright = 0.33;
    }
    for (int idx = 0; idx < 6; ++idx) {
        double octave = octaves[idx];
        if (aPitchAmt >= octave - tolerance && aPitchAmt <= octave + tolerance) {
            if (octave < 0.6) {
                pitch_neg_bright = 1.0;
                neg_color = colororder[idx];
            } else if (octave > 0.6) {
                pitch_pos_bright = 1.0;
                pos_color = colororder[idx];
            } else {
                pitch_pos_bright = 1.0;
                pitch_neg_bright = 1.0;
                pos_color = colororder[idx];
                neg_color = colororder[idx];
            }
        }
    }
    return {neg_color, pitch_neg_bright, pos_color, pitch_pos_bright};
}

void UserInterface::TurnConfigPage() {
    long long pages = std::max(1LL, CeilDiv(scriptFhandle->NumFiles(), kConfigPageSize));
    configPageAcc += GetDelta("pitch");
    long long page = FloorDiv(controlhandler->GetInstrSelOffset(), kConfigPageSize);
    // int(acc / steps): toward zero
    long long turned = static_cast<long long>(static_cast<double>(configPageAcc) / kConfigPageSteps);
    configPageAcc -= turned * kConfigPageSteps;
    page = std::min(std::max(page + turned, 0LL), pages - 1);
    if ((page == 0 && configPageAcc < 0) || (page == pages - 1 && configPageAcc > 0)) configPageAcc = 0;
    controlhandler->SetInstrSelOffset(page * kConfigPageSize);
}

void UserInterface::UpdatePitch(const std::string &aMode) {
    if (aMode == "normal" || aMode == "puredata" || aMode == "supercollider" || aMode == "programs") {
        if (pitchClick.RisingEdge()) timePressedPitch = now;
        if (PagedEncoder("pitch", aMode))
            UpdatePagedEncoder("pitch");
        else if (!controlhandler->IsRaw("pitch"))
            SetPitchAmount();
    } else if (aMode == "secondary controls") {
        if (!controlhandler->IsRaw("pitch")) SetAltPitchAmount();
    } else if (aMode == "instr selector") {
        FileList &f_handle = InstrSelHandle();
        if (&f_handle == scriptFhandle.get()) {
            TurnConfigPage();
        } else if (f_handle.NumFiles() <= 5) {
            // offset stays
        } else {
            long long offset = controlhandler->GetInstrSelOffset();
            int inc = GetDelta("pitch");
            offset += inc;
            if (offset >= f_handle.NumFiles() - 5) offset = f_handle.NumFiles() - 5;
            if (offset < 0) offset = 0;
            controlhandler->SetInstrSelOffset(offset);
        }
    }
    if (aMode == "instr selector") {
        if (ClickedPitch()) controlhandler->EnterNormalMode();
    }
    if (drawLeds && !((Contains(kEngineModes, aMode) || aMode == "secondary controls") && controlhandler->IsRaw("pitch")))
        SetPitchLeds(aMode);
}

void UserInterface::Cleanup() {
    encoderPitch.Stop();
    encoderSpeed.Stop();
    ledDriver.Cleanup();
}

void UserInterface::SetAltNextLed(double aModeValue) {
    const double fade_inc = 0.009;
    if (aModeValue == 0) {
        altFileBright += fade_inc;
        if (altFileBright > 1.0) altFileBright = 0.0;
    } else if (aModeValue == 1) {
        altFileBright -= fade_inc;
        if (altFileBright < 0.0) altFileBright = 1.0;
    } else if (aModeValue == 2) {
        altFileCnt += fade_inc;
        if (altFileCnt > 0.2) {
            altFileCnt = 0.0;
            altFileBright = random().random();
        }
    }
    SetButtonLed("next", altFileBright);
}

FileList &UserInterface::BankHandle(const std::string &aBank) {
    if (aBank == "supercollider") return *scFhandle;
    if (aBank == "puredata") return *puredataFhandle;
    if (aBank == "programs") return *progFhandle;
    if (aBank == "configsettings") return *scriptFhandle;
    return *instrFhandle;
}

std::optional<std::string> UserInterface::GetNewInstr() {
    long long idx = controlhandler->GetInstrSelIdx();
    std::string bank = controlhandler->GetInstrSelBank();
    FileHandler *f = nullptr;
    if (bank == "instr")
        f = instrFhandle.get();
    else if (bank == "supercollider")
        f = scFhandle.get();
    else if (bank == "puredata")
        f = puredataFhandle.get();
    else if (bank == "programs")
        f = progFhandle.get();
    if (!f || idx < 0 || idx >= f->NumFiles()) return std::nullopt;
    return f->GetFilename(idx);
}

void UserInterface::RefreshFileHandlers() {
    instrFhandle = std::make_unique<FileHandler>(InstrumentDir("instr"), std::vector<std::string>{".instr"});
    scFhandle = std::make_unique<FileHandler>(InstrumentDir("supercollider"), std::vector<std::string>{".scd"});
    puredataFhandle = std::make_unique<FileHandler>(InstrumentDir("puredata"), std::vector<std::string>{".pd"});
    progFhandle = std::make_unique<FileHandler>(InstrumentDir("programs"), std::vector<std::string>{".prog"});
    if (scriptFhandle) {
        scriptFhandle->StopPolling();
        scriptsShown = false;
    }
    scriptFhandle = std::make_unique<ScriptHandler>();
}

void UserInterface::SetCurrentInstr(const std::string &aInstr) {
    RefreshFileHandlers();
    currentInstr = aInstr;
    controlhandler->SetCurrentInstr(aInstr);
    struct Bank {
        FileHandler *handle;
        const char *name;
    };
    const Bank banks[] = {{instrFhandle.get(), "instr"},
                          {scFhandle.get(), "supercollider"},
                          {puredataFhandle.get(), "puredata"},
                          {progFhandle.get(), "programs"}};
    for (auto &b : banks) {
        long long tempidx = b.handle->GetIndex(aInstr);
        if (tempidx < 0) continue;
        // Only update if the instr is found.
        controlhandler->SetInstrSelIdx(tempidx);
        controlhandler->SetInstrSelOffset(tempidx < 5 ? 0 : tempidx - 4);
        controlhandler->SetInstrSelBank(b.name);
        controlhandler->SetInstrSelNumFiles(b.handle->NumFiles());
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

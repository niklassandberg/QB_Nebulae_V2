#include "digitaldata.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "classlogger.h"

namespace neb {

namespace {
// In the order of DigitalData::Kind.
const std::array<std::string, 4> kModes = {"latching", "triggered", "momentary", "incremental"};
}  // namespace

static double NowMs() { return TheClock().time() * 1000.0; }

DigitalData::DigitalData(std::string aName, int aButtonGateMode, int aGatePin, int aButtonPin, ShiftRegister *aSr,
                         std::string aMode, std::string aEdge, double aMaximum, std::function<void()> aLongtouchCb,
                         int aIncOrder, double aInitVal)
    : gatePin(aGatePin), buttonPin(aButtonPin), edge(std::move(aEdge)), mode(std::move(aMode)),
      maximum(aMaximum), name(std::move(aName)), longtouchCb(std::move(aLongtouchCb)),
      incOrder(aIncOrder), mSr(aSr) {
    prevState = state = ledState = std::trunc(aInitVal);
    gatePulseTime = buttonPulseTime = ledPulseTime = NowMs();
    if (state > maximum) state = 0;  // out of range selection at init time
    SetKinds();
    ignoreNextBtrig = falling;
    isAlt = name.find("_alt") != std::string::npos;  // alt channels ignore the gate
    if (name == "file") ledState = 0;  // LED stays low when file is >0 at bootup
    switch (aButtonGateMode) {
    case kButtonGateGpio:
        gateSrc = buttonSrc = Source::Gpio;
        mGateSwitch = std::make_unique<Switch>(gatePin);
        mButtonSwitch = std::make_unique<Switch>(buttonPin);
        break;
    case kButtonSrGateGpio:
        gateSrc = Source::Gpio;
        buttonSrc = Source::Sr;
        mGateSwitch = std::make_unique<Switch>(gatePin);
        break;
    case kButtonGpioGateSr:
        gateSrc = Source::Sr;
        buttonSrc = Source::Gpio;
        mButtonSwitch = std::make_unique<Switch>(buttonPin);
        break;
    case kButtonGateSr:
        gateSrc = buttonSrc = Source::Sr;
        break;
    case kButtonGpioGateNone:
        gateSrc = Source::None;
        buttonSrc = Source::Gpio;
        mButtonSwitch = std::make_unique<Switch>(buttonPin);
        break;
    case kButtonSrGateNone:
        gateSrc = Source::None;
        buttonSrc = Source::Sr;
        break;
    }
}

void DigitalData::SetKinds() {
    auto it = std::find(kModes.begin(), kModes.end(), mode);
    kind = it == kModes.end() ? Kind::Other : static_cast<Kind>(it - kModes.begin());
    rising = edge == "rising";
    falling = edge == "falling";
}

// A new mode starts from 0, as the old state means something else in it.
void DigitalData::SetMode(const std::string &aMode, const std::string &aEdge) {
    if (aMode != mode) {
        mode = aMode;
        state = prevState = ledState = 0;
        bState = gState = 0;
    }
    edge = aEdge;
    SetKinds();
    ignoreNextBtrig = falling;
}

int DigitalData::GetAction(int aSt, int aPrev, bool aGate) const {
    if (rising || aGate) return (aPrev == 0 && aSt == 1) ? 1 : 0;
    if (falling) return (aPrev == 1 && aSt == 0) ? 1 : 0;
    return 0;
}

void DigitalData::UpdateLongPress(int aRawButton) {
    if (!falling) return;
    if (aRawButton == 1) {
        buttonPressed = true;
        timeHeld = 0;
    }
    if (buttonPressed) timeHeld += 1;
    if (timeHeld > longPressTime) {
        if (longtouchCb) longtouchCb();
        timeHeld = 0;
    }
}

std::pair<int, int> DigitalData::GetRawValues(bool aGate, bool aSkipUpdate) {
    Source src = aGate ? gateSrc : buttonSrc;
    if (src == Source::Unknown) throw PyError("AttributeError", "'DigitalData' object has no attribute 'gate_src'");
    if (src == Source::Gpio) {
        Switch &sw = aGate ? *mGateSwitch : *mButtonSwitch;
        if (!aSkipUpdate) sw.Update();
        return {sw.State() ? 1 : 0, sw.PrevState() ? 1 : 0};
    }
    if (src == Source::Sr) {
        if (!mSr) throw PyError("AttributeError", "'NoneType' object has no attribute 'state'");
        int pin = aGate ? gatePin : buttonPin;
        bool raw = readHidden && !aGate;
        int st = (raw ? mSr->RawState(pin) : mSr->State(pin)) ? 1 : 0;
        int prev = (raw ? mSr->RawPrevState(pin) : mSr->PrevState(pin)) ? 1 : 0;
        if (aGate) {  // flip for hardware
            st = 1 - st;
            prev = 1 - prev;
        }
        return {st, prev};
    }
    return {0, 0};
}

void DigitalData::HandleButton() {
    if (ignoreButton) return;
    auto [raw_button, raw_prev_button] = GetRawValues(false);
    int action = GetAction(raw_button, raw_prev_button, false);
    if (falling) UpdateLongPress(raw_button);
    if (ignoreNextBtrig) {
        if (action == 1) {
            action = 0;
            ignoreNextBtrig = false;
            timeHeld = 0;
            buttonPressed = false;
        } else if (raw_button == 0) {
            // Only the press going on right now is ignored. Up and nothing
            // ignored: drop it, or it eats the next real press.
            ignoreNextBtrig = false;
        }
    }
    if (kind == Kind::Triggered) {
        if (action == 1) {
            buttonPulseTime = NowMs();
            bState = 1;
        }
        if (bState == 1 && NowMs() - buttonPulseTime > outputPeriod) bState = 0;
    } else if (kind == Kind::Latching) {
        bState = action == 1 ? 1 : 0;
    } else if (kind == Kind::Momentary) {
        bState = raw_button == 1 ? 1 : 0;
    } else if (kind == Kind::Incremental) {
        if (action == 1) bState = 1;
    }
}

void DigitalData::HandleGate() {
    if (isAlt) ignoreGate = true;
    if (ignoreGate) return;
    auto [raw_gate, raw_prev_gate] = GetRawValues(true);
    int action = GetAction(raw_gate, raw_prev_gate, true);
    if (kind == Kind::Triggered) {
        if (action == 1) {
            gatePulseTime = NowMs();
            gState = 1;
        }
        if (gState == 1 && NowMs() - gatePulseTime > outputPeriod) gState = 0;
    } else if (kind == Kind::Latching) {
        gState = action == 1 ? 1 : 0;
    } else if (kind == Kind::Momentary) {
        gState = raw_gate == 1 ? 1 : 0;
    } else if (kind == Kind::Incremental) {
        if (action == 1) gState = 1;
    }
}

void DigitalData::HandleIncrementalValue() {
    int g = gState, b = bState;
    gState = bState = 0;
    if (g == 1 || b == 1) {
        if (incOrder == 0) {
            state += 1;
            if (!(state < maximum)) state = 0;
        } else if (incOrder == 1) {
            state -= 1;
            if (state < 0) state = maximum - 1;
        } else if (incOrder == 2) {
            state = random().randint(0, static_cast<int>(maximum - 1));
        }
    }
    if (state > maximum) state = 0;
}

double DigitalData::GetValue() {
    prevState = state;
    HandleButton();
    HandleGate();
    if (gState == 1)
        trigSource = "gate";
    else if (bState == 1)
        trigSource = "button";
    if (kind == Kind::Incremental) {
        HandleIncrementalValue();
    } else if (kind == Kind::Momentary || kind == Kind::Triggered) {
        state = (gState == 1 || bState == 1) ? 1 : 0;
    } else if (kind == Kind::Latching) {
        if (gState == 1 || bState == 1) {
            gState = bState = 0;
            state = state == 1 ? 0 : 1;
        }
    }
    return state;
}

double DigitalData::GetLedValue() {
    if (kind == Kind::Latching || kind == Kind::Momentary) ledState = state;
    if (kind == Kind::Triggered) {
        if (state == 1 && prevState == 0) {
            ledPulseTime = NowMs();
            ledState = 1;
        }
        if (ledState == 1 && NowMs() - ledPulseTime > ledPeriod) ledState = 0;
    }
    if (kind == Kind::Incremental) {
        auto [raw_gate, raw_prev_gate] = GetRawValues(true, true);
        auto [raw_button, raw_prev_button] = GetRawValues(false, true);
        int baction = GetAction(raw_button, raw_prev_button, false);
        int gaction = GetAction(raw_gate, raw_prev_gate, true);
        if (baction == 1 || gaction == 1) {
            ledPulseTime = NowMs();
            ledState = 1;
        }
        if (ledState == 1 && NowMs() - ledPulseTime > ledPeriod) ledState = 0;
    }
    return ledState;
}

}  // namespace neb

#include "controls/digitaldata.h"
#include "util/nebassert.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "util/classlogger.h"

namespace neb {

namespace {
// In the order of DigitalData::Kind.
const std::array<std::string, 4> kModes = {"latching", "triggered", "momentary", "incremental"};
}  // namespace

static double NowMs() { return TheClock().Time() * 1000.0; }

DigitalData::DigitalData(std::string aName, int aButtonGateMode, int aGatePin, int aButtonPin, ShiftRegister *aSr,
                         std::string aMode, std::string aEdge, double aMaximum, std::function<void()> aLongtouchCb,
                         int aIncOrder, double aInitVal)
    : mGatePin(aGatePin), mButtonPin(aButtonPin), mEdge(std::move(aEdge)), mMode(std::move(aMode)),
      mMaximum(aMaximum), mName(std::move(aName)), mLongtouchCb(std::move(aLongtouchCb)),
      mIncOrder(aIncOrder), mSr(aSr) {
    mPrevState = mState = mLedState = std::trunc(aInitVal);
    mGatePulseTime = mButtonPulseTime = mLedPulseTime = NowMs();
    if (mState > mMaximum) mState = 0;  // out of range selection at init time
    SetKinds();
    mIgnoreNextBtrig = mFalling;
    mIsAlt = mName.find("_alt") != std::string::npos;  // alt channels ignore the gate
    if (mName == "file") mLedState = 0;  // LED stays low when file is >0 at bootup
    switch (aButtonGateMode) {
    case kButtonGateGpio:
        mGateSrc = mButtonSrc = Source::Gpio;
        mGateSwitch = std::make_unique<Switch>(mGatePin);
        mButtonSwitch = std::make_unique<Switch>(mButtonPin);
        break;
    case kButtonSrGateGpio:
        mGateSrc = Source::Gpio;
        mButtonSrc = Source::Sr;
        mGateSwitch = std::make_unique<Switch>(mGatePin);
        break;
    case kButtonGpioGateSr:
        mGateSrc = Source::Sr;
        mButtonSrc = Source::Gpio;
        mButtonSwitch = std::make_unique<Switch>(mButtonPin);
        break;
    case kButtonGateSr:
        mGateSrc = mButtonSrc = Source::Sr;
        break;
    case kButtonGpioGateNone:
        mGateSrc = Source::None;
        mButtonSrc = Source::Gpio;
        mButtonSwitch = std::make_unique<Switch>(mButtonPin);
        break;
    case kButtonSrGateNone:
        mGateSrc = Source::None;
        mButtonSrc = Source::Sr;
        break;
    }
}

void DigitalData::SetKinds() {
    auto it = std::find(kModes.begin(), kModes.end(), mMode);
    mKind = it == kModes.end() ? Kind::Other : static_cast<Kind>(it - kModes.begin());
    mRising = mEdge == "rising";
    mFalling = mEdge == "falling";
}

// A new mode starts from 0, as the old state means something else in it.
void DigitalData::SetMode(const std::string &aMode, const std::string &aEdge) {
    if (aMode != mMode) {
        mMode = aMode;
        mState = mPrevState = mLedState = 0;
        mBState = mGState = 0;
    }
    mEdge = aEdge;
    SetKinds();
    mIgnoreNextBtrig = mFalling;
}

int DigitalData::GetAction(int aSt, int aPrev, bool aGate) const {
    if (mRising || aGate) return (aPrev == 0 && aSt == 1) ? 1 : 0;
    if (mFalling) return (aPrev == 1 && aSt == 0) ? 1 : 0;
    return 0;
}

void DigitalData::UpdateLongPress(int aRawButton) {
    if (!mFalling) return;
    if (aRawButton == 1) {
        mButtonPressed = true;
        mTimeHeld = 0;
    }
    if (mButtonPressed) mTimeHeld += 1;
    if (mTimeHeld > mLongPressTime) {
        if (mLongtouchCb) mLongtouchCb();
        mTimeHeld = 0;
    }
}

std::pair<int, int> DigitalData::GetRawValues(bool aGate, bool aSkipUpdate) {
    Source src = aGate ? mGateSrc : mButtonSrc;
    NEB_ASSERT(src != Source::Unknown, "%s: no %s source", mName.c_str(), aGate ? "gate" : "button");
    if (src == Source::Gpio) {
        Switch &sw = aGate ? *mGateSwitch : *mButtonSwitch;
        if (!aSkipUpdate) sw.Update();
        return {sw.State() ? 1 : 0, sw.PrevState() ? 1 : 0};
    }
    if (src == Source::Sr) {
        NEB_ASSERT(mSr, "%s: no shift register", mName.c_str());
        int pin = aGate ? mGatePin : mButtonPin;
        bool raw = mReadHidden && !aGate;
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
    if (mIgnoreButton) return;
    auto [rawButton, rawPrevButton] = GetRawValues(false);
    int action = GetAction(rawButton, rawPrevButton, false);
    if (mFalling) UpdateLongPress(rawButton);
    if (mIgnoreNextBtrig) {
        if (action == 1) {
            action = 0;
            mIgnoreNextBtrig = false;
            mTimeHeld = 0;
            mButtonPressed = false;
        } else if (rawButton == 0) {
            // Only the press going on right now is ignored. Up and nothing
            // ignored: drop it, or it eats the next real press.
            mIgnoreNextBtrig = false;
        }
    }
    if (mKind == Kind::Triggered) {
        if (action == 1) {
            mButtonPulseTime = NowMs();
            mBState = 1;
        }
        if (mBState == 1 && NowMs() - mButtonPulseTime > mOutputPeriod) mBState = 0;
    } else if (mKind == Kind::Latching) {
        mBState = action == 1 ? 1 : 0;
    } else if (mKind == Kind::Momentary) {
        mBState = rawButton == 1 ? 1 : 0;
    } else if (mKind == Kind::Incremental) {
        if (action == 1) mBState = 1;
    }
}

void DigitalData::HandleGate() {
    if (mIsAlt) mIgnoreGate = true;
    if (mIgnoreGate) return;
    auto [rawGate, rawPrevGate] = GetRawValues(true);
    int action = GetAction(rawGate, rawPrevGate, true);
    if (mKind == Kind::Triggered) {
        if (action == 1) {
            mGatePulseTime = NowMs();
            mGState = 1;
        }
        if (mGState == 1 && NowMs() - mGatePulseTime > mOutputPeriod) mGState = 0;
    } else if (mKind == Kind::Latching) {
        mGState = action == 1 ? 1 : 0;
    } else if (mKind == Kind::Momentary) {
        mGState = rawGate == 1 ? 1 : 0;
    } else if (mKind == Kind::Incremental) {
        if (action == 1) mGState = 1;
    }
}

void DigitalData::HandleIncrementalValue() {
    int g = mGState, b = mBState;
    mGState = mBState = 0;
    if (g == 1 || b == 1) {
        if (mIncOrder == 0) {
            mState += 1;
            if (!(mState < mMaximum)) mState = 0;
        } else if (mIncOrder == 1) {
            mState -= 1;
            if (mState < 0) mState = mMaximum - 1;
        } else if (mIncOrder == 2) {
            mState = TheRandom().RandInt(0, static_cast<int>(mMaximum - 1));
        }
    }
    if (mState > mMaximum) mState = 0;
}

double DigitalData::GetValue() {
    mPrevState = mState;
    HandleButton();
    HandleGate();
    if (mGState == 1)
        mTrigSource = "gate";
    else if (mBState == 1)
        mTrigSource = "button";
    if (mKind == Kind::Incremental) {
        HandleIncrementalValue();
    } else if (mKind == Kind::Momentary || mKind == Kind::Triggered) {
        mState = (mGState == 1 || mBState == 1) ? 1 : 0;
    } else if (mKind == Kind::Latching) {
        if (mGState == 1 || mBState == 1) {
            mGState = mBState = 0;
            mState = mState == 1 ? 0 : 1;
        }
    }
    return mState;
}

double DigitalData::GetLedValue() {
    if (mKind == Kind::Latching || mKind == Kind::Momentary) mLedState = mState;
    if (mKind == Kind::Triggered) {
        if (mState == 1 && mPrevState == 0) {
            mLedPulseTime = NowMs();
            mLedState = 1;
        }
        if (mLedState == 1 && NowMs() - mLedPulseTime > mLedPeriod) mLedState = 0;
    }
    if (mKind == Kind::Incremental) {
        auto [rawGate, rawPrevGate] = GetRawValues(true, true);
        auto [rawButton, rawPrevButton] = GetRawValues(false, true);
        int baction = GetAction(rawButton, rawPrevButton, false);
        int gaction = GetAction(rawGate, rawPrevGate, true);
        if (baction == 1 || gaction == 1) {
            mLedPulseTime = NowMs();
            mLedState = 1;
        }
        if (mLedState == 1 && NowMs() - mLedPulseTime > mLedPeriod) mLedState = 0;
    }
    return mLedState;
}

}  // namespace neb

// A button and/or gate input as latching, triggered,
// momentary or incremental control, with long press and ignore rules.
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "controls/control.h"
#include "controls/inputs.h"

namespace neb {

constexpr int kDefaultOutputPeriod = 10;  // output to csound pulse in ms

class DigitalData : public InputData {
public:
    DigitalData(std::string aName, int aButtonGateMode, int aGatePin, int aButtonPin, ShiftRegister *aSr,
                std::string aMode = "latching", std::string aEdge = "falling", double aMaximum = 1,
                std::function<void()> aLongtouchCb = nullptr, int aIncOrder = 0, double aInitVal = 0);

    void SetIgnoreHid(bool aState) { mIgnoreButton = aState; }
    void SetIgnoreGate(bool aState) { mIgnoreGate = aState; }
    // The button as it is, also while a button combination hides it.
    void SetReadHidden(bool aState) { mReadHidden = aState; }
    void SetValue(double aVal) override { mState = aVal; }
    void SetIncOrder(int aVal) { mIncOrder = aVal; }
    void SetIgnoreNextButton() { mIgnoreNextBtrig = true; }
    void SetOutputPeriod(double aMs) { mOutputPeriod = aMs; }
    void SetMode(const std::string &aMode, const std::string &aEdge);
    std::string GetTrigSource() const { return mTrigSource; }
    int GetAction(int aState, int aPrevState, bool aGate) const;
    void UpdateLongPress(int aRawButton);
    std::pair<int, int> GetRawValues(bool aGate, bool aSkipUpdate = false);
    void HandleButton();
    void HandleGate();
    void HandleIncrementalValue();
    double GetValue() override;
    double GetLedValue();

    int mBState = 0, mGState = 0;
    int mGatePin, mButtonPin;
    double mPrevState, mState, mLedState;
    std::string mEdge, mMode;
    double mGatePulseTime, mButtonPulseTime, mLedPulseTime;
    double mMaximum;
    int mTimeHeld = 0;
    bool mButtonPressed = false;
    int mLongPressTime = 300;
    double mOutputPeriod = kDefaultOutputPeriod;
    int mLedPeriod = 40;
    bool mIgnoreNextBtrig;
    std::string mName;
    bool mIsAlt;
    std::function<void()> mLongtouchCb;
    int mIncOrder;
    bool mIgnoreButton = false, mIgnoreGate = false, mReadHidden = false;
    const char *mTrigSource = "button";
    // mode and edge as read every pass: set by SetKinds() from the texts.
    enum class Kind { Latching, Triggered, Momentary, Incremental, Other };
    enum class Source { Gpio, Sr, None, Unknown };
    Kind mKind = Kind::Other;
    bool mRising = false, mFalling = false;
    Source mGateSrc = Source::Unknown, mButtonSrc = Source::Unknown;

private:
    void SetKinds();
    ShiftRegister *mSr;
    std::unique_ptr<Switch> mGateSwitch, mButtonSwitch;
};

}  // namespace neb

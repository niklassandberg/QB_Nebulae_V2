// digitaldata.py: a button and/or gate input as latching, triggered,
// momentary or incremental control, with long press and ignore rules.
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "control.h"
#include "inputs.h"

namespace neb {

constexpr int kDefaultOutputPeriod = 10;  // output to csound pulse in ms

class DigitalData : public InputData {
public:
    DigitalData(std::string aName, int aButtonGateMode, int aGatePin, int aButtonPin, ShiftRegister *aSr,
                std::string aMode = "latching", std::string aEdge = "falling", double aMaximum = 1,
                std::function<void()> aLongtouchCb = nullptr, int aIncOrder = 0, double aInitVal = 0);

    void SetIgnoreHid(bool aState) { ignoreButton = aState; }
    void SetIgnoreGate(bool aState) { ignoreGate = aState; }
    // The button as it is, also while a button combination hides it.
    void SetReadHidden(bool aState) { readHidden = aState; }
    void SetValue(double aVal) override { state = aVal; }
    void SetIncOrder(int aVal) { incOrder = aVal; }
    void SetIgnoreNextButton() { ignoreNextBtrig = true; }
    void SetOutputPeriod(double aMs) { outputPeriod = aMs; }
    void SetMode(const std::string &aMode, const std::string &aEdge);
    std::string GetTrigSource() const { return trigSource; }
    int GetAction(int aState, int aPrevState, bool aGate) const;
    void UpdateLongPress(int aRawButton);
    std::pair<int, int> GetRawValues(bool aGate, bool aSkipUpdate = false);
    void HandleButton();
    void HandleGate();
    void HandleIncrementalValue();
    double GetValue() override;
    double GetLedValue();

    int bState = 0, gState = 0;
    int gatePin, buttonPin;
    double prevState, state, ledState;
    std::string edge, mode;
    double gatePulseTime, buttonPulseTime, ledPulseTime;
    double maximum;
    int timeHeld = 0;
    bool buttonPressed = false;
    int longPressTime = 300;
    double outputPeriod = kDefaultOutputPeriod;
    int ledPeriod = 40;
    bool ignoreNextBtrig;
    std::string name;
    bool isAlt;
    std::function<void()> longtouchCb;
    int incOrder;
    bool ignoreButton = false, ignoreGate = false, readHidden = false;
    const char *trigSource = "button";
    // mode and edge as read every pass: set by SetKinds() from the texts.
    enum class Kind { Latching, Triggered, Momentary, Incremental, Other };
    enum class Source { Gpio, Sr, None, Unknown };
    Kind kind = Kind::Other;
    bool rising = false, falling = false;
    Source gateSrc = Source::Unknown, buttonSrc = Source::Unknown;

private:
    void SetKinds();
    ShiftRegister *mSr;
    std::unique_ptr<Switch> mGateSwitch, mButtonSwitch;
};

}  // namespace neb

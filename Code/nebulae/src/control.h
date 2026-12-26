// control.py: the knob/CV (AdcData), encoder+CV (HybridData), fixed
// (StaticData) and digital inputs behind one ControlChannel, and CommChannel
// for values Csound sends back.
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "inputs.h"
#include "nebio_api.h"
#include "textnum.h"

namespace neb {

class DigitalData;

constexpr int kButtonGateGpio = 0;
constexpr int kButtonSrGateGpio = 1;
constexpr int kButtonGateSr = 2;
constexpr int kButtonGpioGateSr = 3;
constexpr int kButtonGpioGateNone = 4;
constexpr int kButtonSrGateNone = 5;

// Filter coefficients from ./nebulae.opt [filterCoeff], read once like the
// module-level code of control.py; reloadDefaults() reads them again.
struct ControlDefaults {
    double smooth = 0.33, hybrid = 0.43, pitch = 0.95, start = 0.95;
};
const ControlDefaults &TheControlDefaults();
void ReloadControlDefaults(const std::string &aOptPath = "./nebulae.opt");

// Where ControlChannel.gatherOffset() reads the CV offsets.
extern std::string gCalibrationPath;

double AddHysteresis(double aCur, double aNewVal, double aDistance);

class InputData {
public:
    virtual ~InputData() = default;
    virtual double GetValue() = 0;
    virtual void SetValue(double aV) = 0;
};

class AdcData : public InputData {
public:
    AdcData(int aPotChannel, int aCvChannel, std::string aName, double aMinimum, double aMaximum,
            double aInitVal = 0.0);
    void SetIgnoreHid(bool aState) { ignoringPot = aState; }
    static double ConvertRawCv(double aCvIn) { return ((4095 - aCvIn) - 2047) / 2047.0; }
    void SetResistVal(double aValue) { resistingChange = true; resistVal = aValue; }
    void ClearResistVal() { resistingChange = false; }
    bool IsResisting() const { return resistingChange; }
    double GetRawPotValue() const { return rawPot; }
    double GetRawCvValue() const { return rawCv; }
    double GetPotValue() const { return filtPotVal; }
    double GetCvValue() const { return rawCv - cvOffset; }
    double GetValue() override;
    double GetCv();
    double GetPot();
    double ClipControl(double aVal) const;
    void SetCvOffset(double aValue) { cvOffset = aValue; }
    void SetValue(double aVal) override { staticPot = aVal; SetResistVal(aVal); }

    std::string name;
    double minimum, maximum, range, curVal;
    double cvOffset = 0.011;
    int potChannel, cvChannel;
    double rawPot, rawCv, staticPot, resistVal = 0.0;
    bool resistingChange = false, ignoringPot = false;
    double filtPotVal = 0.0, filtCVVal = 0.0;
    double smoothCoeff, hystAmt = 0.002;
    bool stablized = true;
    double stableDelta = 0.0;
    double lastIn = 0.0;

private:
    const int *mCodes = nullptr;  // nebio::adc_codes(), filled by every snapshot
    int mPotIndex = 0, mCvIndex = 0;
};

class StaticData : public InputData {
public:
    explicit StaticData(double aInit) : curVal(aInit) {}
    double GetValue() override { return curVal; }
    void SetValue(double aV) override { curVal = aV; }
    double curVal;
};

class HybridData : public InputData {
public:
    HybridData(int aChannel, std::string aName, double aMinimum, double aMaximum, double aInitVal);
    double GetValue() override;
    void SetCvOffset(double aValue) { offset = aValue; }
    void SetIgnoreHid(bool aState) { ignoreEnc = aState; }
    void SetValue(double aValue) override {
        if (!ignoreEnc) staticVal = aValue;
    }
    double GetStaticVal() const { return staticVal; }
    double GetRawCvValue() const { return rawCv; }
    double GetCvValue() const { return rawCv - offset; }

    std::string name;
    double init, curVal, hystVal, minimum, maximum, range;
    double offset, scaling, filtCoeff;
    int channel;
    double analogVal = 0.0, filtVal = 0.0;
    double rawCv = 0.0;
    double stableDelta = 0.0;
    bool stablized = true;
    double lastIn = 0.0;
    double staticVal;
    bool ignoreEnc = false;

private:
    const int *mCodes = nullptr;
    int mCvIndex = 0;
};

// rawencoder: sclang owns the value and LEDs; this only switches the routing.
class RawEncoderData : public InputData {
public:
    explicit RawEncoderData(std::string aName) : name(std::move(aName)) {}
    void SetActive(bool aState);
    double GetValue() override { return 0.0; }
    void SetValue(double) override {}
    void SetIgnoreHid(bool) {}
    std::string name;
};

// One value Csound sends back.
class CommChannel {
public:
    CommChannel(Csound *aCsound, std::string aName);
    void Update();
    double GetState() const { return state; }
    bool RisingEdge() const { return state == 1 && prevState == 0; }
    bool FallingEdge() const { return state == 0 && prevState == 1; }
    void ClearState();

    double prevState = 0.0, state = 0.0;
    bool risingEdgeFlag = false;

private:
    Csound *mCsound;
    std::string mName;
    double *mChannel = nullptr;
};

// ControlChannel's keyword arguments.
struct ControlOptions {
    int dataChannel = -1;
    ShiftRegister *sr = nullptr;
    int gatePin = -1, buttonPin = -1;
    std::optional<std::vector<std::string>> config;  // {mode, edge}; none: latching, falling
    double minimum = 0.0, maximum = 1.0;
    int cvchn = -2;
    std::function<void()> longtouchCb;
};

// One control: its input and the Csound channel it writes.
class ControlChannel {
public:
    using Options = ControlOptions;
    ControlChannel(Csound *aCsound, std::string aName, double aInit = 0.0, std::string aSource = "static",
                   Options aOpt = Options());
    ~ControlChannel();

    void SetValue(double aVal);
    double GetValue() const { return curVal; }
    double GetPrevValue() const { return prevVal; }
    // None (nullopt) for a source that has none.
    std::optional<double> GetPotValue();
    std::optional<double> GetRawCvValue();
    std::optional<double> GetCvValue();
    std::optional<double> GetStaticVal();
    void SetCvOffset(double aValue);
    void SetIgnoreNextButton();
    void SetOutputPeriod(double aMs);
    void SetMode(const std::string &aMode, const std::string &aEdge);
    void SetModeChangeValue(double aValueToResist);
    void ClearResistVal();
    bool IsResisting();
    bool HasChanged() const { return curVal != prevVal; }
    void SetIgnoreHid(bool aState);
    void SetIgnoreGate(bool aState);
    std::string GetTrigSource();
    void MuteCSound(bool aState) { muteCsound = aState; }
    bool IsCSoundMuted() const { return muteCsound; }
    double GetLedValue();
    double GatherOffset(const std::string &aName);
    void Update();
    double ChannelValue() const;  // channel[0]

    // source as read every pass, in the order KindOf() knows the names.
    enum class Kind { Analog, Static, Digital, Hybrid, RawEncoder, Other };
    const std::string name, source;
    const Kind kind;
    double curVal, prevVal;
    bool muteCsound = false;

    AdcData *Adc() const { return dynamic_cast<AdcData *>(mInput.get()); }
    HybridData *Hybrid() const { return dynamic_cast<HybridData *>(mInput.get()); }
    DigitalData *Digital() const;
    RawEncoderData *Raw() const { return dynamic_cast<RawEncoderData *>(mInput.get()); }

private:
    InputData &Input();  // PyError AttributeError: no input for this source
    void WriteChannel();

    Csound *mCsound;
    double *mChannel = nullptr;
    double mDummy = 0.0;  // channel[0] without Csound
    std::unique_ptr<InputData> mInput;
};

}  // namespace neb

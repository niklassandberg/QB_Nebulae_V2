// The knob/CV (AdcData), encoder+CV (HybridData), fixed
// (StaticData) and digital inputs behind one ControlChannel, and CommChannel
// for values Csound sends back.
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "controls/inputs.h"
#include "host/nebio_api.h"
#include "util/textnum.h"

namespace neb {

class DigitalData;

constexpr int kButtonGateGpio = 0;
constexpr int kButtonSrGateGpio = 1;
constexpr int kButtonGateSr = 2;
constexpr int kButtonGpioGateSr = 3;
constexpr int kButtonGpioGateNone = 4;
constexpr int kButtonSrGateNone = 5;

// Filter coefficients from ./nebulae.opt [filterCoeff], read once at start;
// ReloadDefaults() reads them again.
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
    void SetIgnoreHid(bool aState) { mIgnoringPot = aState; }
    static double ConvertRawCv(double aCvIn) { return ((4095 - aCvIn) - 2047) / 2047.0; }
    void SetResistVal(double aValue) { mResistingChange = true; mResistVal = aValue; }
    void ClearResistVal() { mResistingChange = false; }
    bool IsResisting() const { return mResistingChange; }
    double GetRawPotValue() const { return mRawPot; }
    double GetRawCvValue() const { return mRawCv; }
    double GetPotValue() const { return mFiltPotVal; }
    double GetCvValue() const { return mRawCv - mCvOffset; }
    double GetValue() override;
    double GetCv();
    double GetPot();
    double ClipControl(double aVal) const;
    void SetCvOffset(double aValue) { mCvOffset = aValue; }
    void SetValue(double aVal) override { mStaticPot = aVal; SetResistVal(aVal); }

    std::string mName;
    double mMinimum, mMaximum, mRange, mCurVal;
    double mCvOffset = 0.011;
    int mPotChannel, mCvChannel;
    double mRawPot, mRawCv, mStaticPot, mResistVal = 0.0;
    bool mResistingChange = false, mIgnoringPot = false;
    double mFiltPotVal = 0.0, mFiltCvVal = 0.0;
    double mSmoothCoeff, mHystAmt = 0.002;
    bool mStablized = true;
    double mStableDelta = 0.0;
    double mLastIn = 0.0;

private:
    const int *mCodes = nullptr;  // nebio::adc_codes(), filled by every snapshot
    int mPotIndex = 0, mCvIndex = 0;
};

class StaticData : public InputData {
public:
    explicit StaticData(double aInit) : mCurVal(aInit) {}
    double GetValue() override { return mCurVal; }
    void SetValue(double aV) override { mCurVal = aV; }
    double mCurVal;
};

class HybridData : public InputData {
public:
    HybridData(int aChannel, std::string aName, double aMinimum, double aMaximum, double aInitVal);
    double GetValue() override;
    void SetCvOffset(double aValue) { mOffset = aValue; }
    void SetIgnoreHid(bool aState) { mIgnoreEnc = aState; }
    void SetValue(double aValue) override {
        if (!mIgnoreEnc) mStaticVal = aValue;
    }
    double GetStaticVal() const { return mStaticVal; }
    double GetRawCvValue() const { return mRawCv; }
    double GetCvValue() const { return mRawCv - mOffset; }

    std::string mName;
    double mInit, mCurVal, mHystVal, mMinimum, mMaximum, mRange;
    double mOffset, mScaling, mFiltCoeff;
    int mChannel;
    double mAnalogVal = 0.0, mFiltVal = 0.0;
    double mRawCv = 0.0;
    double mStableDelta = 0.0;
    bool mStablized = true;
    double mLastIn = 0.0;
    double mStaticVal;
    bool mIgnoreEnc = false;

private:
    const int *mCodes = nullptr;
    int mCvIndex = 0;
};

// rawencoder: sclang owns the value and LEDs; this only switches the routing.
class RawEncoderData : public InputData {
public:
    explicit RawEncoderData(std::string aName) : mName(std::move(aName)) {}
    void SetActive(bool aState);
    double GetValue() override { return 0.0; }
    void SetValue(double) override {}
    void SetIgnoreHid(bool) {}
    std::string mName;
};

// One value Csound sends back.
class CommChannel {
public:
    CommChannel(Csound *aCsound, std::string aName);
    // Its channel in this Csound (nullptr: none).
    void Attach(Csound *aCsound);
    void Update();
    double GetState() const { return mState; }
    bool RisingEdge() const { return mState == 1 && mPrevState == 0; }
    bool FallingEdge() const { return mState == 0 && mPrevState == 1; }
    void ClearState();

    double mPrevState = 0.0, mState = 0.0;
    bool mRisingEdgeFlag = false;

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

    // Its channel in this Csound (nullptr: none), the value written at once.
    void Attach(Csound *aCsound);
    void SetValue(double aVal);
    double GetValue() const { return mCurVal; }
    double GetPrevValue() const { return mPrevVal; }
    // nullopt for a source that has none.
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
    bool HasChanged() const { return mCurVal != mPrevVal; }
    void SetIgnoreHid(bool aState);
    void SetIgnoreGate(bool aState);
    std::string GetTrigSource();
    void MuteCSound(bool aState) { mMuteCsound = aState; }
    bool IsCSoundMuted() const { return mMuteCsound; }
    double GetLedValue();
    double GatherOffset(const std::string &aName);
    void Update();
    double ChannelValue() const;  // channel[0]

    // source as read every pass, in the order KindOf() knows the names.
    enum class Kind { Analog, Static, Digital, Hybrid, RawEncoder, Other };
    const std::string mName, mSource;
    const Kind mKind;
    double mCurVal, mPrevVal;
    bool mMuteCsound = false;

    AdcData *Adc() const { return dynamic_cast<AdcData *>(mInput.get()); }
    HybridData *Hybrid() const { return dynamic_cast<HybridData *>(mInput.get()); }
    DigitalData *Digital() const;
    RawEncoderData *Raw() const { return dynamic_cast<RawEncoderData *>(mInput.get()); }

private:
    InputData &Input();  // NEB_ASSERT: no input for this source
    void WriteChannel();

    Csound *mCsound;
    double *mChannel = nullptr;
    double mDummy = 0.0;  // channel[0] without Csound
    std::unique_ptr<InputData> mInput;
};

}  // namespace neb

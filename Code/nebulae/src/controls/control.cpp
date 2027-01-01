#include "controls/control.h"
#include "util/nebassert.h"

#include "util/fastmath.h"

#include <cmath>
#include <fstream>

#include "config/nconfig.h"
#include "controls/digitaldata.h"
#include "host/nebio.h"
#include "util/classlogger.h"
#include "util/textfile.h"

namespace neb {

namespace {
ControlDefaults gDefaults;
bool gDefaultsRead = false;

// SPEED_SNAP / PITCH_SNAP: HybridData snaps speed to these factors and pitch
// to whole octaves (within a tolerance). Speed as (positive, negative) pairs.
const double kSpeedFactors[] = {0.0, 0.125, 0.25, 0.5, 1.0, 2.0, 4.0};
const double kPitchSnap[] = {0.0, 0.2, 0.4, 0.6, 0.8, 1.0};

Logger &ControlLog() {
    static Logger sLog("ControlChannel");
    return sLog;
}
}  // namespace

std::string gCalibrationPath = "/home/alarm/QB_Nebulae_V2/Code/misc/calibration_data.txt";

void ReloadControlDefaults(const std::string &aOptPath) {
    NConfig config(aOptPath);
    if (!config.Error().empty())
        NLOG(ControlLog(), ERROR, "%s: %s, the default filters", aOptPath.c_str(), config.Error().c_str());
    auto coeff = [&](const char *aVar, double aDef) {
        auto text = config.GetValue("filterCoeff", aVar);
        auto f = text ? ParseDouble(*text) : std::nullopt;
        if (text && !f) NLOG(ControlLog(), ERROR, "filterCoeff %s: not a number, %g", aVar, aDef);
        return f.value_or(aDef);
    };
    ControlDefaults d;
    d.smooth = coeff("analog", 0.33);
    d.hybrid = coeff("hybrid", 0.43);
    d.pitch = coeff("pitch", 0.95);
    d.start = coeff("start", 0.95);
    gDefaults = d;
    gDefaultsRead = true;
}

const ControlDefaults &TheControlDefaults() {
    if (!gDefaultsRead) ReloadControlDefaults();
    return gDefaults;
}

double AddHysteresis(double aCur, double aNewVal, double aDistance) {
    if (aCur + aDistance < aNewVal || aCur - aDistance > aNewVal) return aNewVal;
    return aCur;
}

// ---- AdcData ---------------------------------------------------------------

// Where a chip's channel is in nebio::adc_codes().
static int AdcIndex(int aDevice, int aChannel) {
    NEB_ASSERT(0 <= aChannel && aChannel <= 7, "ADC channel %d, not 0-7", aChannel);
    return aDevice * 8 + aChannel;
}

AdcData::AdcData(int aPot, int aCv, std::string aName, double aMinimum, double aMaximum, double aInitVal)
    : mName(std::move(aName)), mMinimum(aMinimum), mMaximum(aMaximum), mPotChannel(aPot), mCvChannel(aCv) {
    mRange = mMaximum - mMinimum;
    mCurVal = mMinimum;
    mRawPot = mRawCv = mStaticPot = aInitVal;
    mSmoothCoeff = TheControlDefaults().smooth;
    if (mPotChannel >= 0) {
        nebio::Inputs();
        mCodes = nebio::AdcCodes();
        mPotIndex = AdcIndex(nebio::kAdcPot, mPotChannel);
    }
    if (mCvChannel >= 0) {
        nebio::Inputs();
        mCodes = nebio::AdcCodes();
        mCvIndex = AdcIndex(nebio::kAdcCv, mCvChannel);
    }
    if (mName == "start") mSmoothCoeff = TheControlDefaults().start;
}

double AdcData::GetValue() {
    double cv = GetCv();
    double pot = GetPot();
    double tempRnd = RoundDecimals<4>(cv + pot);
    double tempHyst = AddHysteresis(mCurVal, tempRnd, mHystAmt);
    if (mStablized) {
        if (std::fabs(tempHyst - mCurVal) > 0.01) mStablized = false;
    } else {
        if (std::fabs(mStableDelta) < 0.005)
            mStablized = true;
        else
            mCurVal = ClipControl(tempHyst);
    }
    mStableDelta = (tempRnd - mLastIn) + (0.99 * mStableDelta);
    mLastIn = tempRnd;
    return mCurVal;
}

double AdcData::GetCv() {
    double tempCv;
    if (mCvChannel >= 0) {
        int code = mCodes[mCvIndex];
        tempCv = ((4095.0 - code) - 2047.0) / 2047.0;
        mRawCv = tempCv;
        tempCv -= mCvOffset;
    } else {
        tempCv = 0.0;
    }
    mFiltCvVal += mSmoothCoeff * (tempCv - mFiltCvVal);
    return mFiltCvVal;
}

double AdcData::GetPot() {
    if (mPotChannel < 0) return 0.0;
    int code = mCodes[mPotIndex];
    double tempPot = (code >> 3) / 511.0;
    mRawPot = tempPot;
    mFiltPotVal += mSmoothCoeff * (tempPot - mFiltPotVal);
    double pot;
    if (mResistingChange) {
        double tempHyst = AddHysteresis(mResistVal, mRawPot, 0.1);
        if (tempHyst != mResistVal) {
            mResistingChange = false;
            mResistVal = mRawPot;
        }
        pot = mStaticPot;
    } else if (!mIgnoringPot) {
        pot = mFiltPotVal;
        mStaticPot = pot;
    } else {
        pot = mStaticPot;
    }
    return pot;
}

double AdcData::ClipControl(double aVal) const {
    if (aVal < mMinimum + mHystAmt * 4) aVal = mMinimum;
    if (aVal > mMaximum - mHystAmt * 4) aVal = mMaximum;
    return aVal;
}

// ---- HybridData ------------------------------------------------------------

HybridData::HybridData(int aChannel, std::string aName, double aMinimum, double aMaximum, double aInitVal)
    : mName(std::move(aName)), mInit(aInitVal), mCurVal(aInitVal), mHystVal(aInitVal), mChannel(aChannel),
      mStaticVal(aInitVal) {
    if (mName == "pitch") {
        mMinimum = -0.30;
        mMaximum = 1.30;
        mOffset = 0.0270;  // Rev 9 post cap
        mScaling = 0.8685; // Rev13
        mFiltCoeff = TheControlDefaults().pitch;
    } else {
        mMinimum = aMinimum;
        mMaximum = aMaximum;
        mScaling = 1.0;
        mOffset = -0.0049;
        mFiltCoeff = TheControlDefaults().hybrid;
    }
    mRange = mMaximum - mMinimum;
    if (mChannel >= 0) {
        nebio::Inputs();
        mCodes = nebio::AdcCodes();
        mCvIndex = AdcIndex(nebio::kAdcCv, mChannel);
    }
}

double HybridData::GetValue() {
    const double kHyst = 0.001;
    double tempAnalog;
    if (mChannel >= 0) {
        int code = mCodes[mCvIndex];
        tempAnalog = ((1.0 - (code / 4095.0)) * mRange) + mMinimum;
        tempAnalog *= mScaling;
        mRawCv = tempAnalog;
    } else {
        tempAnalog = 0.0;
        mFiltVal = 0.0;
    }
    if (mName == "speed") {
        tempAnalog = (tempAnalog * 2.0) - 1.0;
        mRawCv = tempAnalog;
    }
    if (mChannel >= 0) {
        mFiltVal += mFiltCoeff * (tempAnalog - mFiltVal);
        mAnalogVal = mFiltVal - mOffset;
        mHystVal = AddHysteresis(mHystVal, mAnalogVal, kHyst);
        double tempRnd = RoundDecimals<4>(mHystVal + mStaticVal);
        const double tolerance = 0.00208;
        if (mName == "speed") {
            for (double f : kSpeedFactors) {
                double pos = (f + 4.0) / 8.0, neg = ((-1.0 * f) + 4.0) / 8.0;
                if (tempRnd < pos + tolerance && tempRnd > pos - tolerance) tempRnd = pos;
                if (tempRnd < neg + tolerance && tempRnd > neg - tolerance) tempRnd = neg;
            }
        } else if (mName == "pitch") {
            for (double octave : kPitchSnap)
                if (tempRnd < octave + tolerance && tempRnd > octave - tolerance) tempRnd = octave;
        }
        if (mStablized) {
            if (std::fabs(tempRnd - mCurVal) > 0.005) mStablized = false;
        } else {
            if (std::fabs(mStableDelta) < 0.005) mStablized = true;
            mCurVal = tempRnd;
        }
        mStableDelta = (tempRnd - mLastIn) + (0.99 * mStableDelta);
        mLastIn = tempRnd;
    } else {
        mCurVal = mStaticVal;
    }
    if (mCurVal > mMaximum)
        mCurVal = mMaximum;
    else if (mCurVal < mMinimum)
        mCurVal = mMinimum;
    return mCurVal;
}

void RawEncoderData::SetActive(bool aState) { nebio::EncoderSetRaw(mName, aState); }

// ---- CommChannel -----------------------------------------------------------

CommChannel::CommChannel(Csound *aCsound, std::string aName) : mName(std::move(aName)) { Attach(aCsound); }

void CommChannel::Attach(Csound *aCsound) {
    mCsound = aCsound;
    mChannel = mCsound ? mCsound->ChannelPtr(mName, kCsoundControlChannel | kCsoundOutputChannel) : nullptr;
}

void CommChannel::Update() {
    if (!mChannel) return;
    mPrevState = mState;
    mState = mChannel[0];
    mRisingEdgeFlag = mState > 0.0 && mPrevState < 1.0;
}

void CommChannel::ClearState() {
    if (mChannel && mState == 1) {
        mState = 0;
        mCsound->SetControlChannel(mName, mState);
    }
}

// ---- ControlChannel --------------------------------------------------------

static ControlChannel::Kind KindOf(const std::string &aSource) {
    static const char *const kNames[] = {"analog", "static", "digital", "hybrid", "rawencoder"};
    for (int k = 0; k < 5; ++k)
        if (aSource == kNames[k]) return static_cast<ControlChannel::Kind>(k);
    return ControlChannel::Kind::Other;
}

ControlChannel::ControlChannel(Csound *aCsound, std::string aName, double aInit, std::string aSource, Options aOpt)
    : mName(std::move(aName)), mSource(std::move(aSource)), mKind(KindOf(mSource)) {
    nebio::Inputs();
    mCurVal = mPrevVal = aInit;
    Attach(aCsound);
    std::string mode = "latching", edge = "falling";
    if (aOpt.config) {
        mode = aOpt.config->at(0);
        edge = aOpt.config->at(1);
    }
    int cvchn = aOpt.cvchn == -2 ? aOpt.dataChannel : aOpt.cvchn;
    if (mKind == Kind::Analog) {
        mInput = std::make_unique<AdcData>(aOpt.dataChannel, cvchn, mName, aOpt.minimum, aOpt.maximum, aInit);
    } else if (mKind == Kind::Static) {
        mInput = std::make_unique<StaticData>(mCurVal);
    } else if (mKind == Kind::Digital) {
        if (aOpt.sr)
            mInput = std::make_unique<DigitalData>(mName, aOpt.dataChannel, aOpt.gatePin, aOpt.buttonPin, aOpt.sr,
                                                   mode, edge, aOpt.maximum, aOpt.longtouchCb, 0, aInit);
    } else if (mKind == Kind::Hybrid) {
        mInput = std::make_unique<HybridData>(aOpt.dataChannel, mName, aOpt.minimum, aOpt.maximum, mCurVal);
    } else if (mKind == Kind::RawEncoder) {
        mInput = std::make_unique<RawEncoderData>(mName);
    }
    if (mKind == Kind::Analog || mKind == Kind::Hybrid) SetCvOffset(GatherOffset(mName));
}

ControlChannel::~ControlChannel() = default;

DigitalData *ControlChannel::Digital() const { return dynamic_cast<DigitalData *>(mInput.get()); }

InputData &ControlChannel::Input() {
    NEB_ASSERT(mInput, "channel %s has no input", mName.c_str());
    return *mInput;
}

void ControlChannel::Attach(Csound *aCsound) {
    mCsound = aCsound;
    mChannel = mCsound ? mCsound->ChannelPtr(mName, kCsoundControlChannel | kCsoundInputChannel) : nullptr;
    WriteChannel();
}

void ControlChannel::WriteChannel() {
    if (mCsound)
        mChannel[0] = mCurVal;
    else
        mDummy = mCurVal;
}

double ControlChannel::ChannelValue() const { return mCsound ? mChannel[0] : mDummy; }

void ControlChannel::SetValue(double aVal) {
    Input().SetValue(aVal);
    mCurVal = Input().GetValue();
    if (!mMuteCsound) WriteChannel();
}

std::optional<double> ControlChannel::GetPotValue() {
    if (mKind == Kind::Analog) return static_cast<AdcData &>(Input()).GetPotValue();
    return std::nullopt;
}

std::optional<double> ControlChannel::GetRawCvValue() {
    if (mKind == Kind::Analog) return static_cast<AdcData &>(Input()).GetRawCvValue();
    if (mKind == Kind::Hybrid) return static_cast<HybridData &>(Input()).GetRawCvValue();
    return std::nullopt;
}

std::optional<double> ControlChannel::GetCvValue() {
    if (mKind == Kind::Analog) return static_cast<AdcData &>(Input()).GetCvValue();
    if (mKind == Kind::Hybrid) return static_cast<HybridData &>(Input()).GetCvValue();
    return std::nullopt;
}

std::optional<double> ControlChannel::GetStaticVal() {
    if (mKind == Kind::Hybrid) return static_cast<HybridData &>(Input()).GetStaticVal();
    return std::nullopt;
}

void ControlChannel::SetCvOffset(double aValue) {
    if (mKind == Kind::Hybrid) static_cast<HybridData &>(Input()).SetCvOffset(aValue);
    else if (mKind == Kind::Analog) static_cast<AdcData &>(Input()).SetCvOffset(aValue);
}

void ControlChannel::SetIgnoreNextButton() {
    if (mKind == Kind::Digital) static_cast<DigitalData &>(Input()).SetIgnoreNextButton();
}

void ControlChannel::SetOutputPeriod(double aMs) {
    if (mKind == Kind::Digital) static_cast<DigitalData &>(Input()).SetOutputPeriod(aMs);
}

void ControlChannel::SetMode(const std::string &aMode, const std::string &aEdge) {
    if (mKind == Kind::Digital) static_cast<DigitalData &>(Input()).SetMode(aMode, aEdge);
}

void ControlChannel::SetModeChangeValue(double aV) {
    if (mKind == Kind::Analog) static_cast<AdcData &>(Input()).SetResistVal(aV);
}

void ControlChannel::ClearResistVal() {
    if (mKind == Kind::Analog) static_cast<AdcData &>(Input()).ClearResistVal();
}

bool ControlChannel::IsResisting() {
    if (mKind == Kind::Analog) return static_cast<AdcData &>(Input()).IsResisting();
    return false;
}

void ControlChannel::SetIgnoreHid(bool aState) {
    if (mKind == Kind::Analog) static_cast<AdcData &>(Input()).SetIgnoreHid(aState);
    else if (mKind == Kind::Digital) static_cast<DigitalData &>(Input()).SetIgnoreHid(aState);
    else if (mKind == Kind::Hybrid) static_cast<HybridData &>(Input()).SetIgnoreHid(aState);
}

void ControlChannel::SetIgnoreGate(bool aState) {
    if (mKind == Kind::Digital) static_cast<DigitalData &>(Input()).SetIgnoreGate(aState);
}

std::string ControlChannel::GetTrigSource() {
    if (mKind == Kind::Digital) return static_cast<DigitalData &>(Input()).GetTrigSource();
    return "none";
}

double ControlChannel::GetLedValue() {
    if (mKind == Kind::Digital) return static_cast<DigitalData &>(Input()).GetLedValue();
    return mCurVal;
}

// Lines "<name>,<offset>"; every line starting with name counts (so "speed"
// also reads "speed_alt,..."), the last one wins. A line without a comma ends
// the reading.
double ControlChannel::GatherOffset(const std::string &aName) {
    double val = 0.0;
    auto lines = textfile::Lines(gCalibrationPath);
    if (!lines) {
        NLOG(ControlLog(), ERROR, "No file: %s", gCalibrationPath.c_str());
        return val;
    }
    for (std::string line : *lines) {
        if (!line.empty() && line.back() == '\n') line.pop_back();
        if (line.compare(0, aName.size(), aName) != 0) continue;
        size_t comma = line.find(',');
        if (comma == std::string::npos) {
            NLOG(ControlLog(), ERROR, "No file: %s", gCalibrationPath.c_str());
            return val;
        }
        size_t next = line.find(',', comma + 1);
        std::string field = line.substr(comma + 1, next == std::string::npos ? std::string::npos : next - comma - 1);
        auto v = ParseDouble(field);
        if (v)
            val = *v;
        else
            NLOG(ControlLog(), ERROR, "list value is not a floating point number:%s", field.c_str());
    }
    return val;
}

void ControlChannel::Update() {
    double val = Input().GetValue();
    mPrevVal = mCurVal;
    mCurVal = val;
    if (!mMuteCsound) WriteChannel();
}

}  // namespace neb

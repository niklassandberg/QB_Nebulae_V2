#include "control.h"

#include "fastmath.h"

#include <cmath>
#include <fstream>

#include "classlogger.h"
#include "digitaldata.h"
#include "nconfig.h"
#include "nebio.h"
#include "textfile.h"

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
    if (!(0 <= aChannel && aChannel <= 7)) throw PyError("AssertionError", "ADC number must be a value of 0-7!");
    return aDevice * 8 + aChannel;
}

AdcData::AdcData(int aPot, int aCv, std::string aName, double aMinimum, double aMaximum, double aInitVal)
    : name(std::move(aName)), minimum(aMinimum), maximum(aMaximum), potChannel(aPot), cvChannel(aCv) {
    range = maximum - minimum;
    curVal = minimum;
    rawPot = rawCv = staticPot = aInitVal;
    smoothCoeff = TheControlDefaults().smooth;
    if (potChannel >= 0) {
        nebio::Inputs();
        mCodes = nebio::adc_codes();
        mPotIndex = AdcIndex(nebio::kAdcPot, potChannel);
    }
    if (cvChannel >= 0) {
        nebio::Inputs();
        mCodes = nebio::adc_codes();
        mCvIndex = AdcIndex(nebio::kAdcCv, cvChannel);
    }
    if (name == "start") smoothCoeff = TheControlDefaults().start;
}

double AdcData::GetValue() {
    double cv = GetCv();
    double pot = GetPot();
    double temp_rnd = RoundDecimals<4>(cv + pot);
    double temp_hyst = AddHysteresis(curVal, temp_rnd, hystAmt);
    if (stablized) {
        if (std::fabs(temp_hyst - curVal) > 0.01) stablized = false;
    } else {
        if (std::fabs(stableDelta) < 0.005)
            stablized = true;
        else
            curVal = ClipControl(temp_hyst);
    }
    stableDelta = (temp_rnd - lastIn) + (0.99 * stableDelta);
    lastIn = temp_rnd;
    return curVal;
}

double AdcData::GetCv() {
    double temp_cv;
    if (cvChannel >= 0) {
        int code = mCodes[mCvIndex];
        temp_cv = ((4095.0 - code) - 2047.0) / 2047.0;
        rawCv = temp_cv;
        temp_cv -= cvOffset;
    } else {
        temp_cv = 0.0;
    }
    filtCVVal += smoothCoeff * (temp_cv - filtCVVal);
    return filtCVVal;
}

double AdcData::GetPot() {
    if (potChannel < 0) return 0.0;
    int code = mCodes[mPotIndex];
    double temp_pot = (code >> 3) / 511.0;
    rawPot = temp_pot;
    filtPotVal += smoothCoeff * (temp_pot - filtPotVal);
    double pot;
    if (resistingChange) {
        double temp_hyst = AddHysteresis(resistVal, rawPot, 0.1);
        if (temp_hyst != resistVal) {
            resistingChange = false;
            resistVal = rawPot;
        }
        pot = staticPot;
    } else if (!ignoringPot) {
        pot = filtPotVal;
        staticPot = pot;
    } else {
        pot = staticPot;
    }
    return pot;
}

double AdcData::ClipControl(double aVal) const {
    if (aVal < minimum + hystAmt * 4) aVal = minimum;
    if (aVal > maximum - hystAmt * 4) aVal = maximum;
    return aVal;
}

// ---- HybridData ------------------------------------------------------------

HybridData::HybridData(int aChannel, std::string aName, double aMinimum, double aMaximum, double aInitVal)
    : name(std::move(aName)), init(aInitVal), curVal(aInitVal), hystVal(aInitVal), channel(aChannel),
      staticVal(aInitVal) {
    if (name == "pitch") {
        minimum = -0.30;
        maximum = 1.30;
        offset = 0.0270;  // Rev 9 post cap
        scaling = 0.8685; // Rev13
        filtCoeff = TheControlDefaults().pitch;
    } else {
        minimum = aMinimum;
        maximum = aMaximum;
        scaling = 1.0;
        offset = -0.0049;
        filtCoeff = TheControlDefaults().hybrid;
    }
    range = maximum - minimum;
    if (channel >= 0) {
        nebio::Inputs();
        mCodes = nebio::adc_codes();
        mCvIndex = AdcIndex(nebio::kAdcCv, channel);
    }
}

double HybridData::GetValue() {
    const double hyst_amt = 0.001;
    double temp_analog;
    if (channel >= 0) {
        int code = mCodes[mCvIndex];
        temp_analog = ((1.0 - (code / 4095.0)) * range) + minimum;
        temp_analog *= scaling;
        rawCv = temp_analog;
    } else {
        temp_analog = 0.0;
        filtVal = 0.0;
    }
    if (name == "speed") {
        temp_analog = (temp_analog * 2.0) - 1.0;
        rawCv = temp_analog;
    }
    if (channel >= 0) {
        filtVal += filtCoeff * (temp_analog - filtVal);
        analogVal = filtVal - offset;
        hystVal = AddHysteresis(hystVal, analogVal, hyst_amt);
        double temp_rnd = RoundDecimals<4>(hystVal + staticVal);
        const double tolerance = 0.00208;
        if (name == "speed") {
            for (double f : kSpeedFactors) {
                double pos = (f + 4.0) / 8.0, neg = ((-1.0 * f) + 4.0) / 8.0;
                if (temp_rnd < pos + tolerance && temp_rnd > pos - tolerance) temp_rnd = pos;
                if (temp_rnd < neg + tolerance && temp_rnd > neg - tolerance) temp_rnd = neg;
            }
        } else if (name == "pitch") {
            for (double octave : kPitchSnap)
                if (temp_rnd < octave + tolerance && temp_rnd > octave - tolerance) temp_rnd = octave;
        }
        if (stablized) {
            if (std::fabs(temp_rnd - curVal) > 0.005) stablized = false;
        } else {
            if (std::fabs(stableDelta) < 0.005) stablized = true;
            curVal = temp_rnd;
        }
        stableDelta = (temp_rnd - lastIn) + (0.99 * stableDelta);
        lastIn = temp_rnd;
    } else {
        curVal = staticVal;
    }
    if (curVal > maximum)
        curVal = maximum;
    else if (curVal < minimum)
        curVal = minimum;
    return curVal;
}

void RawEncoderData::SetActive(bool aState) { nebio::encoder_set_raw(name, aState); }

// ---- CommChannel -----------------------------------------------------------

CommChannel::CommChannel(Csound *aCsound, std::string aName) : mCsound(aCsound), mName(std::move(aName)) {
    if (mCsound) mChannel = mCsound->ChannelPtr(mName, kCsoundControlChannel | kCsoundOutputChannel);
}

void CommChannel::Update() {
    if (!mChannel) return;
    prevState = state;
    state = mChannel[0];
    risingEdgeFlag = state > 0.0 && prevState < 1.0;
}

void CommChannel::ClearState() {
    if (mChannel && state == 1) {
        state = 0;
        mCsound->SetControlChannel(mName, state);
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
    : name(std::move(aName)), source(std::move(aSource)), kind(KindOf(source)), mCsound(aCsound) {
    nebio::Inputs();
    if (mCsound) mChannel = mCsound->ChannelPtr(name, kCsoundControlChannel | kCsoundInputChannel);
    curVal = prevVal = aInit;
    WriteChannel();
    std::string mode = "latching", edge = "falling";
    if (aOpt.config) {
        mode = aOpt.config->at(0);
        edge = aOpt.config->at(1);
    }
    int cvchn = aOpt.cvchn == -2 ? aOpt.dataChannel : aOpt.cvchn;
    if (kind == Kind::Analog) {
        mInput = std::make_unique<AdcData>(aOpt.dataChannel, cvchn, name, aOpt.minimum, aOpt.maximum, aInit);
    } else if (kind == Kind::Static) {
        mInput = std::make_unique<StaticData>(curVal);
    } else if (kind == Kind::Digital) {
        if (aOpt.sr)
            mInput = std::make_unique<DigitalData>(name, aOpt.dataChannel, aOpt.gatePin, aOpt.buttonPin, aOpt.sr,
                                                   mode, edge, aOpt.maximum, aOpt.longtouchCb, 0, aInit);
    } else if (kind == Kind::Hybrid) {
        mInput = std::make_unique<HybridData>(aOpt.dataChannel, name, aOpt.minimum, aOpt.maximum, curVal);
    } else if (kind == Kind::RawEncoder) {
        mInput = std::make_unique<RawEncoderData>(name);
    }
    if (kind == Kind::Analog || kind == Kind::Hybrid) SetCvOffset(GatherOffset(name));
}

ControlChannel::~ControlChannel() = default;

DigitalData *ControlChannel::Digital() const { return dynamic_cast<DigitalData *>(mInput.get()); }

InputData &ControlChannel::Input() {
    if (!mInput) throw PyError("AttributeError", "'ControlChannel' object has no attribute 'input'");
    return *mInput;
}

void ControlChannel::WriteChannel() {
    if (mCsound)
        mChannel[0] = curVal;
    else
        mDummy = curVal;
}

double ControlChannel::ChannelValue() const { return mCsound ? mChannel[0] : mDummy; }

void ControlChannel::SetValue(double aVal) {
    Input().SetValue(aVal);
    curVal = Input().GetValue();
    if (!muteCsound) WriteChannel();
}

std::optional<double> ControlChannel::GetPotValue() {
    if (kind == Kind::Analog) return static_cast<AdcData &>(Input()).GetPotValue();
    return std::nullopt;
}

std::optional<double> ControlChannel::GetRawCvValue() {
    if (kind == Kind::Analog) return static_cast<AdcData &>(Input()).GetRawCvValue();
    if (kind == Kind::Hybrid) return static_cast<HybridData &>(Input()).GetRawCvValue();
    return std::nullopt;
}

std::optional<double> ControlChannel::GetCvValue() {
    if (kind == Kind::Analog) return static_cast<AdcData &>(Input()).GetCvValue();
    if (kind == Kind::Hybrid) return static_cast<HybridData &>(Input()).GetCvValue();
    return std::nullopt;
}

std::optional<double> ControlChannel::GetStaticVal() {
    if (kind == Kind::Hybrid) return static_cast<HybridData &>(Input()).GetStaticVal();
    return std::nullopt;
}

void ControlChannel::SetCvOffset(double aValue) {
    if (kind == Kind::Hybrid) static_cast<HybridData &>(Input()).SetCvOffset(aValue);
    else if (kind == Kind::Analog) static_cast<AdcData &>(Input()).SetCvOffset(aValue);
}

void ControlChannel::SetIgnoreNextButton() {
    if (kind == Kind::Digital) static_cast<DigitalData &>(Input()).SetIgnoreNextButton();
}

void ControlChannel::SetOutputPeriod(double aMs) {
    if (kind == Kind::Digital) static_cast<DigitalData &>(Input()).SetOutputPeriod(aMs);
}

void ControlChannel::SetMode(const std::string &aMode, const std::string &aEdge) {
    if (kind == Kind::Digital) static_cast<DigitalData &>(Input()).SetMode(aMode, aEdge);
}

void ControlChannel::SetModeChangeValue(double aV) {
    if (kind == Kind::Analog) static_cast<AdcData &>(Input()).SetResistVal(aV);
}

void ControlChannel::ClearResistVal() {
    if (kind == Kind::Analog) static_cast<AdcData &>(Input()).ClearResistVal();
}

bool ControlChannel::IsResisting() {
    if (kind == Kind::Analog) return static_cast<AdcData &>(Input()).IsResisting();
    return false;
}

void ControlChannel::SetIgnoreHid(bool aState) {
    if (kind == Kind::Analog) static_cast<AdcData &>(Input()).SetIgnoreHid(aState);
    else if (kind == Kind::Digital) static_cast<DigitalData &>(Input()).SetIgnoreHid(aState);
    else if (kind == Kind::Hybrid) static_cast<HybridData &>(Input()).SetIgnoreHid(aState);
}

void ControlChannel::SetIgnoreGate(bool aState) {
    if (kind == Kind::Digital) static_cast<DigitalData &>(Input()).SetIgnoreGate(aState);
}

std::string ControlChannel::GetTrigSource() {
    if (kind == Kind::Digital) return static_cast<DigitalData &>(Input()).GetTrigSource();
    return "none";
}

double ControlChannel::GetLedValue() {
    if (kind == Kind::Digital) return static_cast<DigitalData &>(Input()).GetLedValue();
    return curVal;
}

// Lines "<name>,<offset>"; every line starting with name counts (so "speed"
// also reads "speed_alt,..."), the last one wins. A line without a comma ends
// the reading, as the IndexError does in the original.
double ControlChannel::GatherOffset(const std::string &aName) {
    double val = 0.0;
    std::vector<std::string> lines;
    try {
        lines = textfile::Lines(gCalibrationPath);
    } catch (const PyError &) {
        NLOG(ControlLog(), ERROR, "No file: %s", gCalibrationPath.c_str());
        return val;
    }
    for (std::string line : lines) {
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
    prevVal = curVal;
    curVal = val;
    if (!muteCsound) WriteChannel();
}

}  // namespace neb

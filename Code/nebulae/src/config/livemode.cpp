#include "config/livemode.h"

#include <algorithm>

#include "util/classlogger.h"
#include "config/configsettings.h"
#include "util/textnum.h"

namespace neb::live {

const std::vector<std::string> kKeys = {
    "live_mode",     "live_period",  "live_periods", "live_rate",         "live_priority",
    "live_softmode", "live_timeout", "live_kernel",  "live_keep_engines", "live_fade",
    "live_fadein_timeout"};
// The card's rates (the rpi-proto driver) that JACK is used at.
const std::vector<int> kRates = {48000, 96000};
const std::vector<std::string> kKernels = {"rt", "normal"};

std::function<bool(const std::string &)> gKernelMissing = [](const std::string &) { return false; };

bool NeedsKernelRestart(const Settings &aS) { return aS.on && gKernelMissing(aS.kernel); }

bool Settings::operator==(const Settings &aO) const {
    return on == aO.on && period == aO.period && periods == aO.periods && rate == aO.rate &&
           priority == aO.priority && softMode == aO.softMode && timeout == aO.timeout &&
           kernel == aO.kernel && keepEngines == aO.keepEngines && fadeMs == aO.fadeMs &&
           fadeInTimeoutMs == aO.fadeInTimeoutMs;
}

namespace {

template <class T>
bool In(const std::vector<T> &aList, const T &aValue) {
    return std::find(aList.begin(), aList.end(), aValue) != aList.end();
}

const std::string *Get(const std::map<std::string, std::string> &aValues, const std::string &aKey) {
    auto it = aValues.find(aKey);
    return it == aValues.end() ? nullptr : &it->second;
}

std::optional<bool> OnOff(const std::string *aV) {
    if (!aV || (*aV != "on" && *aV != "off")) return std::nullopt;
    return *aV == "on";
}

std::optional<int> IntIn(const std::string *aV, const std::vector<int> &aChoices) {
    if (!aV) return std::nullopt;
    auto n = ParseInt(*aV);
    if (!n || !In(aChoices, static_cast<int>(*n))) return std::nullopt;
    return static_cast<int>(*n);
}

std::optional<int> IntRange(const std::string *aV, int aMin, int aMax) {
    if (!aV) return std::nullopt;
    auto n = ParseInt(*aV);
    if (!n || *n < aMin || *n > aMax) return std::nullopt;
    return static_cast<int>(*n);
}

const char *OnOffText(bool aOn) { return aOn ? "on" : "off"; }

}  // namespace

std::map<std::string, std::string> Checked(const std::map<std::string, std::string> &aValues) {
    std::map<std::string, std::string> out;
    auto onOff = [&](const std::string &aKey) {
        if (auto v = OnOff(Get(aValues, aKey))) out[aKey] = OnOffText(*v);
    };
    auto number = [&](const std::string &aKey, std::optional<int> aV) {
        if (aV) out[aKey] = std::to_string(*aV);
    };
    onOff("live_mode");
    number("live_period", IntIn(Get(aValues, "live_period"), kBlockSizes));
    number("live_periods", IntIn(Get(aValues, "live_periods"), kNperiods));
    number("live_rate", IntIn(Get(aValues, "live_rate"), kRates));
    number("live_priority", IntRange(Get(aValues, "live_priority"), kPriorityMin, kPriorityMax));
    onOff("live_softmode");
    number("live_timeout", IntRange(Get(aValues, "live_timeout"), kTimeoutMin, kTimeoutMax));
    if (auto v = Get(aValues, "live_kernel"); v && In(kKernels, *v)) out["live_kernel"] = *v;
    onOff("live_keep_engines");
    number("live_fade", IntRange(Get(aValues, "live_fade"), kFadeMin, kFadeMax));
    number("live_fadein_timeout",
           IntRange(Get(aValues, "live_fadein_timeout"), kFadeInTimeoutMin, kFadeInTimeoutMax));
    return out;
}

Settings Read(const std::map<std::string, std::string> &aValues, Settings aBase) {
    std::map<std::string, std::string> v = Checked(aValues);
    auto has = [&](const char *aKey) { return v.count(aKey) > 0; };
    auto number = [&](const char *aKey) { return static_cast<int>(*ParseInt(v[aKey])); };
    if (has("live_mode")) aBase.on = v["live_mode"] == "on";
    if (has("live_period")) aBase.period = number("live_period");
    if (has("live_periods")) aBase.periods = number("live_periods");
    if (has("live_rate")) aBase.rate = number("live_rate");
    if (has("live_priority")) aBase.priority = number("live_priority");
    if (has("live_softmode")) aBase.softMode = v["live_softmode"] == "on";
    if (has("live_timeout")) aBase.timeout = number("live_timeout");
    if (has("live_kernel")) aBase.kernel = v["live_kernel"];
    if (has("live_keep_engines")) aBase.keepEngines = v["live_keep_engines"] == "on";
    if (has("live_fade")) aBase.fadeMs = number("live_fade");
    if (has("live_fadein_timeout")) aBase.fadeInTimeoutMs = number("live_fadein_timeout");
    return aBase;
}

std::string Format(const Settings &aS) {
    return "live_mode=" + std::string(OnOffText(aS.on)) + "\nlive_period=" + std::to_string(aS.period) +
           "\nlive_periods=" + std::to_string(aS.periods) + "\nlive_rate=" + std::to_string(aS.rate) +
           "\nlive_priority=" + std::to_string(aS.priority) + "\nlive_softmode=" + OnOffText(aS.softMode) +
           "\nlive_timeout=" + std::to_string(aS.timeout) + "\nlive_kernel=" + aS.kernel +
           "\nlive_keep_engines=" + OnOffText(aS.keepEngines) +
           "\nlive_fade=" + std::to_string(aS.fadeMs) +
           "\nlive_fadein_timeout=" + std::to_string(aS.fadeInTimeoutMs) + "\n";
}

std::string JackEnvironment(const Settings &aS) {
    if (!aS.on) return "";
    return "NEB_JACK_PRIORITY=" + std::to_string(aS.priority) + "\nNEB_JACK_SOFT=" + (aS.softMode ? "-s" : "") +
           "\nNEB_JACK_TIMEOUT=" + std::to_string(aS.timeout) + "\n";
}

Translation Translate(const NebConfig &aConfig, const std::string &aBank, const Settings &aLive) {
    Translation out{aConfig, {}, std::nullopt};
    if (aConfig.Value("live", "") == "off") {
        out.refused = "its nebconfig has live,off";
        return out;
    }
    NebConfig &c = out.config;
    auto set = [&](const std::string &aKey, const std::string &aValue, const std::string &aOld) {
        if (aOld == aValue) return;
        c.Set(aKey, {aValue});
        out.changes.push_back(aOld.empty() ? aKey + " " + aValue + " added" : aKey + " " + aOld + " -> " + aValue);
    };
    // The JACK period the instrument was made for: its own buffer below.
    int old = aConfig.BlockSize().value_or(kDefaultBlockSize);
    std::string period = std::to_string(aLive.period), rate = std::to_string(aLive.rate);
    set("blocksize", period, aConfig.Value("blocksize", std::to_string(kDefaultBlockSize)));
    set("-n", std::to_string(aLive.periods), aConfig.Value("-n", std::to_string(kDefaultNperiods)));
    set("-r", rate, aConfig.Value("-r", std::to_string(kDefaultSampleRate)));
    set("kernel", aLive.kernel, aConfig.Kernel());
    bool larger = old > aLive.period;
    if (aBank == "instr") {
        set("sr", rate, aConfig.Value("sr", "48000"));
        if (larger && !aConfig.Value("-b")) set("-b", std::to_string(old), "");
    } else if (aBank == "supercollider" || aBank == "programs") {
        if (larger && !aConfig.Value("-Z")) {
            // A whole number of the instrument's blocks (both powers of two).
            int block = aConfig.EngineBlockSize().value_or(kDefaultEngineBlockSize);
            set("-Z", std::to_string(std::max(old, block)), "");
        }
    } else if (aBank == "puredata") {
        // Nebulae gives Pd a period and a block (64) by itself
        // (Nebulae::PdAudioBufFor): only a larger old period needs more.
        int own = (aLive.period + 2 * 64 - 1) / 64 * 64;
        if (old > own && !aConfig.Value("-audiobuf")) {
            long long ms = (1000LL * old + aLive.rate - 1) / aLive.rate;
            set("-audiobuf", std::to_string(ms), "");
        }
    }
    return out;
}

bool Apply(const std::string &aBank, const std::string &aInstr, NebConfig &aConfig, Logger &aLog) {
    Settings live = TheConfigSettings().Live();
    if (!live.on) return true;
    Translation t = Translate(aConfig, aBank, live);
    if (t.refused) {
        NLOG(aLog, ERROR, "Live mode: %s does not run in live mode: %s", aInstr.c_str(), t.refused->c_str());
        return false;
    }
    std::string changes;
    for (auto &change : t.changes) changes += (changes.empty() ? "" : ", ") + change;
    NLOG(aLog, INFO, "Live mode: %s: %s", aInstr.c_str(), changes.empty() ? "as it is" : changes.c_str());
    aConfig = std::move(t.config);
    return true;
}

}  // namespace neb::live

#include "config/configsettings.h"
#include "util/nebassert.h"

#include "util/fastmath.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "host/posix_compat.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "util/classlogger.h"
#include "util/textfile.h"

namespace neb {

namespace config {
std::string gConfigFile = "/home/alarm/QB_Nebulae_V2/Code/config/configsettings.txt";
std::string gScriptsDir = "/home/alarm/QB_Nebulae_V2/Code/scripts/";
std::string gQuietScript = gScriptsDir + "quiet.sh";
std::string gWifiScript = gScriptsDir + "wifi.sh";
std::string gCmdline = "/boot/cmdline.txt";
std::string gRequestFile = "/tmp/nebulae_config_request";
std::string gButtonComboDefault = "file,record";
std::string gSelectorComboDefault = "file,record,source";

std::function<bool()> gKernelHasNohlt = [] {
    std::ifstream f("/proc/cmdline");
    std::string w;
    while (f >> w)
        if (w == "nohlt") return true;
    return false;
};

const std::vector<std::string> kPowerRegulator = {"off", "yield", "shell", "nohlt"};
const std::vector<std::string> kButtons = {"record", "file", "source", "reset", "freeze"};

const std::vector<std::string> kOnOff = {"no_pwm", "led_stagger", "services_quiet", "wifi", "gate_interrupts",
                                         "nebio_fast_gpio", "buffer_16bit", "web_server", "run_as_jack"};
const std::vector<std::string> kNebioRates = {"nebio_scan_hz", "nebio_digital_hz", "nebio_adc_hz"};

namespace {
// Live mode on/off and Run as JACK move every engine between JACK and the card:
// the running one too, so Nebulae restarts. The other live settings come with
// the next instrument.
const std::map<std::string, Effect, std::less<>> kEffects = {
    {"live_mode", Effect::RestartNebulae},
    {"run_as_jack", Effect::RestartNebulae},
    {"power_regulator", Effect::RebootPi},
    {"live_period", Effect::NextInstrument},
    {"live_periods", Effect::NextInstrument},
    {"live_rate", Effect::NextInstrument},
    {"live_priority", Effect::NextInstrument},
    {"live_softmode", Effect::NextInstrument},
    {"live_timeout", Effect::NextInstrument},
    {"live_kernel", Effect::NextInstrument},
    {"live_keep_engines", Effect::NextInstrument},
    {"live_fade", Effect::NextInstrument},
    {"live_fadein_timeout", Effect::NextInstrument},
};
}  // namespace

Effect EffectOf(const std::string &aKey) {
    auto it = kEffects.find(aKey);
    return it == kEffects.end() ? Effect::Now : it->second;
}
const std::vector<std::string> kLogLevels = {"DEBUG", "STATS", "INFO", "WARNING", "ERROR", "CRITICAL"};

namespace {
bool In(const std::vector<std::string> &aV, const std::string &aS) { return std::find(aV.begin(), aV.end(), aS) != aV.end(); }
}  // namespace

std::optional<std::string> ParseButtonCombo(const std::string &aText) {
    std::vector<std::string> names;
    size_t start = 0;
    while (start <= aText.size()) {
        size_t end = std::min(aText.find(',', start), aText.size());
        std::string name = Strip(aText.substr(start, end - start));
        if (!In(kButtons, name) || In(names, name)) return std::nullopt;
        names.push_back(name);
        if (end == aText.size()) break;
        start = end + 1;
    }
    if (names.empty() || names.size() > 3) return std::nullopt;
    std::string out;
    for (auto &n : names) out += (out.empty() ? "" : ",") + n;
    return out;
}

std::optional<std::string> ParseSelectorCombo(const std::string &aText) {
    if (Strip(aText).empty()) return std::string();
    return ParseButtonCombo(aText);
}

namespace {
std::optional<double> HoldoffMs(double aMs) {
    if (!(0.0 <= aMs && aMs <= kGateHoldoffMaxMs)) return std::nullopt;
    return RoundDecimals<1>(aMs);
}
}  // namespace

std::optional<double> Holdoff(const std::optional<std::string> &aText) {
    auto ms = aText ? ParseDouble(*aText) : std::nullopt;
    return ms ? HoldoffMs(*ms) : std::nullopt;
}

long long Rate(const std::optional<std::string> &aText, long long aDef) {
    auto hz = aText ? ParseInt(*aText) : std::nullopt;
    return hz && 1 <= *hz && *hz <= 10000 ? *hz : aDef;
}

Request CheckedRequest(const std::map<std::string, std::string> &aValues) {
    Request out;
    auto get = [&](const std::string &aK) -> const std::string * {
        auto it = aValues.find(aK);
        return it == aValues.end() ? nullptr : &it->second;
    };
    if (auto v = get("power_regulator"); v && In(kPowerRegulator, *v)) out["power_regulator"] = *v;
    for (auto &key : kOnOff)
        if (auto v = get(key); v && (*v == "on" || *v == "off")) out[key] = *v;
    if (auto v = get("led_dim")) {
        if (auto f = ParseDouble(*v)) out["led_dim"] = NumText(RoundDecimals<2>(ClampTo(*f, 0.0, 1.0)));
    }
    for (auto &key : kNebioRates) {
        if (auto v = get(key)) {
            if (auto i = ParseInt(*v))
                out[key] = std::to_string(std::min<long long>(kScanHzMax, std::max<long long>(1, *i)));
        }
    }
    auto text = [&](const std::string &aK) { return get(aK) ? std::optional<std::string>(*get(aK)) : std::nullopt; };
    if (auto h = Holdoff(text("gate_holdoff_ms"))) out["gate_holdoff_ms"] = NumText(*h);
    if (auto v = get("button_combo"))
        if (auto combo = ParseButtonCombo(*v)) out["button_combo"] = *combo;
    if (auto v = get("selector_combo"))
        if (auto combo = ParseSelectorCombo(*v)) out["selector_combo"] = *combo;
    for (auto &kv : live::Checked(aValues)) out.insert(kv);
    // Not a setting: save the instrument, then restart Nebulae.
    if (auto v = get("restart"); v && *v == "nebulae") out["restart"] = "nebulae";
    return out;
}

Request TakeRequest() {
    // Claimed by a rename first: a request saved while this one is read stays
    // for the next call instead of being removed unread.
    std::string taken = gRequestFile + ".taken", text, line;
    if (std::rename(gRequestFile.c_str(), taken.c_str()) != 0) return {};
    auto read = textfile::Read(taken);
    if (!read) return {};
    text = *read;
    if (std::remove(taken.c_str()) != 0) return {};
    std::map<std::string, std::string> values;
    std::istringstream lines(text);
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        values[Strip(line.substr(0, eq))] = Strip(line.substr(eq + 1));
    }
    return CheckedRequest(values);
}
}  // namespace config

using namespace config;

static Logger &CfgLog() {
    static Logger sLog("ConfigSettings");
    return sLog;
}

ConfigSettings::ConfigSettings() { Load(); }

ConfigSettings::~ConfigSettings() {
    if (mThread.joinable()) {
        {
            std::lock_guard<std::mutex> lock(mJobsMutex);
            mStop = true;
        }
        mJobsCv.notify_all();
        mThread.join();
    }
}

void ConfigSettings::Load() {
    // No logging in here: the logger reads logLevel before it is set up.
    std::map<std::string, std::string> values;
    textfile::ReadError error;
    if (auto lines = textfile::Lines(gConfigFile, &error)) {
        for (const std::string &line : *lines) {
            std::string s = Strip(line);
            size_t eq = s.find('=');
            if (eq != std::string::npos) values[Strip(s.substr(0, eq))] = Strip(s.substr(eq + 1));
        }
    } else if (error.code == ENOENT) {
        std::ofstream create(gConfigFile, std::ios::app);
    }
    auto get = [&](const std::string &aK) -> const std::string * {
        auto it = values.find(aK);
        return it == values.end() ? nullptr : &it->second;
    };
    auto onOff = [&](const std::string &aK, bool &aField) {
        if (auto v = get(aK); v && (*v == "on" || *v == "off")) aField = *v == "on";
    };
    auto str = [&](const std::string &aK) { return get(aK) ? std::optional<std::string>(*get(aK)) : std::nullopt; };
    std::lock_guard<std::mutex> lock(mMutex);
    if (auto v = get("power_regulator"); v && In(kPowerRegulator, *v)) mPowerRegulator = *v;
    onOff("no_pwm", mNoPwm);
    onOff("led_stagger", mLedStagger);
    onOff("services_quiet", mServicesQuiet);
    onOff("wifi", mWifiOn);
    onOff("web_server", mWebServer);
    if (auto v = get("led_dim")) {
        if (auto d = ParseDouble(*v)) mLedDim = ClampTo(*d, 0.0, 1.0);
    }
    std::string level = get("log_level") ? *get("log_level") : "";
    for (auto &c : level) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (In(kLogLevels, level)) mLogLevel = level;
    mNebioScanHz = Rate(str("nebio_scan_hz"), mNebioScanHz);
    mNebioDigitalHz = Rate(str("nebio_digital_hz"), mNebioDigitalHz);
    mNebioAdcHz = Rate(str("nebio_adc_hz"), mNebioAdcHz);
    onOff("nebio_fast_gpio", mNebioFastGpio);
    onOff("gate_interrupts", mGateInterrupts);
    onOff("buffer_16bit", mBuffer16Bit);
    onOff("run_as_jack", mRunAsJack);
    mLive = live::Read(values);
    if (auto v = get("button_combo"))
        if (auto combo = config::ParseButtonCombo(*v)) mButtonCombo = *combo;
    if (auto v = get("selector_combo"))
        if (auto combo = config::ParseSelectorCombo(*v)) mSelectorCombo = *combo;
    if (auto h = Holdoff(str("gate_holdoff_ms"))) mGateHoldoffMs = *h;
    if (auto v = get("csound_rt_priority")) {
        if (auto p = ParseInt(*v); p && 0 <= *p && *p <= 99) mCsoundRtPriority = *p;
    }
}

// The system boots with Quiet mode and Wi-Fi off. Called after the first
// instrument load: start_wifi.sh mounts the stick.
void ConfigSettings::ApplyAtStart() {
    std::string regulator = PowerRegulator();
    if (ServicesQuiet()) RunInBackground({{gQuietScript, "services", "on"}});
    if (regulator == "yield" || regulator == "shell") RunInBackground({{gQuietScript, "spin", regulator}});
    RunInBackground(WifiJob(WifiOn()));
    RunInBackground({});
}

bool ConfigSettings::SetPowerRegulator(const std::string &aValue) {
    NEB_ASSERT(In(kPowerRegulator, aValue), "power_regulator %s, not off|yield|shell|nohlt", aValue.c_str());
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (aValue == mPowerRegulator) return false;
        mPowerRegulator = aValue;
        Save();
    }
    NLOG(CfgLog(), INFO, "Power regulator: %s", aValue.c_str());
    SyncCmdline();  // not in the background: a reboot may follow
    if (PowerNeedsRestart()) return true;
    RunInBackground({{gQuietScript, "spin", aValue != "nohlt" ? aValue : "off"}});
    return false;
}

#define NEB_ON_OFF_SETTER(method, field, text, extra)                        \
    void ConfigSettings::method(bool aOn) {                                  \
        {                                                                    \
            std::lock_guard<std::mutex> lock(mMutex);                        \
            if (aOn == field) return;                                        \
            field = aOn;                                                     \
            Save();                                                          \
        }                                                                    \
        NLOG(CfgLog(), INFO, text, aOn ? "on" : "off");                      \
        extra;                                                               \
    }

NEB_ON_OFF_SETTER(SetNoPwm, mNoPwm, "No PWM: %s", (void)0)
NEB_ON_OFF_SETTER(SetLedStagger, mLedStagger, "LED stagger: %s", (void)0)
NEB_ON_OFF_SETTER(SetServicesQuiet, mServicesQuiet, "Services no sounds: %s",
                  RunInBackground({{gQuietScript, "services", aOn ? "on" : "off"}}))
NEB_ON_OFF_SETTER(SetWifiOn, mWifiOn, "Wi-Fi %s", RunInBackground(WifiJob(aOn)))
// Wi-Fi on starts the web server anyway; Wi-Fi off stops it only when web_server is off.
NEB_ON_OFF_SETTER(SetWebServer, mWebServer, "Web server without Wi-Fi: %s",
                  if (!WifiOn()) RunInBackground({{gWifiScript, "web", aOn ? "on" : "off"}}))

ConfigJob ConfigSettings::WifiJob(bool aOn) const {
    if (aOn) return {{gWifiScript, "on"}};
    if (WebServer()) return {{gWifiScript, "off", "web"}};
    return {{gWifiScript, "off"}};
}
NEB_ON_OFF_SETTER(SetNebioFastGpio, mNebioFastGpio, "nebio fast GPIO: %s", (void)0)
NEB_ON_OFF_SETTER(SetGateInterrupts, mGateInterrupts, "Gate interrupts: %s", (void)0)
NEB_ON_OFF_SETTER(SetBuffer16Bit, mBuffer16Bit, "Record buffer WAV 16 bit: %s", (void)0)
NEB_ON_OFF_SETTER(SetRunAsJack, mRunAsJack, "Run as JACK: %s (from the next start)", (void)0)

// From the next instrument on: a new JACK setting restarts JACK once then.
void ConfigSettings::SetLive(const live::Settings &aLive) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (aLive == mLive) return;
        mLive = aLive;
        Save();
    }
    NLOG(CfgLog(), INFO, "Live mode: %s, JACK %d-%d-%d, -P%d%s, timeout %d ms, kernel %s (from the next instrument)",
         aLive.on ? "on" : "off", aLive.period, aLive.periods, aLive.rate, aLive.priority,
         aLive.softMode ? " -s" : "", aLive.timeout, aLive.kernel.c_str());
}

bool ConfigSettings::SetButtonCombo(const std::string &aText) {
    auto combo = config::ParseButtonCombo(aText);
    if (!combo) return false;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (*combo == mButtonCombo) return true;
        mButtonCombo = *combo;
        Save();
    }
    NLOG(CfgLog(), INFO, "Button combination: %s", combo->c_str());
    return true;
}

bool ConfigSettings::SetSelectorCombo(const std::string &aText) {
    auto combo = config::ParseSelectorCombo(aText);
    if (!combo) return false;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (*combo == mSelectorCombo) return true;
        mSelectorCombo = *combo;
        Save();
    }
    NLOG(CfgLog(), INFO, "Instr selector combination: %s", combo->empty() ? "none" : combo->c_str());
    return true;
}

void ConfigSettings::SetLedDim(double aValue) {
    double v = RoundDecimals<2>(ClampTo(aValue, 0.0, 1.0));
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (v == mLedDim) return;
        mLedDim = v;
        Save();
    }
    NLOG(CfgLog(), INFO, "LED dim %.2f", v);
}

void ConfigSettings::SetGateHoldoffMs(double aMsValue) {
    auto ms = HoldoffMs(aMsValue);
    NEB_ASSERT(ms, "gate_holdoff_ms %g, not 0-100", aMsValue);
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (*ms == mGateHoldoffMs) return;
        mGateHoldoffMs = *ms;
        Save();
    }
    NLOG(CfgLog(), INFO, "Gate hold-off %.1f ms", *ms);
}

std::tuple<long long, long long, long long> ConfigSettings::SetNebioRates(std::optional<long long> aScan,
                                                                         std::optional<long long> aDigital,
                                                                         std::optional<long long> aAdc) {
    std::tuple<long long, long long, long long> rates;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        long long s = std::min<long long>(kScanHzMax, std::max<long long>(kScanHzMin,
                                          aScan.value_or(mNebioScanHz)));
        long long d = std::min<long long>(s, std::max<long long>(1, aDigital.value_or(mNebioDigitalHz)));
        long long a = std::min<long long>(s, std::max<long long>(1, aAdc.value_or(mNebioAdcHz)));
        rates = {s, d, a};
        if (rates != std::make_tuple(mNebioScanHz, mNebioDigitalHz, mNebioAdcHz)) {
            mNebioScanHz = s;
            mNebioDigitalHz = d;
            mNebioAdcHz = a;
            Save();
        }
    }
    NLOG(CfgLog(), INFO, "nebio input rates (scan, digital, adc): (%lld, %lld, %lld)", std::get<0>(rates),
         std::get<1>(rates), std::get<2>(rates));
    return rates;
}

// Synced with its folder: else the rename reaches the SD card only after up
// to 5 s, and a case switched off sooner keeps the old values.
void ConfigSettings::Save() {
    std::string text = FileText();
    ++mGeneration;
    std::string err;
    if (!textfile::WriteAtomic(gConfigFile, text, err))
        NLOG(CfgLog(), ERROR, "Could not save %s: %s", gConfigFile.c_str(), err.c_str());
}

config::Request ConfigSettings::Values() const {
    std::string text;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        text = FileText();
    }
    config::Request values;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        size_t eq = line.find('=');
        if (eq != std::string::npos) values[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return values;
}

std::pair<config::Effect, std::string> ConfigSettings::ActionSince(const config::Request &aBefore) const {
    config::Effect effect = config::Effect::Now;
    std::string why;
    auto need = [&](config::Effect aEffect, const std::string &aWhy) {
        if (aEffect < effect) return;
        if (aEffect > effect) why.clear();
        effect = aEffect;
        why += (why.empty() ? "" : ", ") + aWhy;
    };
    config::Request now = Values();
    auto changed = [&](const std::string &aKey) {
        auto it = aBefore.find(aKey);
        return it == aBefore.end() || it->second != now[aKey];
    };
    for (auto &[key, value] : now) {
        if (!changed(key)) continue;
        config::Effect e = config::EffectOf(key);
        if (e == config::Effect::RebootPi && !PowerNeedsRestart()) e = config::Effect::Now;
        if (e != config::Effect::Now) need(e, key + " " + value);
    }
    if ((changed("live_mode") || changed("live_kernel")) && live::NeedsKernelRestart(Live()))
        need(config::Effect::RestartNebulae, "live mode's kernel " + Live().kernel);
    return {effect, why};
}

std::string ConfigSettings::FileText() const {
    char buf[1536];
    std::snprintf(buf, sizeof buf,
                  "power_regulator=%s\nno_pwm=%s\nled_stagger=%s\nservices_quiet=%s\nwifi=%s\nweb_server=%s\n"
                  "led_dim=%.2f\n"
                  "log_level=%s\nnebio_scan_hz=%lld\nnebio_digital_hz=%lld\nnebio_adc_hz=%lld\n"
                  "nebio_fast_gpio=%s\ncsound_rt_priority=%lld\ngate_interrupts=%s\ngate_holdoff_ms=%.1f\n"
                  "buffer_16bit=%s\nrun_as_jack=%s\nbutton_combo=%s\nselector_combo=%s\n",
                  mPowerRegulator.c_str(), mNoPwm ? "on" : "off", mLedStagger ? "on" : "off",
                  mServicesQuiet ? "on" : "off", mWifiOn ? "on" : "off", mWebServer ? "on" : "off", mLedDim, mLogLevel.c_str(), mNebioScanHz,
                  mNebioDigitalHz, mNebioAdcHz, mNebioFastGpio ? "on" : "off", mCsoundRtPriority,
                  mGateInterrupts ? "on" : "off", mGateHoldoffMs, mBuffer16Bit ? "on" : "off", mRunAsJack ? "on" : "off",
                  mButtonCombo.c_str(), mSelectorCombo.c_str());
    return std::string(buf) + live::Format(mLive);
}

// One thread: the scripts run in the order the settings were changed.
void ConfigSettings::RunInBackground(ConfigJob aJob) {
    if (mRunInBackgroundHook) {
        mRunInBackgroundHook(aJob);
        return;
    }
    std::lock_guard<std::mutex> lock(mJobsMutex);
    if (!mStarted) {
        mStarted = true;
        mThread = std::thread(&ConfigSettings::Worker, this);
    }
    mJobs.push_back(std::move(aJob));
    ++mPending;
    mJobsCv.notify_all();
}

void ConfigSettings::Worker() {
    while (true) {
        ConfigJob job;
        {
            std::unique_lock<std::mutex> lock(mJobsMutex);
            mJobsCv.wait(lock, [&] { return mStop || !mJobs.empty(); });
            if (mStop && mJobs.empty()) return;
            job = std::move(mJobs.front());
            mJobs.pop_front();
        }
        if (job.command.empty()) {
            SyncCmdline();
        } else {
            std::string cmd = "systemd-cat -t nebulae-config /bin/bash";
            for (auto &a : job.command) cmd += " '" + a + "'";
            std::system((cmd + " </dev/null").c_str());
        }
        {
            std::lock_guard<std::mutex> lock(mJobsMutex);
            --mPending;
        }
        mJobsCv.notify_all();
    }
}

bool ConfigSettings::SyncCmdline() {
    std::lock_guard<std::mutex> cmdlineLock(mCmdlineMutex);
    bool want = WantNohlt();
    textfile::ReadError error;
    auto cmdline = textfile::Read(gCmdline, &error);
    if (!cmdline) {
        NLOG(CfgLog(), ERROR, "Could not read %s", error.text.c_str());
        return false;
    }
    std::istringstream f(*cmdline);
    std::vector<std::string> words;
    std::string w;
    while (f >> w) words.push_back(w);
    bool has = std::find(words.begin(), words.end(), "nohlt") != words.end();
    if (has == want) return true;
    std::string text;
    for (auto &x : words) {
        if (x == "nohlt") continue;
        text += (text.empty() ? "" : " ") + x;
    }
    if (want) text += (text.empty() ? "" : " ") + std::string("nohlt");
    std::string err;
    if (!textfile::WriteAtomic(gCmdline, text + "\n", err)) {
        NLOG(CfgLog(), ERROR, "Could not write %s: %s", gCmdline.c_str(), err.c_str());
        return false;
    }
    NLOG(CfgLog(), INFO, "%s nohlt in %s: active from the next restart", want ? "Added" : "Removed",
         gCmdline.c_str());
    return true;
}

void ConfigSettings::WaitUntilApplied() {
    std::unique_lock<std::mutex> lock(mJobsMutex);
    mJobsCv.wait(lock, [&] { return mPending == 0; });
}

ConfigSettings &TheConfigSettings() {
    static ConfigSettings sSettings;
    return sSettings;
}

}  // namespace neb

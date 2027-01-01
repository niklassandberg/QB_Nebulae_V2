// The config settings, "key=value" lines in gConfigFile:
//   power_regulator=off    off | yield | shell | nohlt (nohlt: the Pi restarts)
//   no_pwm=off             file and freeze LEDs without PWM
//   led_stagger=on
//   services_quiet=off
//   wifi=on
//   web_server=off         on: the web page (NebFile) also without Wi-Fi (over the cable)
//   led_dim=0.50
//   log_level=INFO         DEBUG, STATS, INFO .. CRITICAL (by hand)
//   nebio_scan_hz=1200, nebio_digital_hz=400, nebio_adc_hz=400,
//   nebio_fast_gpio=off    on: /dev/gpiomem instead of libgpiod (Pi 1-4)
//   csound_rt_priority=70  SCHED_FIFO 1-99, 0 = normal (by hand)
//   gate_interrupts=off    off: gates polled with a Schmitt trigger hold-off; on: interrupts
//   gate_holdoff_ms=5.0    0-100, only with gate_interrupts=off
//   run_as_jack=off        on: every engine through JACK (from the next start), off: on the card (ALSA)
//   buffer_16bit=off       the record buffer's WAV: off 32-bit float (as Csound has it), on 16-bit
//   button_combo=file,record  1-3 buttons pressed in this order and held: the input level,
//                          the alt reset and the instr selector (record, file, source, reset, freeze)
//   selector_combo=file,record,source  0-3 buttons pressed in this order: the instr selector at
//                          once; empty = none; not the same as button_combo
//   live_mode=off, live_period=32, live_periods=3, live_rate=48000, live_priority=75,
//   live_softmode=on, live_timeout=2000, live_kernel=rt,
//   live_keep_engines=off, live_fade=50,
//   live_fadein_timeout=4000 (by hand)               one JACK for all (livemode.h)
// A missing or invalid value keeps its default.
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "config/livemode.h"
#include "util/textnum.h"

namespace neb {

namespace config {
extern std::string gConfigFile;
extern std::string gScriptsDir;
extern std::string gQuietScript;
extern std::string gWifiScript;
extern std::string gCmdline;
// Changes from the web page (NebFile /config). Nebulae applies them: it owns
// the LEDs, the scripts and the restart, and a direct file write would be
// overwritten by its next save.
extern std::string gRequestFile;
extern std::function<bool()> gKernelHasNohlt;  // "nohlt" in /proc/cmdline
// The same as BUTTON_COMBO_DEFAULT in the web page's configsettings.py.
extern std::string gButtonComboDefault;
// The same as SELECTOR_COMBO_DEFAULT there.
extern std::string gSelectorComboDefault;

constexpr double kGateHoldoffDefaultMs = 5.0;
constexpr double kGateHoldoffMaxMs = 100.0;
constexpr int kScanHzMin = 100, kScanHzMax = 2000;  // nebio's limits (inputs.cpp)
extern const std::vector<std::string> kPowerRegulator;
extern const std::vector<std::string> kButtons;  // the names button_combo takes
// A button combination's text checked and tidied (" reset , file" -> "reset,file"):
// 1-3 known buttons, none twice; nullopt if not.
std::optional<std::string> ParseButtonCombo(const std::string &aText);
// The same, and empty (no combination) is valid too.
std::optional<std::string> ParseSelectorCombo(const std::string &aText);
extern const std::vector<std::string> kOnOff;
extern const std::vector<std::string> kNebioRates;
extern const std::vector<std::string> kLogLevels;

using Request = std::map<std::string, std::string>;  // key: its checked text (on/off for a switch)

// When a changed setting takes effect. The web page has the same table
// (NebFile/configsettings.py SETTING_EFFECTS): it says so and waits.
enum class Effect { Now, NextInstrument, RestartNebulae, RebootPi };
// kEffects, Now for a key not in it. power_regulator restarts the Pi only to
// or from nohlt (SetPowerRegulator()).
Effect EffectOf(const std::string &aKey);

// The valid settings of values (key: text), as setter arguments.
Request CheckedRequest(const std::map<std::string, std::string> &aValues);
Request TakeRequest();
std::optional<double> Holdoff(const std::optional<std::string> &aText);  // _holdoff()
long long Rate(const std::optional<std::string> &aText, long long aDef);  // _rate()
}  // namespace config

// A job for the background thread: a script command, or _syncCmdline.
struct ConfigJob {
    std::vector<std::string> command;  // empty: syncCmdline
};

class ConfigSettings {
public:
    ConfigSettings();
    ~ConfigSettings();
    void Load();

    // Locked: the web page, the UI and the job thread use one ConfigSettings.
    std::string PowerRegulator() const { return Locked(mPowerRegulator); }
    bool PowerNeedsRestart() const { return WantNohlt() != config::gKernelHasNohlt(); }
    bool NoPwm() const { return Locked(mNoPwm); }
    bool LedStagger() const { return Locked(mLedStagger); }
    bool ServicesQuiet() const { return Locked(mServicesQuiet); }
    bool WifiOn() const { return Locked(mWifiOn); }
    bool WebServer() const { return Locked(mWebServer); }
    double LedDim() const { return Locked(mLedDim); }
    std::string LogLevelName() const { return Locked(mLogLevel); }
    long long NebioScanHz() const { return Locked(mNebioScanHz); }
    long long NebioDigitalHz() const { return Locked(mNebioDigitalHz); }
    long long NebioAdcHz() const { return Locked(mNebioAdcHz); }
    bool NebioFastGpio() const { return Locked(mNebioFastGpio); }
    long long CsoundRtPriority() const { return Locked(mCsoundRtPriority); }
    bool GateInterrupts() const { return Locked(mGateInterrupts); }
    bool Buffer16Bit() const { return Locked(mBuffer16Bit); }
    bool RunAsJack() const { return Locked(mRunAsJack); }
    live::Settings Live() const { return Locked(mLive); }
    std::string ButtonCombo() const { return Locked(mButtonCombo); }
    std::string SelectorCombo() const { return Locked(mSelectorCombo); }
    // Grows with every saved change: a reader sees cheaply that a setting changed.
    unsigned Generation() const { return mGeneration.load(); }
    // Every setting's value as saved (key: its text in the file).
    config::Request Values() const;
    // What the settings changed since aBefore (Values() then) need, the
    // strongest of them (config::EffectOf; the power regulator only to or from
    // nohlt; live mode's kernel when it is not running), and why, for the log.
    std::pair<config::Effect, std::string> ActionSince(const config::Request &aBefore) const;
    double GateHoldoffMs() const { return Locked(mGateHoldoffMs); }

    void ApplyAtStart();
    bool SetPowerRegulator(const std::string &aValue);  // true: the Pi must restart
    void SetNoPwm(bool aOn);
    void SetBuffer16Bit(bool aOn);
    void SetRunAsJack(bool aOn);
    void SetLive(const live::Settings &aLive);
    // False (nothing changed) if aText is not a valid combination.
    bool SetButtonCombo(const std::string &aText);
    bool SetSelectorCombo(const std::string &aText);
    void SetLedStagger(bool aOn);
    void SetServicesQuiet(bool aOn);
    void SetWifiOn(bool aOn);
    void SetWebServer(bool aOn);
    void SetLedDim(double aValue);
    void SetNebioFastGpio(bool aOn);
    void SetGateInterrupts(bool aOn);
    void SetGateHoldoffMs(double aMs);
    // Missing ones keep their value. Returns the saved (scan, digital, adc).
    // nullopt: the rate stays.
    std::tuple<long long, long long, long long> SetNebioRates(std::optional<long long> aScan = std::nullopt,
                                                              std::optional<long long> aDigital = std::nullopt,
                                                              std::optional<long long> aAdc = std::nullopt);
    // False (logged) when /boot/cmdline.txt cannot be read or written.
    bool SyncCmdline();
    void WaitUntilApplied();

    // Tests: jobs go here instead of the background thread.
    std::function<void(const ConfigJob &)> mRunInBackgroundHook;

private:
    template <class T>
    T Locked(const T &aField) const {
        std::lock_guard<std::mutex> lock(mMutex);
        return aField;
    }
    bool WantNohlt() const { return Locked(mPowerRegulator) == "nohlt"; }
    ConfigJob WifiJob(bool aOn) const;
    void Save();  // called with mMutex held
    std::string FileText() const;  // called with mMutex held
    void RunInBackground(ConfigJob aJob);
    void Worker();

    std::string mPowerRegulator = "off";
    bool mNoPwm = false, mLedStagger = true, mServicesQuiet = false, mWifiOn = false;
    bool mWebServer = false;
    double mLedDim = 1.0;
    std::string mLogLevel = "INFO";
    long long mNebioScanHz = 1200, mNebioDigitalHz = 400, mNebioAdcHz = 400;
    bool mNebioFastGpio = false;
    // Below jackd's 75; through JACK below its clients' (PiHost::SetRealtime).
    long long mCsoundRtPriority = 70;
    bool mGateInterrupts = false;
    bool mBuffer16Bit = false;
    bool mRunAsJack = false;
    live::Settings mLive;
    std::string mButtonCombo = config::gButtonComboDefault;
    std::string mSelectorCombo = config::gSelectorComboDefault;
    std::atomic<unsigned> mGeneration{0};
    double mGateHoldoffMs = config::kGateHoldoffDefaultMs;

    mutable std::mutex mMutex;
    std::mutex mCmdlineMutex;  // syncCmdline: the job thread and setPowerRegulator
    std::mutex mJobsMutex;
    std::condition_variable mJobsCv;
    std::deque<ConfigJob> mJobs;
    int mPending = 0;
    bool mStarted = false, mStop = false;
    std::thread mThread;
};

ConfigSettings &TheConfigSettings();  // the module's configSettings

}  // namespace neb

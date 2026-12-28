// Live mode (the live_* settings, web page): every instrument on one JACK and
// one kernel. Before an instrument starts, its nebconfig is translated in
// memory, the files stay as they are: JACK's keys, the sample rate and the
// kernel become the live ones, and an engine whose instrument wanted a larger
// JACK period gets that as its own buffer (SC and programs -Z, Pd -audiobuf,
// Csound -b); an instrument's own -z/-Z/-b/-audiobuf are kept. So JACK never
// restarts between instruments. "live,off" in an instrument: it does not run
// in live mode. Off: nothing changes.
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "config/nebconfig.h"

namespace neb {

class Logger;

namespace live {

struct Settings {
    bool on = false;
    int period = 32;
    int periods = 3;
    int rate = 48000;
    // jackd's -P, -s and --timeout: as jack@.service has them without live mode.
    int priority = 75;
    bool softMode = true;
    int timeout = 2000;
    std::string kernel = "rt";
    // The engines stay between instruments and fade (enginemix.h), in fadeMs.
    bool keepEngines = false;
    int fadeMs = 50;
    // The fade in waits for the engine's first sound, at most this long
    // (set by hand, no web row).
    int fadeInTimeoutMs = 4000;
    bool operator==(const Settings &aO) const;
    bool operator!=(const Settings &aO) const { return !(*this == aO); }
};

extern const std::vector<std::string> kKeys;
extern const std::vector<int> kRates;
extern const std::vector<std::string> kKernels;
constexpr int kPriorityMin = 20, kPriorityMax = 95;
constexpr int kTimeoutMin = 200, kTimeoutMax = 10000;
constexpr int kFadeMin = 0, kFadeMax = 5000;
constexpr int kFadeInTimeoutMin = 0, kFadeInTimeoutMax = 30000;

// The valid live_* values (configsettings.txt, a web request) over aBase.
Settings Read(const std::map<std::string, std::string> &aValues, Settings aBase = {});
// The valid live_* keys of a web request, as they are saved.
std::map<std::string, std::string> Checked(const std::map<std::string, std::string> &aValues);
// The live_* lines of configsettings.txt.
std::string Format(const Settings &aSettings);
// jack@.service's environment file: jackd's options beyond its unit name
// (period-periods-rate). Empty when live mode is off: the unit's own.
std::string JackEnvironment(const Settings &aSettings);

struct Translation {
    NebConfig config;
    std::vector<std::string> changes;  // "blocksize 128 -> 32", "-Z 128 added"
    std::optional<std::string> refused;
};
Translation Translate(const NebConfig &aConfig, const std::string &aBank, const Settings &aLive);

// true: the Pi does not run aKernel and could boot it (PiHost sets it; else
// never, as on the desktop and in the tests).
extern std::function<bool(const std::string &aKernel)> gKernelMissing;
// Saved live settings that want another kernel than the running one: the
// instrument starts again at once, and its kernel switch restarts the Pi.
bool NeedsKernelRestart(const Settings &aSettings);

// Translates aConfig when live mode is on, logging what changed. false: the
// instrument does not run in live mode (logged); the caller does not start it.
bool Apply(const std::string &aBank, const std::string &aInstr, NebConfig &aConfig, Logger &aLog);

}  // namespace live
}  // namespace neb

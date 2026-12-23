// nebconfig.py: the nebconfig block of an instrument, one
// "key,value[,value...]" per line (in a .pd: one comment box per entry,
// "nebconfig key,value"). The JACK, kernel and run keys are not ported yet.
#pragma once

#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "settings.h"

namespace neb {

// A further line of the same page: the same value to one more path.
struct PageRoute {
    std::string path;
    double lo, hi;
    std::string curve;
};

// One page: or hold: page (name, path, min, max, curve, default, step, more):
// its first line makes it, a later line of the same key adds to more.
struct PageSpec {
    std::string name, path;
    double lo, hi;
    std::string curve;
    double value, step;
    std::vector<PageRoute> more;
};

using PageList = std::vector<PageSpec>;

// One osc: line: the control's value scaled to min..max, sent to path.
struct OscBinding {
    std::string control, path;
    double lo, hi;
    std::string curve;
};

// Where each bank's instruments are and their extension (INSTR_DIRS).
extern std::vector<std::pair<std::string, std::pair<std::string, std::string>>> INSTR_DIRS;
std::string instrumentDir(const std::string &bank);  // an unknown bank: instr's
std::string instrumentPath(const std::string &bank, const std::string &instr);

// The engines' OSC ports on 127.0.0.1. Pd and a program: their oscport entry
// overrides the default.
constexpr int SCLANG_PORT = 3010;
constexpr int PD_PORT = 3000;
constexpr int PROG_PORT = 3020;
// nebio's listener for every engine: /neb/led/..., /neb/sc/up.
constexpr int LISTEN_PORT = 3011;

extern const std::string SCSYNTH_PREFIX;  // "/scsynth/"
extern const std::string SCLANG_PREFIX;   // "/sclang/"
// Nebulae's own messages to every engine, under its prefix: never an
// instrument's route.
extern const std::vector<std::string> NEB_MESSAGES;
// And to sclang, which loads the patches.
extern const std::vector<std::string> SCLANG_RESERVED;
extern const std::set<std::string> SCLANG_RESERVED_PATHS;
// "/<prefix>/save", ...: an engine's own messages.
std::set<std::string> reservedPaths(const std::string &prefix);
// The OSC prefix of a program: "/" + its name, what an OSC
// address cannot hold as "_".
std::string oscPrefix(const std::string &name);
// The top of scsynth's 16384 control buses, out of reach of sclang's allocator.
constexpr int SCSYNTH_BUS_BASE = 16000;
constexpr int SCSYNTH_BUSES = 384;

// JACK of an SC or Pd instrument: blocksize, -n and -r lines.
// What a kernel line may ask for.
extern const std::vector<std::string> KERNELS;
extern const std::vector<int> BLOCK_SIZES;
constexpr int DEFAULT_BLOCK_SIZE = 128;
extern const std::vector<int> NPERIODS;
constexpr int DEFAULT_NPERIODS = 3;
constexpr int DEFAULT_SAMPLE_RATE = 48000;

// In the order the encoders first appear in the block.
using EncoderPageSpecs = std::vector<std::pair<std::string, PageList>>;
// Layer ("record", "record+file") -> its encoders, in block order.
using HoldPageSpecs = std::vector<std::pair<std::string, EncoderPageSpecs>>;

class NebConfig {
public:
    // A key given twice keeps its first place and the last values, except
    // osc:, page: and hold: lines, which all count.
    explicit NebConfig(const std::vector<std::string> &entries, std::string body = "");
    static NebConfig readFile(const std::string &path);  // PyError of textfile::read

    const std::vector<std::string> *entry(const std::string &name) const;  // nullptr: no such key
    std::optional<std::string> value(const std::string &name) const;
    std::string value(const std::string &name, const std::string &fallback) const;
    OrderedDict asDict() const;  // key -> list of str, as the handlers' configData

    std::string encoderType(const std::string &name) const;  // rawencoder, pages or hybrid
    double outputPeriod() const;                              // PyError ValueError: ksmps/sr not an int
    // Always empty, as in nebconfig.py.
    std::vector<std::string> holdWithTriggCombos() const { return {}; }
    std::string kernel() const;  // "normal" without a kernel line
    // PyError ValueError: not one of BLOCK_SIZES, NPERIODS, a positive rate.
    int blockSize() const;
    int nPeriods() const;
    int sampleRate() const;
    // The program a programs instrument runs, in the programs folder unless
    // absolute; nullopt: no run line.
    std::optional<std::string> run() const;
    // "playback": speed's osc: value is a playback speed, shown on the speed LEDs.
    std::optional<std::string> speedLeds() const;
    int oscPort(int def = PROG_PORT) const;  // PyError ValueError: not 1024..65535
    std::pair<std::vector<OscBinding>, std::vector<std::string>> oscBindings() const;
    std::pair<EncoderPageSpecs, std::vector<std::string>> encoderPages() const;
    std::pair<HoldPageSpecs, std::vector<std::string>> holdPages() const;
    // The names of the paths with this prefix in the osc:, page: and hold:
    // lines, in the order they first appear.
    std::vector<std::string> routeNames(const std::string &prefix) const;
    // name -> scsynth control bus of the "/scsynth/<name>" paths, in block order,
    // then of extra (the controls without an osc: line).
    std::vector<std::pair<std::string, int>> scsynthBuses(const std::vector<std::string> &extra = {}) const;
    // The paths of reserved (a bank's own messages) this block routes to, in
    // the order they first appear: an instrument with any is not loaded.
    std::vector<std::string> reservedRoutes(const std::set<std::string> &reserved) const;
    // What sclang needs to know, sent with /sclang/loadScFile.
    std::string scRoutes(const std::vector<std::string> &extra = {}) const;
    // Encoder -> its CV page; nullopt inside: "none". Only the encoders with a cv: line.
    std::vector<std::pair<std::string, std::optional<std::string>>> cvTargets() const;

    std::string body;

private:
    int choice(const std::string &key, const std::vector<int> &choices, int def) const;

    std::vector<std::pair<std::string, std::vector<std::string>>> entries_;
    std::vector<std::pair<std::string, std::vector<std::string>>> lines_;  // every entry in block order
};

}  // namespace neb

// The nebconfig block of an instrument, one
// "key,value[,value...]" per line (in a .pd: one comment box per entry,
// "nebconfig key,value").
#pragma once

#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "config/settings.h"

namespace neb {

// A further line of the same page: the same value to one more address. path
// is "<target>:<name>" as written; the handler makes it its engine's path.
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

// One send: line: the control's value scaled to min..max, sent to path
// ("<target>:<name>" as written).
struct SendBinding {
    std::string control, path;
    double lo, hi;
    std::string curve;
};

// Where each bank's instruments are and their extension (gInstrDirs).
extern std::vector<std::pair<std::string, std::pair<std::string, std::string>>> gInstrDirs;
std::string InstrumentDir(const std::string &aBank);  // an unknown bank: instr's
std::string InstrumentPath(const std::string &aBank, const std::string &aInstr);

// The engines' OSC ports on 127.0.0.1. Pd and a program: their oscport entry
// overrides the default.
constexpr int kSclangPort = 3010;
constexpr int kPdPort = 3000;
constexpr int kProgPort = 3020;
// SC's name in "/neb/<engine>/ready" and "/neb/<engine>/idle" (NebInterface).
constexpr const char *kScEngine = "sc";
// nebio's listener for every engine: /neb/led/..., /neb/<engine>/ready and /idle.
constexpr int kListenPort = 3011;
// Pd's control patch beside the instrument (pihost.cpp): "exit;" ends Pd.
constexpr int kPdControlPort = 3012;
// scsynth itself (sclang's server).
constexpr int kScsynthPort = 57110;
// The largest own buffer (-Z) scsynth can switch to while running
// (jack-own-buffer.patch, /cmd nebOwnBuffer).
constexpr int kScsynthMaxOwnBuffer = 8192;

extern const std::string kScsynthPrefix;  // "/scsynth/"
extern const std::string kSclangPrefix;   // "/sclang/"
// Nebulae's own messages to every engine, under its prefix: never an
// instrument's route.
extern const std::vector<std::string> kNebMessages;
// And to sclang, which loads the patches.
extern const std::vector<std::string> kSclangReserved;
extern const std::set<std::string> kSclangReservedPaths;
// "scsynth:freq" -> scsynth, freq; false: no target or name, a space, a second ":".
bool SplitAddress(const std::string &aAddress, std::string &aTarget, std::string &aName);
// "/<prefix>/save", ...: an engine's own messages.
std::set<std::string> ReservedPaths(const std::string &aPrefix);
// The OSC prefix of a program: "/" + its name, what an OSC
// address cannot hold as "_".
std::string OscPrefix(const std::string &aName);
// The top of scsynth's 16384 control buses, out of reach of sclang's allocator.
constexpr int kScsynthBusBase = 16000;
constexpr int kScsynthBuses = 384;

// JACK of an SC or Pd instrument: blocksize, -n and -r lines.
// What a kernel line may ask for.
extern const std::vector<std::string> kKernels;
extern const std::vector<int> kBlockSizes;
constexpr int kDefaultBlockSize = 128;
extern const std::vector<int> kNperiods;
constexpr int kDefaultNperiods = 3;
constexpr int kDefaultSampleRate = 48000;
// An engine's block size (-z) and own buffer (-Z, frames; 0: none, it
// computes in JACK's callback): scsynth's (Resources/engine_build/
// supercollider/README.md) and a program's (Programs/common/neb_jack_buffer.h).
extern const std::vector<int> kEngineBlockSizes;
constexpr int kDefaultEngineBlockSize = 64;
extern const std::vector<int> kOwnBuffers;
struct EngineBuffer {
    int blockSize = kDefaultEngineBlockSize;
    int buffer = 0;
    // On the card the engine's own sample rate; 0: JACK's.
    int rate = 0;
    bool operator==(const EngineBuffer &aO) const {
        return blockSize == aO.blockSize && buffer == aO.buffer && rate == aO.rate;
    }
    bool operator!=(const EngineBuffer &aO) const { return !(*this == aO); }
};

// In the order the encoders first appear in the block.
using EncoderPageSpecs = std::vector<std::pair<std::string, PageList>>;
// Layer ("record", "record+file") -> its encoders, in block order.
using HoldPageSpecs = std::vector<std::pair<std::string, EncoderPageSpecs>>;

class NebConfig {
public:
    // A key given twice keeps its first place and the last values, except
    // send:, page: and hold: lines, which all count.
    explicit NebConfig(const std::vector<std::string> &aEntries, std::string aBody = "");
    // nullopt and aError when the file cannot be read.
    static std::optional<NebConfig> ReadFile(const std::string &aPath, std::string *aError = nullptr);

    const std::vector<std::string> *Entry(const std::string &aName) const;  // nullptr: no such key
    std::optional<std::string> Value(const std::string &aName) const;
    std::string Value(const std::string &aName, const std::string &aFallback) const;
    ConfigBlock AsConfigBlock() const;  // as the handlers' configData
    // Replaces a key's values, or adds the key at the end.
    void Set(const std::string &aKey, const std::vector<std::string> &aValues);

    std::string EncoderType(const std::string &aName) const;  // rawencoder, pages or hybrid
    // The checks below: nullopt and aError (what is wrong with the line) when
    // the value is not valid.
    std::optional<double> OutputPeriod(std::string *aError = nullptr) const;  // ksmps/sr whole numbers
    std::string Kernel() const;  // "normal" without a kernel line
    // One of kBlockSizes, kNperiods, a positive rate.
    std::optional<int> BlockSize(std::string *aError = nullptr) const;
    std::optional<int> NPeriods(std::string *aError = nullptr) const;
    std::optional<int> SampleRate(std::string *aError = nullptr) const;
    // One of kEngineBlockSizes, kOwnBuffers.
    std::optional<int> EngineBlockSize(std::string *aError = nullptr) const;
    std::optional<int> OwnBuffer(std::string *aError = nullptr) const;
    // A Pd instrument's own buffer (-audiobuf, ms as Pd's flag); 0: none.
    std::optional<int> PdAudioBuf(std::string *aError = nullptr) const;  // 0..1000
    // The program a programs instrument runs, in the programs folder unless
    // absolute; nullopt: no run line.
    std::optional<std::string> Run() const;
    // "playback": speed's send: value is a playback speed, shown on the speed LEDs.
    std::optional<std::string> SpeedLeds() const;
    std::optional<int> OscPort(int aDef = kProgPort, std::string *aError = nullptr) const;  // 1024..65535
    // An osc: line (the old key) is an error.
    std::pair<std::vector<SendBinding>, std::vector<std::string>> SendBindings() const;
    std::pair<EncoderPageSpecs, std::vector<std::string>> PageSpecs() const;
    std::pair<HoldPageSpecs, std::vector<std::string>> HoldPages() const;
    // The names of this target's addresses in the send:, page: and hold:
    // lines, in the order they first appear.
    std::vector<std::string> RouteNames(const std::string &aTarget) const;
    // Every valid address of those lines once, in block order.
    std::vector<std::string> Addresses() const;
    // name -> scsynth control bus of the "scsynth:<name>" addresses, in block order.
    std::vector<std::pair<std::string, int>> ScsynthBuses() const;
    // What sclang needs to know, sent with /sclang/loadScFile.
    std::string ScRoutes() const;
    // Encoder -> its CV page; nullopt inside: "none". Only the encoders with a cv: line.
    std::vector<std::pair<std::string, std::optional<std::string>>> CvTargets() const;

    std::string mBody;

private:
    std::optional<int> Choice(const std::string &aKey, const std::vector<int> &aChoices, int aDef,
                              std::string *aError) const;

    std::vector<std::pair<std::string, std::vector<std::string>>> mEntries;
    std::vector<std::pair<std::string, std::vector<std::string>>> mLines;  // every entry in block order
};

}  // namespace neb

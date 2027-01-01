#include "config/nebconfig.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <set>

#include "util/textfile.h"

namespace neb {

const std::string kScsynthPrefix = "/scsynth/";
const std::string kSclangPrefix = "/sclang/";
const std::vector<std::string> kNebMessages = {"save", "enc/pitch", "enc/speed", "enc/pitch/click", "enc/speed/click"};
const std::vector<std::string> kSclangReserved = {"loadScFile", "hasbeenloaded", "quit", "free"};

const std::set<std::string> kSclangReservedPaths = [] {
    std::set<std::string> paths;
    for (auto &name : kNebMessages) paths.insert(kSclangPrefix + name);
    for (auto &name : kSclangReserved) paths.insert(kSclangPrefix + name);
    return paths;
}();

std::vector<std::pair<std::string, std::pair<std::string, std::string>>> gInstrDirs = {
    {"instr", {"/home/alarm/instr/", ".instr"}},
    {"supercollider", {"/home/alarm/sc/", ".scd"}},
    {"puredata", {"/home/alarm/pd/", ".pd"}},
    {"programs", {"/home/alarm/prog/", ".prog"}}};

namespace {
const std::pair<std::string, std::string> &BankDirs(const std::string &aBank) {
    for (auto &kv : gInstrDirs)
        if (kv.first == aBank) return kv.second;
    return gInstrDirs.front().second;
}
}  // namespace

std::string InstrumentDir(const std::string &aBank) { return BankDirs(aBank).first; }

std::string InstrumentPath(const std::string &aBank, const std::string &aInstr) {
    auto &d = BankDirs(aBank);
    return d.first + aInstr + d.second;
}

std::set<std::string> ReservedPaths(const std::string &aPrefix) {
    std::set<std::string> paths;
    for (auto &name : kNebMessages) paths.insert(aPrefix + "/" + name);
    return paths;
}

bool SplitAddress(const std::string &aAddress, std::string &aTarget, std::string &aName) {
    size_t colon = aAddress.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= aAddress.size()) return false;
    if (aAddress.find(':', colon + 1) != std::string::npos) return false;
    if (std::any_of(aAddress.begin(), aAddress.end(), [](unsigned char aC) { return std::isspace(aC); })) return false;
    aTarget = aAddress.substr(0, colon);
    aName = aAddress.substr(colon + 1);
    return true;
}

std::string OscPrefix(const std::string &aName) {
    std::string out = "/";
    for (unsigned char c : aName) {
        // UTF-8: one "_" per character (its continuation bytes are skipped).
        if (c >= 0x80 && c < 0xC0) continue;
        out += (std::isalnum(c) || c == '_' || c == '.' || c == '-') ? static_cast<char>(c) : '_';
    }
    return out;
}

namespace {

const double kPageStep = 0.01;
const char *gPageFields = "<target>:<name>,<min>,<max>[,curve[,default[,step]]]";
const std::vector<std::string> kEncoders = {"speed", "pitch"};
const std::vector<std::string> kHoldButtons = {"record", "file", "reset", "freeze", "source"};
const std::vector<std::string> kOscCurves = {"lin", "exp", "int", "raw"};
const char *gCurveError = "curve one of ('lin', 'exp', 'int', 'raw')";

bool Contains(const std::vector<std::string> &aList, const std::string &aX) {
    return std::find(aList.begin(), aList.end(), aX) != aList.end();
}

bool StartsWith(const std::string &aS, const std::string &aPrefix) { return aS.compare(0, aPrefix.size(), aPrefix) == 0; }

bool IsRouteKey(const std::string &aKey) {
    return StartsWith(aKey, "send:") || StartsWith(aKey, "page:") || StartsWith(aKey, "hold:");
}

std::string Lower(std::string aS) {
    for (auto &c : aS) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return aS;
}

std::vector<std::string> Split(const std::string &aS, char aSep) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t p = aS.find(aSep, start);
        out.push_back(aS.substr(start, p == std::string::npos ? std::string::npos : p - start));
        if (p == std::string::npos) return out;
        start = p + 1;
    }
}

std::string Join(const std::vector<std::string> &aParts, const std::string &aSep) {
    std::string out;
    for (size_t k = 0; k < aParts.size(); ++k) out += (k ? aSep : "") + aParts[k];
    return out;
}

// A value in quotes for an error text, its special characters escaped.
std::string Quoted(const std::string &aS) {
    char q = aS.find('\'') != std::string::npos && aS.find('"') == std::string::npos ? '"' : '\'';
    std::string out(1, q);
    for (char c : aS) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c == q) out += std::string("\\") + c;
        else out += c;
    }
    return out + q;
}

// The number at values[i]; nullopt and the error if it is none.
std::optional<double> NumberAt(const std::vector<std::string> &aValues, size_t aI, std::string &aError) {
    auto f = ParseDouble(aValues[aI]);
    if (!f) aError = "could not convert string to float: " + Quoted(aValues[aI]);
    return f;
}

// address,min,max[,curve], how send: and page: lines start; false and the error if bad.
bool ReadRoute(const std::vector<std::string> &aValues, const std::string &aUsage, PageRoute &aRoute,
               std::string &aError) {
    std::string target, name;
    if (aValues.size() < 3 || !SplitAddress(aValues[0], target, name)) {
        aError = aUsage;
        return false;
    }
    auto lo = NumberAt(aValues, 1, aError);
    auto hi = lo ? NumberAt(aValues, 2, aError) : std::nullopt;
    if (!hi) return false;
    if (!std::isfinite(*lo) || !std::isfinite(*hi)) {
        aError = "min and max: finite numbers";
        return false;
    }
    std::string curve = aValues.size() > 3 && !aValues[3].empty() ? Lower(aValues[3]) : "lin";
    if (!Contains(kOscCurves, curve)) {
        aError = gCurveError;
        return false;
    }
    if (curve == "exp" && (*lo <= 0 || *hi <= 0 || !std::isfinite(*hi / *lo))) {
        aError = "exp needs min and max > 0";
        return false;
    }
    aRoute = PageRoute{aValues[0], *lo, *hi, curve};
    return true;
}

std::optional<PageSpec> PageFields(const std::string &aName, const std::vector<std::string> &aValues,
                                   const std::string &aUsage, std::string &aError) {
    PageRoute route;
    if (!ReadRoute(aValues, aUsage, route, aError)) return std::nullopt;
    std::optional<double> value = 0.0, step = kPageStep;
    if (aValues.size() > 4 && !aValues[4].empty()) value = NumberAt(aValues, 4, aError);
    if (value && aValues.size() > 5 && !aValues[5].empty()) step = NumberAt(aValues, 5, aError);
    if (!value || !step) return std::nullopt;
    if (!(0.0 < *step && *step <= 1.0)) {
        aError = "step: a part of the range per click, 0 < step <= 1";
        return std::nullopt;
    }
    // NaN: 0, as max(0.0, nan)
    double v = *value > 0.0 ? *value : 0.0;
    v = v < 1.0 ? v : 1.0;
    return PageSpec{aName, route.path, route.lo, route.hi, route.curve, v, *step, {}};
}

std::vector<std::string> Stripped(const std::vector<std::string> &aValues) {
    std::vector<std::string> out;
    for (auto &v : aValues) out.push_back(Strip(v));
    return out;
}

template <class T>
T &Slot(std::vector<std::pair<std::string, T>> &aList, const std::string &aKey) {
    for (auto &kv : aList)
        if (kv.first == aKey) return kv.second;
    aList.emplace_back(aKey, T());
    return aList.back().second;
}

// Where a page key's first line went: its list (by its keys) and index.
struct Seen {
    std::string outer, inner;
    size_t index;
};

// A page's first line makes it; a later line of the same key adds a destination.
void AddPage(PageList &aList, std::vector<std::pair<std::string, Seen>> &aSeen, const std::string &aKey,
             PageSpec aSpec, const std::string &aOuter, const std::string &aInner,
             const std::function<PageList &(const Seen &)> &aListOf) {
    for (auto &kv : aSeen)
        if (kv.first == aKey) {
            aListOf(kv.second)[kv.second.index].more.push_back(PageRoute{aSpec.path, aSpec.lo, aSpec.hi, aSpec.curve});
            return;
        }
    aSeen.emplace_back(aKey, Seen{aOuter, aInner, aList.size()});
    aList.push_back(std::move(aSpec));
}

bool IsSpace(char aC) { return aC == ' ' || aC == '\t' || aC == '\n' || aC == '\r' || aC == '\f' || aC == '\v'; }

// White space runs as one space, none at the ends.
std::string Squeeze(const std::string &aText) {
    std::string out;
    size_t i = 0;
    while (i < aText.size()) {
        while (i < aText.size() && IsSpace(aText[i])) ++i;
        size_t start = i;
        while (i < aText.size() && !IsSpace(aText[i])) ++i;
        if (i > start) out += (out.empty() ? "" : " ") + aText.substr(start, i - start);
    }
    return out;
}

bool IsNumber(const std::string &aT, size_t &aI) {  // -?\d+ at i
    size_t start = aI;
    if (aI < aT.size() && aT[aI] == '-') ++aI;
    size_t digits = aI;
    while (aI < aT.size() && std::isdigit(static_cast<unsigned char>(aT[aI]))) ++aI;
    if (aI == digits) {
        aI = start;
        return false;
    }
    return true;
}

std::string ReplaceAll(std::string aS, const std::string &aFrom, const std::string &aTo) {
    for (size_t p = 0; (p = aS.find(aFrom, p)) != std::string::npos; p += aTo.size()) aS.replace(p, aFrom.size(), aTo);
    return aS;
}

// One Pd statement as a nebconfig entry: "#X text <x> <y> nebconfig <entry>".
std::optional<std::string> PdEntry(const std::string &aStatement) {
    std::string t = Squeeze(aStatement);
    const std::string head = "#X text ";
    if (!StartsWith(t, head)) return std::nullopt;
    size_t i = head.size();
    if (!IsNumber(t, i) || i >= t.size() || t[i++] != ' ') return std::nullopt;
    if (!IsNumber(t, i) || i >= t.size() || t[i++] != ' ') return std::nullopt;
    if (t.compare(i, 9, "nebconfig") != 0) return std::nullopt;
    i += 9;
    if (i >= t.size() || t[i] != ' ') return std::nullopt;
    std::string entry = t.substr(i + 1);
    if (!entry.empty() && entry.back() == ';') entry.pop_back();
    entry = ReplaceAll(ReplaceAll(ReplaceAll(entry, "\\,", ","), "\\;", ";"), "\\$", "$");
    entry = Strip(entry);
    std::string joined;  // re.sub(r"\s*,\s*", ",", ...)
    for (size_t k = 0; k < entry.size(); ++k) {
        if (entry[k] == ',') {
            while (!joined.empty() && IsSpace(joined.back())) joined.pop_back();
            joined += ',';
            while (k + 1 < entry.size() && IsSpace(entry[k + 1])) ++k;
        } else {
            joined += entry[k];
        }
    }
    size_t f = joined.rfind(",f ");  // the box width ", f 20"
    if (f != std::string::npos && f + 3 < joined.size() &&
        std::all_of(joined.begin() + static_cast<long>(f) + 3, joined.end(),
                    [](char aC) { return std::isdigit(static_cast<unsigned char>(aC)); }))
        joined.erase(f);
    return joined;
}

// A .pd file's statements end in an unescaped ";" before a line end.
std::vector<std::string> PdEntries(const std::string &aText) {
    std::vector<std::string> entries;
    size_t start = 0, i = 0;
    auto take = [&](size_t aEnd) {
        if (auto e = PdEntry(aText.substr(start, aEnd - start))) entries.push_back(*e);
    };
    while (i < aText.size()) {
        if (aText[i] == ';' && !(i > 0 && aText[i - 1] == '\\')) {
            size_t k = i + 1;
            while (k < aText.size() && (aText[k] == ' ' || aText[k] == '\t')) ++k;
            if (k < aText.size() && aText[k] == '\r') ++k;
            if (k < aText.size() && aText[k] == '\n') {
                take(i);
                start = i = k + 1;
                continue;
            }
        }
        ++i;
    }
    take(aText.size());
    return entries;
}

}  // namespace

NebConfig::NebConfig(const std::vector<std::string> &aEntries, std::string aBody) : mBody(std::move(aBody)) {
    for (auto &raw : aEntries) {
        std::string line = Rstrip(raw);
        if (line.empty() || StartsWith(Strip(line), "#")) continue;
        std::vector<std::string> values = Split(line, ',');
        std::string key = values.front();
        values.erase(values.begin());
        mLines.emplace_back(key, values);
        Slot(mEntries, key) = values;
    }
}

void NebConfig::Set(const std::string &aKey, const std::vector<std::string> &aValues) {
    Slot(mEntries, aKey) = aValues;
    for (auto &line : mLines) {
        if (line.first == aKey) {
            line.second = aValues;
            return;
        }
    }
    mLines.emplace_back(aKey, aValues);
}

std::optional<NebConfig> NebConfig::ReadFile(const std::string &aPath, std::string *aError) {
    textfile::ReadError error;
    auto read = textfile::Read(aPath, &error);
    if (!read) {
        if (aError) *aError = error.text;
        return std::nullopt;
    }
    const std::string &text = *read;
    if (aPath.size() >= 3 && aPath.compare(aPath.size() - 3, 3, ".pd") == 0) return NebConfig(PdEntries(text), text);
    std::vector<std::string> entries;
    std::string body;
    bool inside = false;
    size_t start = 0;
    while (start < text.size()) {
        size_t nl = text.find('\n', start);
        size_t end = nl == std::string::npos ? text.size() : nl + 1;
        std::string line = text.substr(start, end - start);
        start = end;
        if (StartsWith(line, "nebconfigbegin")) inside = true;
        if (inside) {
            if (StartsWith(line, "nebconfigend"))
                inside = false;
            else if (!StartsWith(line, "nebconfigbegin"))
                entries.push_back(line);
        } else {
            body += line;
        }
    }
    return NebConfig(entries, body);
}

const std::vector<std::string> *NebConfig::Entry(const std::string &aName) const {
    for (auto &kv : mEntries)
        if (kv.first == aName) return &kv.second;
    return nullptr;
}

std::optional<std::string> NebConfig::Value(const std::string &aName) const {
    auto *values = Entry(aName);
    if (!values || values->empty()) return std::nullopt;
    return values->front();
}

std::string NebConfig::Value(const std::string &aName, const std::string &aFallback) const {
    return Value(aName).value_or(aFallback);
}

ConfigBlock NebConfig::AsConfigBlock() const {
    ConfigBlock d;
    for (auto &kv : mEntries) d[kv.first] = kv.second;
    return d;
}

// pages only with at least one valid page: an encoder without one is hybrid.
std::string NebConfig::EncoderType(const std::string &aName) const {
    std::string v = Lower(Strip(Value(aName, "")));
    if (v == "rawencoder") return v;
    for (auto &kv : PageSpecs().first)
        if (kv.first == aName && !kv.second.empty()) return "pages";
    return "hybrid";
}

namespace {
template <class T>
std::optional<T> Invalid(std::string *aError, const std::string &aText) {
    if (aError) *aError = aText;
    return std::nullopt;
}
}  // namespace

std::optional<double> NebConfig::OutputPeriod(std::string *aError) const {
    auto ksmps = ParseInt(Value("ksmps", "128"));
    auto sr = ParseInt(Value("sr", "48000"));
    if (!ksmps || !sr) return Invalid<double>(aError, "ksmps and sr must be whole numbers");
    if (*sr == 0) return Invalid<double>(aError, "sr 0");
    double blockMs = (static_cast<double>(*ksmps) / static_cast<double>(*sr)) * 1000.0;
    double period = blockMs * 75;
    return period > 100.0 ? period : 100.0;
}

std::optional<std::string> NebConfig::SpeedLeds() const {
    std::string v = Lower(Strip(Value("speedleds", "")));
    if (v == "playback" || v == "off") return v;
    return std::nullopt;
}

std::optional<int> NebConfig::OscPort(int aDef, std::string *aError) const {
    auto v = Value("oscport");
    if (!v) return aDef;
    long long port = ParseInt(*v).value_or(0);
    if (!(1024 <= port && port <= 65535))
        return Invalid<int>(aError, "oscport " + Quoted(*v) + ": a UDP port, 1024..65535");
    return static_cast<int>(port);
}

const std::vector<std::string> kKernels = {"rt", "normal", "any"};
const std::vector<int> kBlockSizes = {32, 64, 128, 256, 512, 1024};
const std::vector<int> kNperiods = {2, 3, 4};
const std::vector<int> kEngineBlockSizes = {16, 32, 64, 128, 256, 512, 1024};
const std::vector<int> kOwnBuffers = {0, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384};

std::string NebConfig::Kernel() const {
    auto v = Value("kernel");
    return v ? Lower(Strip(*v)) : "normal";
}

std::optional<int> NebConfig::Choice(const std::string &aKey, const std::vector<int> &aChoices, int aDef,
                                     std::string *aError) const {
    auto v = Value(aKey);
    if (!v) return aDef;
    auto number = ParseInt(*v);
    if (!number || std::find(aChoices.begin(), aChoices.end(), *number) == aChoices.end()) {
        std::string list;
        for (int c : aChoices) list += (list.empty() ? "" : ", ") + std::to_string(c);
        return Invalid<int>(aError, aKey + " " + Quoted(*v) + ": one of (" + list + ")");
    }
    return static_cast<int>(*number);
}

std::optional<int> NebConfig::BlockSize(std::string *aError) const {
    return Choice("blocksize", kBlockSizes, kDefaultBlockSize, aError);
}

std::optional<int> NebConfig::NPeriods(std::string *aError) const {
    return Choice("-n", kNperiods, kDefaultNperiods, aError);
}

std::optional<int> NebConfig::EngineBlockSize(std::string *aError) const {
    return Choice("-z", kEngineBlockSizes, kDefaultEngineBlockSize, aError);
}

std::optional<int> NebConfig::OwnBuffer(std::string *aError) const { return Choice("-Z", kOwnBuffers, 0, aError); }

std::optional<int> NebConfig::PdAudioBuf(std::string *aError) const {
    auto v = Value("-audiobuf");
    if (!v) return 0;
    long long ms = ParseInt(*v).value_or(-1);
    if (!(0 <= ms && ms <= 1000))
        return Invalid<int>(aError, "-audiobuf " + Quoted(*v) + ": milliseconds, 0..1000");
    return static_cast<int>(ms);
}

std::optional<int> NebConfig::SampleRate(std::string *aError) const {
    auto v = Value("-r");
    if (!v) return kDefaultSampleRate;
    long long rate = ParseInt(*v).value_or(0);
    if (rate <= 0) return Invalid<int>(aError, "-r " + Quoted(*v) + ": a sample rate in Hz, e.g. 48000");
    return static_cast<int>(rate);
}

std::optional<std::string> NebConfig::Run() const {
    auto v = Value("run");
    if (!v || Strip(*v).empty()) return std::nullopt;
    std::string program = Strip(*v);
    if (!program.empty() && program[0] == '/') return program;
    return InstrumentDir("programs") + program;
}

std::pair<std::vector<SendBinding>, std::vector<std::string>> NebConfig::SendBindings() const {
    std::vector<SendBinding> bindings;
    std::vector<std::string> errors;
    const std::string usage = "send:<control>,<target>:<name>,<min>,<max>[,curve]";
    for (auto &kv : mLines) {
        if (StartsWith(kv.first, "osc:")) {
            errors.push_back(kv.first + "," + Join(Stripped(kv.second), ",") + ": osc: is now " + usage);
            continue;
        }
        if (!StartsWith(kv.first, "send:")) continue;
        std::string control = Strip(kv.first.substr(5));
        auto values = Stripped(kv.second);
        PageRoute route;
        std::string error = usage;
        if (!control.empty() && ReadRoute(values, usage, route, error))
            bindings.push_back(SendBinding{control, route.path, route.lo, route.hi, route.curve});
        else
            errors.push_back(kv.first + "," + Join(values, ",") + ": " + error);
    }
    return {bindings, errors};
}

std::pair<EncoderPageSpecs, std::vector<std::string>> NebConfig::PageSpecs() const {
    EncoderPageSpecs pages;
    std::vector<std::string> errors;
    std::vector<std::pair<std::string, Seen>> seen;
    auto listOf = [&](const Seen &aS) -> PageList & { return Slot(pages, aS.outer); };
    std::string usage = std::string("page:<speed|pitch>:<name>,") + gPageFields;
    for (auto &kv : mLines) {
        if (!StartsWith(kv.first, "page:")) continue;
        auto values = Stripped(kv.second);
        auto parts = Split(kv.first, ':');
        std::string error = usage;
        std::optional<PageSpec> spec;
        if (parts.size() == 3 && Contains(kEncoders, parts[1]) && !parts[2].empty())
            spec = PageFields(parts[2], values, usage, error);
        if (spec)
            AddPage(Slot(pages, parts[1]), seen, kv.first, std::move(*spec), parts[1], "", listOf);
        else
            errors.push_back(kv.first + "," + Join(values, ",") + ": " + error);
    }
    return {pages, errors};
}

std::pair<HoldPageSpecs, std::vector<std::string>> NebConfig::HoldPages() const {
    HoldPageSpecs holds;
    std::vector<std::string> errors;
    std::vector<std::pair<std::string, Seen>> seen;
    auto listOf = [&](const Seen &aS) -> PageList & { return Slot(Slot(holds, aS.outer), aS.inner); };
    std::string usage = "hold:<" + Join(kHoldButtons, "|") + ">[+<button>]:<speed|pitch>:<name>," + gPageFields;
    for (auto &kv : mLines) {
        if (!StartsWith(kv.first, "hold:")) continue;
        auto values = Stripped(kv.second);
        auto parts = Split(kv.first, ':');
        std::string error = usage;
        std::optional<PageSpec> spec;
        if (parts.size() == 4 && Contains(kEncoders, parts[2]) && !parts[3].empty()) {
            auto buttons = Split(parts[1], '+');
            std::set<std::string> unique(buttons.begin(), buttons.end());
            bool known = std::all_of(buttons.begin(), buttons.end(),
                                     [](const std::string &aB) { return Contains(kHoldButtons, aB); });
            if (buttons.size() <= 2 && unique.size() == buttons.size() && known)
                spec = PageFields(parts[3], values, usage, error);
        }
        if (spec)
            AddPage(Slot(Slot(holds, parts[1]), parts[2]), seen, kv.first, std::move(*spec), parts[1], parts[2],
                    listOf);
        else
            errors.push_back(kv.first + "," + Join(values, ",") + ": " + error);
    }
    return {holds, errors};
}

std::vector<std::string> NebConfig::RouteNames(const std::string &aTarget) const {
    std::vector<std::string> names;
    for (auto &address : Addresses()) {
        std::string target, name;
        if (SplitAddress(address, target, name) && target == aTarget && !Contains(names, name)) names.push_back(name);
    }
    return names;
}

std::vector<std::string> NebConfig::Addresses() const {
    std::vector<std::string> addresses;
    for (auto &kv : mLines) {
        if (!IsRouteKey(kv.first) || kv.second.empty()) continue;
        std::string address = Strip(kv.second.front());
        std::string target, name;
        if (SplitAddress(address, target, name) && !Contains(addresses, address)) addresses.push_back(address);
    }
    return addresses;
}

std::vector<std::pair<std::string, int>> NebConfig::ScsynthBuses() const {
    std::vector<std::pair<std::string, int>> buses;
    auto names = RouteNames("scsynth");
    for (size_t i = 0; i < names.size() && i < static_cast<size_t>(kScsynthBuses); ++i)
        buses.emplace_back(names[i], kScsynthBusBase + static_cast<int>(i));
    return buses;
}

std::string NebConfig::ScRoutes() const {
    std::vector<std::string> routes;
    for (auto &[name, bus] : ScsynthBuses()) routes.push_back("scsynth:" + name + "=" + std::to_string(bus));
    for (auto &name : RouteNames("sclang")) routes.push_back("sclang:" + name);
    return Join(routes, " ");
}

std::vector<std::pair<std::string, std::optional<std::string>>> NebConfig::CvTargets() const {
    std::vector<std::pair<std::string, std::optional<std::string>>> targets;
    for (auto &encoder : kEncoders) {
        auto v = Value("cv:" + encoder);
        if (!v) continue;
        std::string target = Strip(*v);
        targets.emplace_back(encoder, target.empty() || target == "none" ? std::nullopt
                                                                         : std::optional<std::string>(target));
    }
    return targets;
}

}  // namespace neb

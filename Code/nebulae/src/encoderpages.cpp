#include "encoderpages.h"
#include "nebassert.h"

#include "fastmath.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "posix_compat.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "textfile.h"

namespace neb {

const Colour kPageColours[5] = {
    {4095, 4095, 4095},
    {4095, 0, 0},     // red
    {0, 600, 4095},   // blue
    {0, 4095, 300},   // green
    {4095, 0, 2600},  // pink
};
const Colour kHoldColour = {0, 4095, 4095};
const Colour kHold2Colour = {4095, 2000, 0};

namespace {
double Clamp01(double aV) { return ClampTo(aV, 0.0, 1.0); }

// Length of a str.splitlines() separator at text[i] (UTF-8), 0 if none.
size_t LineBreak(const std::string &aText, size_t aI) {
    static const char *const kMulti[] = {"\r\n", "\xc2\x85", "\xe2\x80\xa8", "\xe2\x80\xa9"};
    for (const char *m : kMulti)
        if (aText.compare(aI, std::strlen(m), m) == 0) return std::strlen(m);
    return std::strchr("\r\n\v\f\x1c\x1d\x1e", aText[aI]) && aText[aI] ? 1 : 0;
}

// str.splitlines() of UTF-8 text.
std::vector<std::string> Splitlines(const std::string &aText) {
    std::vector<std::string> out;
    size_t start = 0, i = 0;
    while (i < aText.size()) {
        size_t n = LineBreak(aText, i);
        if (n == 0) {
            ++i;
            continue;
        }
        out.push_back(aText.substr(start, i - start));
        i += n;
        start = i;
    }
    if (start < aText.size()) out.push_back(aText.substr(start));
    return out;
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

const EncoderPages *Find(const EncoderMap &aM, const std::string &aName) {
    for (auto &kv : aM)
        if (kv.first == aName) return kv.second;
    return nullptr;
}
}  // namespace

double Scale(double aValue, double aLo, double aHi, const std::string &aCurve) {
    if (aCurve == "raw") return aValue;
    double v = aValue > 0.0 ? aValue : 0.0;
    v = v < 1.0 ? v : 1.0;
    if (aCurve == "exp") return aLo * std::pow(aHi / aLo, v);
    double out = aLo + (aHi - aLo) * v;
    // + 0.0: no -0 to the engine.
    if (aCurve == "int") return std::nearbyint(out) + 0.0;
    return out;
}

double Pulse(double aNowMs) {
    double phase = std::fmod(aNowMs, kPagePulseMs) / static_cast<double>(kPagePulseMs);
    return kPageDimLow + (kPageDimHigh - kPageDimLow) * 0.5 * (1.0 - std::cos(2.0 * M_PI * phase));
}

EncoderPages::EncoderPages(std::string aEncoder, std::vector<Page *> aPages, std::optional<std::string> aTarget,
                           std::optional<Colour> aHold)
    : encoder(std::move(aEncoder)), pages(std::move(aPages)), hold(aHold) {
    if (aTarget) {
        for (auto &n : Names())
            if (n == *aTarget) cvTarget = aTarget;
    }
}

std::vector<std::string> EncoderPages::Names() const {
    std::vector<std::string> out;
    for (auto *p : pages) out.push_back(p->name);
    return out;
}

Page &EncoderPages::CurrentPage() {
    NEB_ASSERT(current < pages.size(), "page %zu of %zu", current, pages.size());
    return *pages[current];
}

void EncoderPages::Step(double aSteps) { Move(aSteps * CurrentPage().step); }

void EncoderPages::Move(double aAmount) {
    Page &p = CurrentPage();
    p.value = Clamp01(RoundDecimals<6>(p.value + aAmount));
}

void EncoderPages::NextPage() {
    NEB_ASSERT(!pages.empty(), "%s: no pages", encoder.c_str());
    current = (current + 1) % pages.size();
}

void EncoderPages::SetCandidate(bool aOn) {
    if (aOn) {
        candidate = CurrentPage().name;
    } else {
        const std::string &shown = CurrentPage().name;
        if (candidate && *candidate == shown) candidate.reset();
    }
}

bool EncoderPages::CandidateShown() {
    const std::string &shown = CurrentPage().name;
    return candidate && *candidate == shown;
}

bool EncoderPages::CommitCandidate() {
    bool changed = candidate != cvTarget;
    cvTarget = candidate;
    return changed;
}

double EncoderPages::WithCv(const Page &aP, double aCv) const {
    return Clamp01((cvTarget && aP.name == *cvTarget) ? aP.value + aCv : aP.value);
}

std::vector<std::pair<std::string, double>> EncoderPages::Outputs(double aCv) const {
    std::vector<std::pair<std::string, double>> out;
    EachOutput(aCv, [&](const std::string &aPath, double aValue) { out.emplace_back(aPath, aValue); });
    return out;
}

Colour EncoderPages::PageColour(long long aIndex) const {
    if (hold && aIndex == 0) return *hold;
    long long k = aIndex % 5;
    if (k < 0) k += 5;
    return kPageColours[k];
}

void PageState::Load(const EncoderMap &aEncoders) {
    std::string text;
    try {
        text = textfile::Read(path);
    } catch (const PyError &e) {
        if (!textfile::IsOsError(e.type)) throw;
        return;
    }
    for (const std::string &line : Splitlines(text)) {
        std::vector<std::string> parts = Split(Strip(line), ',');
        if (parts.size() < 3) continue;
        auto *pages = const_cast<EncoderPages *>(Find(aEncoders, parts[1]));
        if (!pages) continue;
        std::vector<std::string> names = pages->Names();
        auto at = std::find(names.begin(), names.end(), parts[2]);
        if (parts[0] == "value" && parts.size() == 4 && at != names.end()) {
            auto v = ParseDouble(parts[3]);
            if (v) pages->pages[at - names.begin()]->value = Clamp01(*v);
        } else if (parts[0] == "cv") {
            if (parts[2] == "none")
                pages->cvTarget.reset();
            else if (at != names.end())
                pages->cvTarget = parts[2];
        }
    }
}

void PageState::SaveIfDue(double aNow, const EncoderMap &aEncoders) {
    if (!dirtyTime || aNow - *dirtyTime < kSaveDelayMs) return;
    dirtyTime.reset();
    Save(aEncoders);
}

static bool Makedirs(const std::string &aDir) {
    if (aDir.empty()) return false;  // os.makedirs("") raises
    std::string partial;
    for (size_t i = 0; i <= aDir.size(); ++i) {
        if (i == aDir.size() || aDir[i] == '/') {
            if (!partial.empty() && ::mkdir(partial.c_str(), 0777) != 0 && errno != EEXIST) return false;
        }
        if (i < aDir.size()) partial += aDir[i];
    }
    return true;
}

void PageState::Save(const EncoderMap &aEncoders) {
    std::string text;
    for (auto &kv : aEncoders) {
        for (auto *p : kv.second->pages) {
            text += "value," + kv.first + "," + p->name + "," + NumText(RoundDecimals<4>(p->value)) + "\n";
        }
        const auto &t = kv.second->cvTarget;
        text += "cv," + kv.first + "," + (t && !t->empty() ? *t : std::string("none")) + "\n";
    }
    if (text.empty()) text = "\n";  // "\n".join([]) + "\n"
    size_t slash = path.find_last_of('/');
    std::string dir = slash == std::string::npos ? "" : path.substr(0, slash);
    std::string err;
    if (!Makedirs(dir)) {
        NLOG(mLog, ERROR, "Could not save %s: %s", path.c_str(), "makedirs");
        return;
    }
    if (!textfile::WriteAtomic(path, text, err)) {
        NLOG(mLog, ERROR, "Could not save %s: %s", path.c_str(), err.c_str());
    }
}

}  // namespace neb

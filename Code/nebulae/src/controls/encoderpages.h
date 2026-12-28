// Several values on the speed or pitch encoder ("page:" and
// "cv:" lines in the nebconfig block), saved in <name>.pages.
#pragma once

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "util/classlogger.h"
#include "util/textnum.h"

namespace neb {

constexpr const char *kPagesExt = ".pages";
constexpr double kPageStep = 0.01;
constexpr double kPageJump = 0.2;
constexpr int kPageJumpDelayMs = 125;
constexpr int kSaveDelayMs = 1000;
constexpr double kChooseBright = 0.4;
constexpr int kPagePulseMs = 88;
constexpr double kPageDimLow = 0.0, kPageDimHigh = 0.01;

using Colour = std::array<int, 3>;
// Page 1 has no colour, like the plain encoder.
extern const Colour kPageColours[5];
extern const Colour kHoldColour;   // cyan
extern const Colour kHold2Colour;  // orange

// 0..1 to lo..hi: lin, exp or int (rounded); raw: the value as it is. lo and hi as
// nebconfig checks them: finite, for exp both > 0.
double Scale(double aValue, double aLo, double aHi, const std::string &aCurve);
double Pulse(double aNowMs);

// A further destination of a page's value (a page: line given twice, e.g. to
// /sclang/ and /scsynth/).
struct PageTarget {
    std::string path;
    double lo, hi;
    std::string curve;
};

struct Page {
    Page(std::string aName, std::string aPath, double aLo, double aHi, std::string aCurve, double aValue,
         double aStep = kPageStep, std::vector<PageTarget> aMore = {})
        : name(std::move(aName)), path(std::move(aPath)), lo(aLo), hi(aHi), curve(std::move(aCurve)), value(aValue),
          step(aStep), more(std::move(aMore)) {}
    std::string name, path;
    double lo, hi;
    std::string curve;
    double value;  // 0..1
    double step;
    std::vector<PageTarget> more;
};

class EncoderPages {
public:
    EncoderPages(std::string aEncoder, std::vector<Page *> aPages, std::optional<std::string> aCvTarget,
                 std::optional<Colour> aHold = std::nullopt);
    std::vector<std::string> Names() const;
    // pages is never empty (an encoder without a valid page is not paged).
    Page &CurrentPage();
    void Step(double aSteps);
    void Move(double aAmount);
    void NextPage();
    void StartChoosing() { mCandidate = mCvTarget; }
    void SetCandidate(bool aOn);  // on: the CV goes to the page shown; off: to none, if it went here
    bool CandidateShown();
    bool CommitCandidate();
    double WithCv(const Page &aPage, double aCv) const;
    std::vector<std::pair<std::string, double>> Outputs(double aCv) const;
    // f(path, value) for each output, without the vector of outputs().
    template <class F>
    void EachOutput(double aCv, F &&aF) const {
        for (auto *p : mPages) {
            double v = WithCv(*p, aCv);
            aF(p->path, Scale(v, p->lo, p->hi, p->curve));
            for (auto &t : p->more) aF(t.path, Scale(v, t.lo, t.hi, t.curve));
        }
    }
    Colour PageColour(long long aIndex) const;
    bool Marked(long long aIndex) const { return aIndex > 0 || mHold; }

    std::string mEncoder;
    std::vector<Page *> mPages;
    size_t mCurrent = 0;
    std::optional<std::string> mCvTarget, mCandidate;
    std::optional<Colour> mHold;  // a hold: layer (its colour): no CV
};

using EncoderMap = std::vector<std::pair<std::string, EncoderPages *>>;  // in insertion order

// Lines "value,<encoder>,<page>,<0..1>" and "cv,<encoder>,<page|none>".
class PageState {
public:
    explicit PageState(std::string aPath) : mPath(std::move(aPath)) {}
    void Load(const EncoderMap &aEncoders);
    void Changed(double aNow) { mDirtyTime = aNow; }
    void SaveIfDue(double aNow, const EncoderMap &aEncoders);
    void Save(const EncoderMap &aEncoders);

    std::string mPath;
    std::optional<double> mDirtyTime;  // none: nothing to save

private:
    Logger mLog{"PageState"};
};

}  // namespace neb

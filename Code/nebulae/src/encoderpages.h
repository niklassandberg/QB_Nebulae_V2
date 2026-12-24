// encoderpages.py: several values on the speed or pitch encoder ("page:" and
// "cv:" lines in the nebconfig block), saved in <name>.pages.
#pragma once

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "classlogger.h"
#include "pyvalue.h"

namespace neb {

constexpr const char *PAGES_EXT = ".pages";
constexpr double PAGE_STEP = 0.01;
constexpr double PAGE_JUMP = 0.2;
constexpr int PAGE_JUMP_DELAY_MS = 125;
constexpr int SAVE_DELAY_MS = 1000;
constexpr int HOLD_MS = 500;
constexpr double CHOOSE_BRIGHT = 0.4;
constexpr int PAGE_PULSE_MS = 88;
constexpr double PAGE_DIM_LOW = 0.0, PAGE_DIM_HIGH = 0.01;

using Colour = std::array<int, 3>;
// Page 1 has no colour, like the plain encoder.
extern const Colour PAGE_COLOURS[5];
extern const Colour HOLD_COLOUR;   // cyan
extern const Colour HOLD2_COLOUR;  // orange

// 0..1 to lo..hi: lin, exp (lo, hi > 0) or int (rounded); raw: the value as it is. Always a float.
double scale(double value, double lo, double hi, const std::string &curve);
double pulse(double now_ms);

// A further destination of a page's value (a page: line given twice, e.g. to
// /sclang/ and /scsynth/).
struct PageTarget {
    std::string path;
    double lo, hi;
    std::string curve;
};

struct Page {
    Page(std::string name, std::string path, double lo, double hi, std::string curve, double value,
         double step = PAGE_STEP, std::vector<PageTarget> more = {})
        : name(std::move(name)), path(std::move(path)), lo(lo), hi(hi), curve(std::move(curve)), value(value),
          step(step), more(std::move(more)) {}
    std::string name, path;
    double lo, hi;
    std::string curve;
    double value;  // 0..1
    double step;
    std::vector<PageTarget> more;
};

class EncoderPages {
public:
    EncoderPages(std::string encoder, std::vector<Page *> pages, std::optional<std::string> cv_target,
                 std::optional<Colour> hold = std::nullopt);
    std::vector<std::string> names() const;
    Page &page();
    void step(double steps);
    void move(double amount);
    void nextPage();
    void startChoosing() { candidate = cv_target; }
    void setCandidate(bool on);  // on: the CV goes to the page shown; off: to none, if it went here
    bool candidateShown();
    bool commitCandidate();
    double withCV(const Page &page, double cv) const;
    std::vector<std::pair<std::string, double>> outputs(double cv) const;
    Colour colour(long long index) const;
    bool marked(long long index) const { return index > 0 || hold; }

    std::string encoder;
    std::vector<Page *> pages;
    size_t current = 0;
    std::optional<std::string> cv_target, candidate;
    std::optional<Colour> hold;  // a hold: layer (its colour): no CV
};

using EncoderMap = std::vector<std::pair<std::string, EncoderPages *>>;  // in insertion order

// Lines "value,<encoder>,<page>,<0..1>" and "cv,<encoder>,<page|none>".
class PageState {
public:
    explicit PageState(std::string path) : path(std::move(path)) {}
    void load(const EncoderMap &encoders);
    void changed(double now) { dirty_time = now; }
    void saveIfDue(double now, const EncoderMap &encoders);
    void save(const EncoderMap &encoders);

    std::string path;
    std::optional<double> dirty_time;  // none: nothing to save

private:
    Logger log_{"PageState"};
};

}  // namespace neb

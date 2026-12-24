#include "encoderpages.h"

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

const Colour PAGE_COLOURS[5] = {
    {4095, 4095, 4095},
    {4095, 0, 0},     // red
    {0, 600, 4095},   // blue
    {0, 4095, 300},   // green
    {4095, 0, 2600},  // pink
};
const Colour HOLD_COLOUR = {0, 4095, 4095};
const Colour HOLD2_COLOUR = {4095, 2000, 0};

namespace {
// Python's max(0.0, v) and min(1.0, v): the first argument unless the other is bigger/smaller.
double clamp01(double v) {
    double m = v > 0.0 ? v : 0.0;
    return m < 1.0 ? m : 1.0;
}

double pyMod(double a, double b) {
    if (b == 0.0) throw PyError("ZeroDivisionError", "float modulo");
    double m = std::fmod(a, b);
    if (m != 0.0 && ((b < 0) != (m < 0))) m += b;
    else if (m == 0.0) m = std::copysign(0.0, b);
    return m;
}

// Length of a str.splitlines() separator at text[i] (UTF-8), 0 if none.
size_t lineBreak(const std::string &text, size_t i) {
    static const char *const multi[] = {"\r\n", "\xc2\x85", "\xe2\x80\xa8", "\xe2\x80\xa9"};
    for (const char *m : multi)
        if (text.compare(i, std::strlen(m), m) == 0) return std::strlen(m);
    return std::strchr("\r\n\v\f\x1c\x1d\x1e", text[i]) && text[i] ? 1 : 0;
}

// str.splitlines() of UTF-8 text.
std::vector<std::string> splitlines(const std::string &text) {
    std::vector<std::string> out;
    size_t start = 0, i = 0;
    while (i < text.size()) {
        size_t n = lineBreak(text, i);
        if (n == 0) {
            ++i;
            continue;
        }
        out.push_back(text.substr(start, i - start));
        i += n;
        start = i;
    }
    if (start < text.size()) out.push_back(text.substr(start));
    return out;
}

std::vector<std::string> split(const std::string &s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t p = s.find(sep, start);
        out.push_back(s.substr(start, p == std::string::npos ? std::string::npos : p - start));
        if (p == std::string::npos) return out;
        start = p + 1;
    }
}

const EncoderPages *find(const EncoderMap &m, const std::string &name) {
    for (auto &kv : m)
        if (kv.first == name) return kv.second;
    return nullptr;
}
}  // namespace

double scale(double value, double lo, double hi, const std::string &curve) {
    if (curve == "raw") return value;
    double v = value > 0.0 ? value : 0.0;
    v = v < 1.0 ? v : 1.0;
    if (curve == "exp") {
        if (lo == 0.0) throw PyError("ZeroDivisionError", "division by zero");
        double base = hi / lo;
        if (base < 0 && std::floor(v) != v) throw PyError("ValueError", "math domain error");
        double p = std::pow(base, v);
        if (std::isinf(p) && std::isfinite(base)) throw PyError("OverflowError", "math range error");
        return lo * p;
    }
    double out = lo + (hi - lo) * v;
    if (curve == "int") {
        if (std::isnan(out)) throw PyError("ValueError", "cannot convert float NaN to integer");
        if (std::isinf(out)) throw PyError("OverflowError", "cannot convert float infinity to integer");
        return pyRound0(out);
    }
    return out;
}

double pulse(double now_ms) {
    double phase = pyMod(now_ms, PAGE_PULSE_MS) / static_cast<double>(PAGE_PULSE_MS);
    return PAGE_DIM_LOW + (PAGE_DIM_HIGH - PAGE_DIM_LOW) * 0.5 * (1.0 - std::cos(2.0 * M_PI * phase));
}

EncoderPages::EncoderPages(std::string encoder_, std::vector<Page *> pages_, std::optional<std::string> target,
                           std::optional<Colour> hold_)
    : encoder(std::move(encoder_)), pages(std::move(pages_)), hold(hold_) {
    if (target) {
        for (auto &n : names())
            if (n == *target) cv_target = target;
    }
}

std::vector<std::string> EncoderPages::names() const {
    std::vector<std::string> out;
    for (auto *p : pages) out.push_back(p->name);
    return out;
}

Page &EncoderPages::page() {
    if (current >= pages.size()) throw PyError("IndexError", "list index out of range");
    return *pages[current];
}

void EncoderPages::step(double steps) { move(steps * page().step); }

void EncoderPages::move(double amount) {
    Page &p = page();
    p.value = clamp01(pyRound(p.value + amount, 6));
}

void EncoderPages::nextPage() {
    if (pages.empty()) throw PyError("ZeroDivisionError", "integer modulo by zero");
    current = (current + 1) % pages.size();
}

void EncoderPages::setCandidate(bool on) {
    if (on) {
        candidate = page().name;
    } else {
        const std::string &shown = page().name;
        if (candidate && *candidate == shown) candidate.reset();
    }
}

bool EncoderPages::candidateShown() {
    const std::string &shown = page().name;
    return candidate && *candidate == shown;
}

bool EncoderPages::commitCandidate() {
    bool changed = candidate != cv_target;
    cv_target = candidate;
    return changed;
}

double EncoderPages::withCV(const Page &p, double cv) const {
    return clamp01((cv_target && p.name == *cv_target) ? p.value + cv : p.value);
}

std::vector<std::pair<std::string, double>> EncoderPages::outputs(double cv) const {
    std::vector<std::pair<std::string, double>> out;
    for (auto *p : pages) {
        double v = withCV(*p, cv);
        out.emplace_back(p->path, scale(v, p->lo, p->hi, p->curve));
        for (auto &t : p->more) out.emplace_back(t.path, scale(v, t.lo, t.hi, t.curve));
    }
    return out;
}

Colour EncoderPages::colour(long long index) const {
    if (hold && index == 0) return *hold;
    long long k = index % 5;
    if (k < 0) k += 5;
    return PAGE_COLOURS[k];
}

void PageState::load(const EncoderMap &encoders) {
    std::string text;
    try {
        text = textfile::read(path);
    } catch (const PyError &e) {
        if (!textfile::isOSError(e.type)) throw;
        return;
    }
    for (const std::string &line : splitlines(text)) {
        std::vector<std::string> parts = split(strip(line), ',');
        if (parts.size() < 3) continue;
        auto *pages = const_cast<EncoderPages *>(find(encoders, parts[1]));
        if (!pages) continue;
        std::vector<std::string> names = pages->names();
        auto at = std::find(names.begin(), names.end(), parts[2]);
        if (parts[0] == "value" && parts.size() == 4 && at != names.end()) {
            auto v = pyFloat(parts[3]);
            if (v) pages->pages[at - names.begin()]->value = clamp01(*v);
        } else if (parts[0] == "cv") {
            if (parts[2] == "none")
                pages->cv_target.reset();
            else if (at != names.end())
                pages->cv_target = parts[2];
        }
    }
}

void PageState::saveIfDue(double now, const EncoderMap &encoders) {
    if (!dirty_time || now - *dirty_time < SAVE_DELAY_MS) return;
    dirty_time.reset();
    save(encoders);
}

static bool fsyncWrite(const std::string &file, const std::string &text, std::string &err) {
    int fd = ::open(file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        err = std::strerror(errno);
        return false;
    }
    bool ok = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size()) && ::fsync(fd) == 0;
    if (!ok) err = std::strerror(errno);
    ::close(fd);
    return ok;
}

static bool makedirs(const std::string &dir) {
    if (dir.empty()) return false;  // os.makedirs("") raises
    std::string partial;
    for (size_t i = 0; i <= dir.size(); ++i) {
        if (i == dir.size() || dir[i] == '/') {
            if (!partial.empty() && ::mkdir(partial.c_str(), 0777) != 0 && errno != EEXIST) return false;
        }
        if (i < dir.size()) partial += dir[i];
    }
    return true;
}

void PageState::save(const EncoderMap &encoders) {
    std::string text;
    for (auto &kv : encoders) {
        for (auto *p : kv.second->pages) {
            text += "value," + kv.first + "," + p->name + "," + numText(pyRound(p->value, 4)) + "\n";
        }
        const auto &t = kv.second->cv_target;
        text += "cv," + kv.first + "," + (t && !t->empty() ? *t : std::string("none")) + "\n";
    }
    if (text.empty()) text = "\n";  // "\n".join([]) + "\n"
    size_t slash = path.find_last_of('/');
    std::string dir = slash == std::string::npos ? "" : path.substr(0, slash);
    std::string err;
    if (!makedirs(dir)) {
        NLOG(log_, ERROR, "Could not save %s: %s", path.c_str(), "makedirs");
        return;
    }
    std::string tmp = path + ".tmp";
    if (!fsyncWrite(tmp, text, err) || std::rename(tmp.c_str(), path.c_str()) != 0) {
        NLOG(log_, ERROR, "Could not save %s: %s", path.c_str(), err.c_str());
    }
}

}  // namespace neb

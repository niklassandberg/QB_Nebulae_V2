#include "util/textnum.h"

#include <charconv>
#include <climits>
#include <cmath>
#include <cstring>

namespace neb {

std::string NumText(double aX) {
    if (std::isfinite(aX) && aX == std::trunc(aX) && std::fabs(aX) < 1e15)
        return std::to_string(static_cast<long long>(aX));
    char buf[32];
    auto res = std::to_chars(buf, buf + sizeof buf, aX);
    return std::string(buf, res.ptr);
}

namespace {
// Text pasted from web pages and word processors brings Unicode spaces (no-break,
// em, ideographic ...): they count as spaces, so a pasted line still reads.
const char *const kSpaces[] = {
    " ", "\t", "\n", "\v", "\f", "\r",
    "\xc2\x85", "\xc2\xa0", "\xe1\x9a\x80", "\xe2\x80\x80", "\xe2\x80\x81", "\xe2\x80\x82", "\xe2\x80\x83",
    "\xe2\x80\x84", "\xe2\x80\x85", "\xe2\x80\x86", "\xe2\x80\x87", "\xe2\x80\x88", "\xe2\x80\x89",
    "\xe2\x80\x8a", "\xe2\x80\xa8", "\xe2\x80\xa9", "\xe2\x80\xaf", "\xe2\x81\x9f", "\xe3\x80\x80",
};

size_t SpaceAt(const std::string &aS, size_t aI) {
    for (const char *sp : kSpaces) {
        size_t n = std::strlen(sp);
        if (aS.compare(aI, n, sp) == 0) return n;
    }
    return 0;
}

size_t SpaceBefore(const std::string &aS, size_t aEnd) {
    for (const char *sp : kSpaces) {
        size_t n = std::strlen(sp);
        if (aEnd >= n && aS.compare(aEnd - n, n, sp) == 0) return n;
    }
    return 0;
}

// from_chars takes no '+': skipped here, but not before a second sign.
const char *AfterPlus(const std::string &aT) {
    const char *p = aT.data();
    if (aT.size() > 1 && p[0] == '+' && p[1] != '-' && p[1] != '+') ++p;
    return p;
}
}  // namespace

std::string Strip(const std::string &aText) {
    size_t a = 0, b = aText.size(), n;
    while (a < b && (n = SpaceAt(aText, a))) a += n;
    while (b > a && (n = SpaceBefore(aText, b))) b -= n;
    return aText.substr(a, b - a);
}

std::string Rstrip(const std::string &aText) {
    size_t b = aText.size(), n;
    while (b > 0 && (n = SpaceBefore(aText, b))) b -= n;
    return aText.substr(0, b);
}

size_t IndentOf(const std::string &aText) {
    size_t a = 0, count = 0, n;
    while (a < aText.size() && (n = SpaceAt(aText, a))) {
        a += n;
        ++count;
    }
    return count;
}

std::optional<double> ParseDouble(const std::string &aText) {
    std::string t = Strip(aText);
    const char *end = t.data() + t.size();
    double v;
    auto res = std::from_chars(AfterPlus(t), end, v);
    if (res.ptr != end || t.empty() || res.ec != std::errc()) return std::nullopt;
    return v;
}

std::optional<long long> ParseInt(const std::string &aText) {
    std::string t = Strip(aText);
    const char *end = t.data() + t.size();
    long long v;
    auto res = std::from_chars(AfterPlus(t), end, v);
    if (res.ptr != end || t.empty()) return std::nullopt;
    if (res.ec == std::errc::result_out_of_range) return t[0] == '-' ? LLONG_MIN : LLONG_MAX;
    if (res.ec != std::errc()) return std::nullopt;
    return v;
}

}  // namespace neb

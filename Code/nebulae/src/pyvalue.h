// Python's text and number rules that Nebulae keeps, as its files and the
// instruments rely on them: round() (half to even), the shortest repr() of a
// float, float()/int() of a text, str.strip() with Unicode spaces.
#pragma once

#include <optional>
#include <stdexcept>
#include <string>

namespace neb {

// Exceptions with the Python type name, so a trace shows the same error.
struct PyError : std::runtime_error {
    std::string type;
    PyError(const std::string &t, const std::string &msg) : std::runtime_error(msg), type(t) {}
};

double pyRound(double x, int ndigits);  // round(x, ndigits)
double pyRound0(double x);              // float(round(x)): half to even
std::string pyRepr(double x);           // repr(float)
std::string numText(double x);          // a number in one form: 0, 23, 0.625

// float(text) / int(text): nullopt where Python raises ValueError.
std::optional<double> pyFloat(const std::string &text);
std::optional<long long> pyInt(const std::string &text);  // saturates on overflow

std::string strip(const std::string &text);   // str.strip()
std::string pyRstrip(const std::string &text);  // str.rstrip()
size_t pyIndent(const std::string &text);  // leading str.isspace() characters

}  // namespace neb

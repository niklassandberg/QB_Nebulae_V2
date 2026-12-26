// Numbers in text (the settings and instrument files, OSC, the web page) and
// the space rules for reading those files.
#pragma once

#include <optional>
#include <stdexcept>
#include <string>

namespace neb {

// Errors with a type name, so a trace shows which error it was.
struct PyError : std::runtime_error {
    std::string type;
    PyError(const std::string &aT, const std::string &aMsg) : std::runtime_error(aMsg), type(aT) {}
};

// A number in one form: whole numbers without a point (0, 23), others in the
// shortest form that reads back to the same double (0.625).
std::string NumText(double aX);

// The whole text (spaces around allowed) as a number; nullopt if it is none.
// ParseInt saturates on overflow.
std::optional<double> ParseDouble(const std::string &aText);
std::optional<long long> ParseInt(const std::string &aText);

std::string Strip(const std::string &aText);
std::string Rstrip(const std::string &aText);
size_t IndentOf(const std::string &aText);  // leading spaces, counted in characters

}  // namespace neb

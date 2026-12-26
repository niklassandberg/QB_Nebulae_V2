// nconfig.py: ./nebulae.opt read with Python's configparser rules (sections,
// "key = value" or "key: value", keys lowercased, # and ; comment lines,
// indented continuation lines, %(name)s interpolation).
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "textnum.h"

namespace neb {

class NConfig {
public:
    // A malformed file: no values, and error() says why (configparser's names).
    explicit NConfig(const std::string &aPath = "./nebulae.opt");
    const std::string &Error() const { return mError; }
    // The text value; none when missing or not interpolatable.
    std::optional<std::string> GetValue(const std::string &aSection, const std::string &aVar) const;

private:
    bool Lookup(const std::string &aSection, const std::string &aKey, std::string &aOut) const;
    bool Interpolate(const std::string &aSection, const std::string &aRaw, std::string &aOut, int aDepth) const;

    std::map<std::string, std::string> mDefaults;
    std::map<std::string, std::map<std::string, std::string>> mSections;
    std::string mError;
};

}  // namespace neb

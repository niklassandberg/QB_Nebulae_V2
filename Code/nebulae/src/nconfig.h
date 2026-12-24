// nconfig.py: ./nebulae.opt read with Python's configparser rules (sections,
// "key = value" or "key: value", keys lowercased, # and ; comment lines,
// indented continuation lines, %(name)s interpolation).
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "pyvalue.h"

namespace neb {

class NConfig {
public:
    // PyError with configparser's exception names for a malformed file.
    explicit NConfig(const std::string &path = "./nebulae.opt");
    // The text value; none when missing or not interpolatable.
    std::optional<std::string> getValue(const std::string &section, const std::string &var) const;

private:
    bool lookup(const std::string &section, const std::string &key, std::string &out) const;
    bool interpolate(const std::string &section, const std::string &raw, std::string &out, int depth) const;

    std::map<std::string, std::string> defaults_;
    std::map<std::string, std::map<std::string, std::string>> sections_;
};

}  // namespace neb

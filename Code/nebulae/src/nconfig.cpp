#include "nconfig.h"

#include <cctype>
#include <sstream>

#include "textfile.h"

namespace neb {

namespace {
std::string Lower(std::string aS) {
    for (auto &c : aS) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return aS;
}

}  // namespace

NConfig::NConfig(const std::string &aPath) {
    std::string text;
    try {
        text = textfile::Read(aPath);
    } catch (const PyError &e) {
        if (!textfile::IsOsError(e.type)) throw;
        return;  // configparser.read() skips a file it cannot open
    }
    // As configparser: a malformed file gives no values at all.
    auto fail = [&](const char *aType, const std::string &aWhat) {
        mError = std::string(aType) + ": " + aWhat;
        mDefaults.clear();
        mSections.clear();
    };
    std::istringstream f(text);
    std::string line;
    std::map<std::string, std::string> *cur = nullptr;
    std::string curKey;
    size_t curIndent = 0;
    bool inValue = false;
    std::vector<std::string> pendingEmpty;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string stripped = Strip(line);
        bool comment = !stripped.empty() && (stripped[0] == '#' || stripped[0] == ';');
        if (stripped.empty() || comment) {
            if (stripped.empty() && inValue) pendingEmpty.push_back("");
            if (comment) continue;
            continue;
        }
        size_t indent = IndentOf(line);
        if (inValue && cur && indent > curIndent) {
            std::string &v = (*cur)[curKey];
            for (auto &e : pendingEmpty) v += "\n" + e;
            pendingEmpty.clear();
            v += "\n" + stripped;
            continue;
        }
        pendingEmpty.clear();
        inValue = false;
        if (stripped.front() == '[' && Rstrip(line).back() == ']' && indent == 0) {
            std::string name = stripped.substr(1, stripped.size() - 2);
            if (name == "DEFAULT") {
                cur = &mDefaults;
            } else {
                if (mSections.count(name)) {
                    fail("DuplicateSectionError", name);
                    return;
                }
                cur = &mSections[name];
            }
            continue;
        }
        if (!cur) {
            fail("MissingSectionHeaderError", line);
            return;
        }
        size_t sep = stripped.find_first_of("=:");
        if (sep == std::string::npos || sep == 0) {
            fail("ParsingError", line);
            return;
        }
        std::string key = Lower(Rstrip(stripped.substr(0, sep)));
        std::string value = Strip(stripped.substr(sep + 1));
        if (cur->count(key)) {
            fail("DuplicateOptionError", key);
            return;
        }
        (*cur)[key] = value;
        curKey = key;
        curIndent = indent;
        inValue = true;
    }
}

bool NConfig::Lookup(const std::string &aSection, const std::string &aKey, std::string &aOut) const {
    auto s = mSections.find(aSection);
    if (s != mSections.end()) {
        auto k = s->second.find(aKey);
        if (k != s->second.end()) {
            aOut = k->second;
            return true;
        }
    }
    auto d = mDefaults.find(aKey);
    if (d == mDefaults.end()) return false;
    aOut = d->second;
    return true;
}

bool NConfig::Interpolate(const std::string &aSection, const std::string &aRaw, std::string &aOut, int aDepth) const {
    if (aDepth > 10) return false;  // InterpolationDepthError
    aOut.clear();
    for (size_t i = 0; i < aRaw.size(); ++i) {
        if (aRaw[i] != '%') {
            aOut += aRaw[i];
            continue;
        }
        if (i + 1 < aRaw.size() && aRaw[i + 1] == '%') {
            aOut += '%';
            ++i;
            continue;
        }
        if (i + 1 < aRaw.size() && aRaw[i + 1] == '(') {
            size_t close = aRaw.find(")s", i + 2);
            if (close == std::string::npos) return false;
            std::string name = Lower(aRaw.substr(i + 2, close - i - 2));
            std::string ref, expanded;
            if (!Lookup(aSection, name, ref)) return false;
            if (!Interpolate(aSection, ref, expanded, aDepth + 1)) return false;
            aOut += expanded;
            i = close + 1;
            continue;
        }
        return false;  // InterpolationSyntaxError
    }
    return true;
}

std::optional<std::string> NConfig::GetValue(const std::string &aSection, const std::string &aVar) const {
    if (aSection != "DEFAULT" && !mSections.count(aSection)) return std::nullopt;  // NoSectionError
    std::string raw, value;
    if (!Lookup(aSection, Lower(aVar), raw)) return std::nullopt;
    if (!Interpolate(aSection, raw, value, 1)) return std::nullopt;
    return value;
}

}  // namespace neb

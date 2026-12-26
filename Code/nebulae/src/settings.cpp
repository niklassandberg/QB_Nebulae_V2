#include "settings.h"

#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "fatal.h"
#include "textfile.h"

namespace neb {

bool gRemountFs = false;

void MountFs(const char *aMode) {
    if (gRemountFs)
        std::system((std::string("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh ") + aMode).c_str());
}

// Every pass saves the controls in the file's order: the one after the last
// found is nearly always the next.
size_t OrderedMap::IndexOf(const std::string &aK) const {
    if (mNext < mItems.size() && mItems[mNext].first == aK) return mNext++;
    for (size_t i = 0; i < mItems.size(); ++i)
        if (mItems[i].first == aK) {
            mNext = i + 1;
            return i;
        }
    return mItems.size();
}

bool OrderedMap::Has(const std::string &aK) const { return IndexOf(aK) < mItems.size(); }

const Setting &OrderedMap::At(const std::string &aK) const {
    size_t i = IndexOf(aK);
    NEB_ASSERT(i < mItems.size(), "no setting %s", aK.c_str());
    return mItems[i].second;
}

void OrderedMap::Set(const std::string &aK, const Setting &aV) {
    size_t i = IndexOf(aK);
    if (i < mItems.size())
        mItems[i].second = aV;
    else
        mItems.emplace_back(aK, aV);
}

void OrderedMap::SetNumber(const std::string &aK, double aNumber) {
    size_t i = IndexOf(aK);
    if (i == mItems.size()) {
        mItems.emplace_back(aK, Setting(aNumber));
        return;
    }
    Setting &s = mItems[i].second;
    s.number = aNumber;
    s.text.clear();
}

namespace {
// "key,value[,...]": key and the first value; false for a line without a comma.
bool KeyValue(const std::string &aLine, std::pair<std::string, std::string> &aOut) {
    std::string s = Rstrip(aLine);
    size_t comma = s.find(',');
    if (comma == std::string::npos) return false;
    size_t next = s.find(',', comma + 1);
    aOut = {s.substr(0, comma), s.substr(comma + 1, next == std::string::npos ? std::string::npos : next - comma - 1)};
    return true;
}

bool IsFileWithData(const std::string &aPath) {
    struct stat st;
    return ::stat(aPath.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

std::optional<double> Number(const Setting &aS) { return aS.number ? aS.number : ParseDouble(aS.text); }

// The first line that is no "key,number": a setting is always a number.
std::optional<std::string> BrokenLine(const std::vector<std::string> &aLines) {
    std::pair<std::string, std::string> kv;
    for (auto &line : aLines) {
        if (Strip(line).empty()) continue;
        if (!KeyValue(line, kv) || !ParseDouble(kv.second)) return Rstrip(line);
    }
    return std::nullopt;
}
}  // namespace

SettingManager::SettingManager(const ConfigBlock *aConfig) : configData(aConfig) {}

void SettingManager::Read() {
    std::vector<std::string> defaultList = textfile::Lines(filepath + defaultsfilename);
    if (auto broken = BrokenLine(defaultList))
        fatal::ReportOnStick({filepath + defaultsfilename + " is broken, at: " + *broken,
                              "Nebulae's own file: install the firmware again."});
    ParseDefaultsInto(defaultList, defaultSettings);
    std::string fpath = filepath + filename;
    std::vector<std::string> settingList;
    if (IsFileWithData(fpath)) {
        for (auto &line : textfile::Lines(fpath))
            if (!Strip(line).empty()) settingList.push_back(line);
        // A saved setting is never used alone: the instrument's values may
        // belong together, so a broken file is set aside as a whole.
        if (auto broken = BrokenLine(settingList)) {
            std::rename(fpath.c_str(), (fpath + ".bad").c_str());
            fatal::ReportOnStick({fpath + " is broken, at: " + *broken,
                                  "The instrument started from its defaults; the file is kept as " + filename +
                                      ".bad."});
            settingList.clear();
        }
    }
    if (!settingList.empty()) {
        NLOG(mLog, INFO, "Found Previously saved settings");
        ParseInto(settingList, savedSettings);
        // Settings added later are missing from an older file; without them
        // they would never be saved.
        for (auto &kv : defaultSettings.Items())
            if (!savedSettings.Has(kv.first)) savedSettings.Set(kv.first, kv.second);
    } else {
        NLOG(mLog, INFO, "Could not locate previous settings.");
        ParseInto(defaultList, savedSettings);
    }
    mutableSettings = savedSettings;
    haveMutable = true;
}

void SettingManager::Write() {
    MountFs("rw");
    std::string text, err;
    for (auto &line : lines) text += line;
    if (!textfile::WriteAtomic(filepath + filename, text, err))
        NLOG(mLog, ERROR, "Could not write .nebsettings file: %s", err.c_str());
    MountFs("ro");
}

void SettingManager::Update(double aNow) {
    lastUpdate = aNow;
    lines.clear();
    for (auto &kv : savedSettings.Items()) {
        const Setting &v = Mutable().At(kv.first);
        savedSettings.Set(kv.first, v);
        lines.push_back(kv.first + "," + v.Str() + "\n");
    }
}

std::optional<double> SettingManager::GetDefault(const std::string &aKey) const {
    if (!defaultSettings.Has(aKey)) return std::nullopt;
    return Number(defaultSettings.At(aKey));
}

std::optional<double> SettingManager::Load(const std::string &aKey) const {
    if (!savedSettings.Has(aKey)) return std::nullopt;
    NLOG(mLog, DEBUG, "Loading %s value: %s", aKey.c_str(), savedSettings.At(aKey).Str().c_str());
    return Number(savedSettings.At(aKey));
}

void SettingManager::ParseInto(const std::vector<std::string> &aList, OrderedMap &aSettings) {
    std::pair<std::string, std::string> kv;
    for (auto &line : aList)
        if (KeyValue(line, kv)) aSettings.Set(kv.first, kv.second);
}

// The defaults; an instrument's nebconfig block can set the _alt ones.
void SettingManager::ParseDefaultsInto(const std::vector<std::string> &aList, OrderedMap &aSettings) {
    std::pair<std::string, std::string> kv;
    for (auto &line : aList) {
        if (!KeyValue(line, kv)) continue;
        auto c = configData ? configData->find(kv.first) : ConfigBlock::const_iterator();
        if (configData && c != configData->end() && kv.first.find("_alt") != std::string::npos &&
            !c->second.empty()) {
            if (auto f = ParseDouble(c->second[0])) {
                std::string text = NumText(*f);
                NLOG(mLog, DEBUG, "setting %s to: %s", kv.first.c_str(), text.c_str());
                aSettings.Set(kv.first, text);
                continue;
            }
            NLOG(mLog, WARNING, "complex alt settings are not yet supported.");
        }
        aSettings.Set(kv.first, kv.second);
    }
}

}  // namespace neb

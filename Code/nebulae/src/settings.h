// The instrument's saved control values (nebsettings.txt, one
// "key,value" per line) over its defaults (defaultnebsettings.txt).
#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "util/classlogger.h"
#include "util/nebassert.h"
#include "util/textnum.h"

namespace neb {

// A setting: its text from the file, or a number saved since. Every pass
// saves the controls, so the number becomes text only when it is written.
struct Setting {
    Setting(std::string aText = "") : mText(std::move(aText)) {}
    Setting(double aNumber) : mNumber(aNumber) {}
    std::string Str() const { return mNumber ? NumText(*mNumber) : mText; }
    std::string mText;
    std::optional<double> mNumber;
};

// key -> its setting, in the file's order; an update keeps the key's place.
class OrderedMap {
public:
    bool Has(const std::string &aK) const;
    const Setting &At(const std::string &aK) const;  // NEB_ASSERT: unknown key
    void Set(const std::string &aK, const Setting &aV);
    void SetNumber(const std::string &aK, double aNumber);
    const std::vector<std::pair<std::string, Setting>> &Items() const { return mItems; }

private:
    size_t IndexOf(const std::string &aK) const;  // items_.size() when missing
    std::vector<std::pair<std::string, Setting>> mItems;
    mutable size_t mNext = 0;
};

// An instrument's nebconfig block: key -> the texts after it.
using ConfigBlock = std::map<std::string, std::vector<std::string>>;

extern bool gRemountFs;  // neb_globals.remount_fs
// mountfs.sh rw or ro: the Pi's root file system, when remountFs.
void MountFs(const char *aMode);

class SettingManager {
public:
    explicit SettingManager(const ConfigBlock *aConfig);  // nullptr: no nebconfig
    void Read();
    void Write();
    void Update(double aNow);
    // nullopt when there is none, or when it is no number.
    std::optional<double> GetDefault(const std::string &aKey) const;
    std::optional<double> Load(const std::string &aKey) const;
    double GetLastUpdate() const { return mLastUpdate; }
    bool HasSetting(const std::string &aKey) const { return mSavedSettings.Has(aKey); }
    void Save(const std::string &aKey, double aValue) { Mutable().SetNumber(aKey, aValue); }
    void ParseInto(const std::vector<std::string> &aLines, OrderedMap &aSettings);
    void ParseDefaultsInto(const std::vector<std::string> &aLines, OrderedMap &aSettings);

    OrderedMap mSavedSettings, mDefaultSettings, mMutableSettings;
    bool mHaveMutable = false;  // mutableSettings exists once read() got that far
    OrderedMap &Mutable() {
        NEB_ASSERT(mHaveMutable, "settings used before Read()");
        return mMutableSettings;
    }
    const ConfigBlock *mConfigData;
    std::string mFilename = "nebsettings.txt";
    std::string mDefaultsfilename = "defaultnebsettings.txt";
    std::string mFilepath = "/home/alarm/QB_Nebulae_V2/Code/config/";
    double mLastUpdate = 0;
    std::vector<std::string> mLines;

private:
    Logger mLog{"SettingManager"};
};

}  // namespace neb

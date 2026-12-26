// settings.py: the instrument's saved control values (nebsettings.txt, one
// "key,value" per line) over its defaults (defaultnebsettings.txt).
#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "classlogger.h"
#include "textnum.h"

namespace neb {

// A setting: its text from the file, or a number saved since. Every pass
// saves the controls, so the number becomes text only when it is written.
struct Setting {
    Setting(std::string aText = "") : text(std::move(aText)) {}
    Setting(double aNumber) : number(aNumber) {}
    std::string Str() const { return number ? NumText(*number) : text; }
    std::string text;
    std::optional<double> number;
};

// key -> its setting, in the file's order; an update keeps the key's place.
class OrderedDict {
public:
    bool Has(const std::string &aK) const;
    const Setting &At(const std::string &aK) const;  // PyError KeyError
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
    explicit SettingManager(const ConfigBlock *aConfig);  // nullptr: None
    void Read();
    void Write();
    void Update(double aNow);
    // None when there is none, or when it is no number.
    std::optional<double> GetDefault(const std::string &aKey) const;
    std::optional<double> Load(const std::string &aKey) const;
    double GetLastUpdate() const { return lastUpdate; }
    bool HasSetting(const std::string &aKey) const { return settingDict.Has(aKey); }
    void Save(const std::string &aKey, double aValue) { Mutable().SetNumber(aKey, aValue); }
    void PopulateDict(const std::vector<std::string> &aLines, OrderedDict &aDict);
    void PopulateDefaultDict(const std::vector<std::string> &aLines, OrderedDict &aDict);

    OrderedDict settingDict, defaultDict, mutableSettings;
    bool haveMutable = false;  // mutableSettings exists once read() got that far
    OrderedDict &Mutable() {
        if (!haveMutable) throw PyError("AttributeError", "'SettingManager' object has no attribute 'mutableSettings'");
        return mutableSettings;
    }
    const ConfigBlock *configData;
    std::string filename = "nebsettings.txt";
    std::string defaultsfilename = "defaultnebsettings.txt";
    std::string filepath = "/home/alarm/QB_Nebulae_V2/Code/config/";
    double lastUpdate = 0;
    std::vector<std::string> lines;

private:
    Logger mLog{"SettingManager"};
};

}  // namespace neb

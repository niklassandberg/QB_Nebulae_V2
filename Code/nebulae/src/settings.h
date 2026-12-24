// settings.py: the instrument's saved control values (nebsettings.txt, one
// "key,value" per line) over its defaults (defaultnebsettings.txt).
#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "classlogger.h"
#include "pyvalue.h"

namespace neb {

// key -> its text, in the file's order; an update keeps the key's place.
class OrderedDict {
public:
    bool has(const std::string &k) const;
    const std::string &at(const std::string &k) const;  // PyError KeyError
    void set(const std::string &k, const std::string &v);
    const std::vector<std::pair<std::string, std::string>> &items() const { return items_; }

private:
    std::vector<std::pair<std::string, std::string>> items_;
};

// An instrument's nebconfig block: key -> the texts after it.
using ConfigBlock = std::map<std::string, std::vector<std::string>>;

extern bool remountFs;  // neb_globals.remount_fs
// mountfs.sh rw or ro: the Pi's root file system, when remountFs.
void mountFs(const char *mode);

class SettingManager {
public:
    explicit SettingManager(const ConfigBlock *config);  // nullptr: None
    void read();
    void write();
    void update(double now);
    // None when there is none; PyError ValueError when it is not a number.
    std::optional<double> getDefault(const std::string &key) const;
    std::optional<double> load(const std::string &key) const;
    double getLastUpdate() const { return lastUpdate; }
    bool hasSetting(const std::string &key) const { return settingDict.has(key); }
    void save(const std::string &key, double value) { mutable_().set(key, numText(value)); }
    void populateDict(const std::vector<std::string> &lines, OrderedDict &dict);
    void populateDefaultDict(const std::vector<std::string> &lines, OrderedDict &dict);

    OrderedDict settingDict, defaultDict, mutableSettings;
    bool haveMutable = false;  // mutableSettings exists once read() got that far
    OrderedDict &mutable_() {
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
    Logger log_{"SettingManager"};
};

}  // namespace neb

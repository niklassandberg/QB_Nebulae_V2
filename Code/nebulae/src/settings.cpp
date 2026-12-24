#include "settings.h"

#include <sys/stat.h>

#include <cstdlib>
#include <fstream>

#include "textfile.h"

namespace neb {

bool remountFs = false;

void mountFs(const char *mode) {
    if (remountFs)
        std::system((std::string("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh ") + mode).c_str());
}

bool OrderedDict::has(const std::string &k) const {
    for (auto &kv : items_)
        if (kv.first == k) return true;
    return false;
}

const Setting &OrderedDict::at(const std::string &k) const {
    for (auto &kv : items_)
        if (kv.first == k) return kv.second;
    throw PyError("KeyError", k);
}

void OrderedDict::set(const std::string &k, const Setting &v) {
    for (auto &kv : items_)
        if (kv.first == k) {
            kv.second = v;
            return;
        }
    items_.emplace_back(k, v);
}

namespace {
std::string rstrip(const std::string &s) { return pyRstrip(s); }

// "key,value[,...]": key and the first value; IndexError without a comma.
std::pair<std::string, std::string> keyValue(const std::string &line) {
    std::string s = rstrip(line);
    size_t comma = s.find(',');
    if (comma == std::string::npos) throw PyError("IndexError", "list index out of range");
    size_t next = s.find(',', comma + 1);
    return {s.substr(0, comma), s.substr(comma + 1, next == std::string::npos ? std::string::npos : next - comma - 1)};
}

bool isFileWithData(const std::string &path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

// A setting's number; its text is not one: ValueError (Python failed on it
// a little later, making the channel).
double number(const std::string &key, const Setting &s) {
    if (s.number) return *s.number;
    auto f = pyFloat(s.text);
    if (!f) throw PyError("ValueError", key + ": not a number: " + s.text);
    return *f;
}
}  // namespace

SettingManager::SettingManager(const ConfigBlock *config) : configData(config) {}

void SettingManager::read() {
    std::vector<std::string> defaultList = textfile::lines(filepath + defaultsfilename);
    populateDefaultDict(defaultList, defaultDict);
    std::string fpath = filepath + filename;
    if (isFileWithData(fpath)) {
        NLOG(log_, INFO, "Found Previously saved settings");
        std::vector<std::string> settingList;
        for (auto &line : textfile::lines(fpath))
            if (!strip(line).empty()) settingList.push_back(line);
        populateDict(settingList, settingDict);
        // Settings added later are missing from an older file; without them
        // they would never be saved.
        for (auto &kv : defaultDict.items())
            if (!settingDict.has(kv.first)) settingDict.set(kv.first, kv.second);
    } else {
        NLOG(log_, INFO, "Could not locate previous settings.");
        populateDict(defaultList, settingDict);
    }
    mutableSettings = settingDict;
    haveMutable = true;
}

void SettingManager::write() {
    mountFs("rw");
    std::ofstream f(filepath + filename, std::ios::binary | std::ios::trunc);
    if (!f) {
        NLOG(log_, ERROR, "Could not write .nebsettings file");
        return;
    }
    for (auto &line : lines) f << line;
    f.close();
    mountFs("ro");
}

void SettingManager::update(double now) {
    lastUpdate = now;
    lines.clear();
    for (auto &kv : settingDict.items()) {
        const Setting &v = mutable_().at(kv.first);
        settingDict.set(kv.first, v);
        lines.push_back(kv.first + "," + v.str() + "\n");
    }
}

std::optional<double> SettingManager::getDefault(const std::string &key) const {
    if (!defaultDict.has(key)) return std::nullopt;
    return number(key, defaultDict.at(key));
}

std::optional<double> SettingManager::load(const std::string &key) const {
    if (!settingDict.has(key)) return std::nullopt;
    NLOG(log_, DEBUG, "Loading %s value: %s", key.c_str(), settingDict.at(key).str().c_str());
    return number(key, settingDict.at(key));
}

void SettingManager::populateDict(const std::vector<std::string> &list, OrderedDict &dict) {
    for (auto &line : list) {
        auto kv = keyValue(line);
        dict.set(kv.first, kv.second);
    }
}

void SettingManager::populateDefaultDict(const std::vector<std::string> &list, OrderedDict &dict) {
    bool haveNewVal = false;  // new_val is one local for the whole loop
    std::optional<double> new_val;
    for (auto &line : list) {
        std::string s = rstrip(line);
        size_t comma = s.find(',');
        std::string newKey = s.substr(0, comma);
        auto field = [&]() { return keyValue(line).second; };
        auto c = configData ? configData->find(newKey) : ConfigBlock::const_iterator();
        if (configData && c != configData->end() && newKey.find("_alt") != std::string::npos) {
            if (c->second.empty()) throw PyError("IndexError", "list index out of range");
            auto f = pyFloat(c->second[0]);
            if (f) {
                new_val = *f;
                haveNewVal = true;
                std::string text = numText(*f);
                NLOG(log_, DEBUG, "setting %s to: %s", newKey.c_str(), text.c_str());
                dict.set(newKey, text);
            } else {
                dict.set(newKey, field());
                NLOG(log_, WARNING, "complex alt settings are not yet supported.");
            }
            if (!haveNewVal) throw PyError("UnboundLocalError", "new_val");
            if (!new_val) dict.set(newKey, field());
        } else {
            dict.set(newKey, field());
        }
    }
}

}  // namespace neb

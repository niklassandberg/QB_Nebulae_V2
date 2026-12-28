// The web page's side of the config request (Code/web/NebFile/configsettings.py
// writeRequest()), for the tests: Nebulae itself only takes requests.
#pragma once

#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <thread>

#include "value.h"
#include <vector>

#include "config/configsettings.h"

namespace neb {

inline config::Request WebWriteRequest(const std::map<std::string, std::string> &aValues) {
    using namespace config;
    Request request = CheckedRequest(aValues);
    // Python writes in insertion order: the order CheckedRequest adds them.
    std::vector<std::string> order = {"power_regulator"};
    order.insert(order.end(), kOnOff.begin(), kOnOff.end());
    order.push_back("led_dim");
    order.insert(order.end(), kNebioRates.begin(), kNebioRates.end());
    order.push_back("gate_holdoff_ms");
    order.push_back("button_combo");
    order.insert(order.end(), live::kKeys.begin(), live::kKeys.end());
    order.push_back("restart");
    std::string text;
    for (auto &key : order) {
        auto it = request.find(key);
        if (it != request.end()) text += key + "=" + it->second + "\n";
    }
    // NebFile serves the page from a thread pool: a temp file of its own each.
    std::string tmp = gRequestFile + "." + std::to_string(::getpid()) + "." +
                      std::to_string(std::hash<std::thread::id>()(std::this_thread::get_id())) + ".new";
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) throw ScenarioError("FileNotFoundError", tmp);
    f << text;
    f.close();
    if (std::rename(tmp.c_str(), gRequestFile.c_str()) != 0) throw ScenarioError("OSError", gRequestFile);
    return request;
}

}  // namespace neb

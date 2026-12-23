#include "loopprofile.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "nebio_api.h"
#include "pyvalue.h"
#include "textfile.h"

namespace neb {

std::string PROFILE_FLAG = "/home/alarm/nebulae_profile";
std::string PROFILE_OUT = "/tmp/nebulae_profile";

LoopProfile::LoopProfile(Logger &log) : log_(log) {
    std::error_code ec;
    if (!std::filesystem::exists(PROFILE_FLAG, ec)) return;
    try {
        std::string text = strip(textfile::read(PROFILE_FLAG));
        duration_ = text.empty() ? 60.0 : std::stod(text);
    } catch (const std::exception &) {
        duration_ = 60.0;
    }
    NLOG(log_, INFO, "main loop profile: %.0f s -> %s.txt", duration_, PROFILE_OUT.c_str());
    active_ = true;
    start_ = last_ = clock().time();
}

void LoopProfile::tick() {
    if (!active_) return;
    double now = clock().time();
    times_.push_back(now - last_);
    last_ = now;
    ++passes_;
    double elapsed = now - start_;
    if (elapsed < duration_) return;
    active_ = false;
    std::sort(times_.begin(), times_.end());
    auto at = [&](double q) { return times_[static_cast<size_t>(q * (times_.size() - 1))] * 1e6; };
    std::ofstream f(PROFILE_OUT + ".txt");
    char line[200];
    std::snprintf(line, sizeof line, "%lld passes in %.1f s = %.1f passes/s\n\n", passes_, elapsed,
                  passes_ / elapsed);
    f << line;
    std::snprintf(line, sizeof line, "pass time us: min %.0f  median %.0f  99%% %.0f  max %.0f\n", at(0.0),
                  at(0.5), at(0.99), at(1.0));
    f << line;
    times_.clear();
    NLOG(log_, INFO, "main loop profile written: %s.txt", PROFILE_OUT.c_str());
}

}  // namespace neb

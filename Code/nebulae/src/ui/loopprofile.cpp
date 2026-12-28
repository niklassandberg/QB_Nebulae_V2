#include "ui/loopprofile.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "host/nebio_api.h"
#include "util/textnum.h"
#include "util/textfile.h"

namespace neb {

std::string gProfileFlag = "/home/alarm/nebulae_profile";
std::string gProfileOut = "/tmp/nebulae_profile";

LoopProfile::LoopProfile(Logger &aLog) : mLog(aLog) {
    std::error_code ec;
    if (!std::filesystem::exists(gProfileFlag, ec)) return;
    std::string text = Strip(textfile::Read(gProfileFlag).value_or(""));
    mDuration = text.empty() ? 60.0 : ParseDouble(text).value_or(60.0);
    NLOG(mLog, INFO, "main loop profile: %.0f s -> %s.txt", mDuration, gProfileOut.c_str());
    mActive = true;
    mStart = mLast = TheClock().Time();
}

void LoopProfile::Tick() {
    if (!mActive) return;
    double now = TheClock().Time();
    mTimes.push_back(now - mLast);
    mLast = now;
    ++mPasses;
    double elapsed = now - mStart;
    if (elapsed < mDuration) return;
    mActive = false;
    std::sort(mTimes.begin(), mTimes.end());
    auto at = [&](double aQ) { return mTimes[static_cast<size_t>(aQ * (mTimes.size() - 1))] * 1e6; };
    std::ofstream f(gProfileOut + ".txt");
    char line[200];
    std::snprintf(line, sizeof line, "%lld passes in %.1f s = %.1f passes/s\n\n", mPasses, elapsed,
                  mPasses / elapsed);
    f << line;
    std::snprintf(line, sizeof line, "pass time us: min %.0f  median %.0f  99%% %.0f  max %.0f\n", at(0.0),
                  at(0.5), at(0.99), at(1.0));
    f << line;
    mTimes.clear();
    NLOG(mLog, INFO, "main loop profile written: %s.txt", gProfileOut.c_str());
}

}  // namespace neb

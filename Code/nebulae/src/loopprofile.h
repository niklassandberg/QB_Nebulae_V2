// loopprofile.py: an opt-in profile of the main loop, only while the flag file
// exists (optional content: seconds, default 60). Python's cProfile has no
// C++ counterpart: this writes the passes per second and the pass times;
// perf record shows where a pass spends them.
#pragma once

#include <string>
#include <vector>

#include "classlogger.h"

namespace neb {

extern std::string gProfileFlag;
extern std::string gProfileOut;

class LoopProfile {
public:
    explicit LoopProfile(Logger &aLog);
    // Once per loop pass.
    void Tick();

private:
    Logger &mLog;
    bool mActive = false;
    double mDuration = 60.0;
    double mStart = 0.0, mLast = 0.0;
    long long mPasses = 0;
    std::vector<double> mTimes;
};

}  // namespace neb

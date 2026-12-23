// loopprofile.py: an opt-in profile of the main loop, only while the flag file
// exists (optional content: seconds, default 60). Python's cProfile has no
// C++ counterpart: this writes the passes per second and the pass times;
// perf record shows where a pass spends them.
#pragma once

#include <string>
#include <vector>

#include "classlogger.h"

namespace neb {

extern std::string PROFILE_FLAG;
extern std::string PROFILE_OUT;

class LoopProfile {
public:
    explicit LoopProfile(Logger &log);
    // Once per loop pass.
    void tick();

private:
    Logger &log_;
    bool active_ = false;
    double duration_ = 60.0;
    double start_ = 0.0, last_ = 0.0;
    long long passes_ = 0;
    std::vector<double> times_;
};

}  // namespace neb

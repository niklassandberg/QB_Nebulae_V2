#include "engines/computepriority.h"

#include <sched.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace neb {

namespace {

constexpr auto kWatchTime = std::chrono::seconds(10);
constexpr auto kPollTime = std::chrono::milliseconds(500);

}  // namespace

void ComputePriority::Watch(pid_t aPid, bool aMainThread, int aJackClients) {
    mPid = aPid;
    mMainThread = aMainThread;
    mJackClients = aJackClients;
    auto now = std::chrono::steady_clock::now();
    mUntil = now + kWatchTime;
    mNext = now;
    Poll();
}

void ComputePriority::Poll() {
    if (mPid <= 0) return;
    auto now = std::chrono::steady_clock::now();
    if (now < mNext) return;
    mNext = now + kPollTime;
    Apply();
    if (now >= mUntil) mPid = -1;
}

void ComputePriority::Apply() {
    std::error_code ec;
    for (auto &task : fs::directory_iterator("/proc/" + std::to_string(mPid) + "/task", ec)) {
        pid_t tid = std::atoi(task.path().filename().c_str());
        sched_param param{};
        int policy = sched_getscheduler(tid);
        if (policy < 0 || sched_getparam(tid, &param) != 0) continue;
        bool fifo = policy == SCHED_FIFO;
        int prio = param.sched_priority;
        bool down = !mMainThread && fifo && prio > kComputePriority && prio < mJackClients;
        bool up = mMainThread && tid == mPid && !(fifo && prio == kComputePriority);
        if (!down && !up) continue;
        param.sched_priority = kComputePriority;
        if (sched_setscheduler(tid, SCHED_FIFO, &param) == 0)
            NLOG(mLog, INFO, "Engine thread %d: real-time priority %d -> %d", tid,
                 fifo ? prio : 0, kComputePriority);
        else
            NLOG(mLog, ERROR, "Engine thread %d: no priority %d: %s", tid, kComputePriority,
                 std::strerror(errno));
    }
}

}  // namespace neb

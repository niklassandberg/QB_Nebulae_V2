#include "engines/computepriority.h"

#include <sched.h>

#include <cerrno>
#include <cstring>

namespace neb {

bool SetComputePriority(pid_t aTid, Logger &aLog) {
    sched_param param{};
    int policy = sched_getscheduler(aTid);
    int before = policy == SCHED_FIFO && sched_getparam(aTid, &param) == 0 ? param.sched_priority : 0;
    param.sched_priority = kComputePriority;
    if (sched_setscheduler(aTid, SCHED_FIFO, &param) != 0) {
        NLOG(aLog, ERROR, "Engine thread %d: no priority %d: %s", aTid, kComputePriority,
             std::strerror(errno));
        return false;
    }
    NLOG(aLog, INFO, "Engine thread %d: real-time priority %d -> %d", aTid, before, kComputePriority);
    return true;
}

}  // namespace neb

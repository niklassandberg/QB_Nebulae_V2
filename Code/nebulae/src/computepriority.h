// The engines' compute threads at kComputePriority: below the RT kernel's
// interrupt threads (50: the card's DMA, SPI, I2C) and JACK's clients, above
// everything else. An own buffer's thread (scsynth -Z, a program's -Z: JACK's
// client priority minus 1) comes down; Pd's audio thread (-rt: 6) goes up.
// Above the interrupts a heavy engine holds the card up: every JACK client
// is late (Pi-tested, live mode, JACK 32, a 512 frame buffer near its limit).
// The Pi only.
#pragma once

#include <sys/types.h>

#include <chrono>

#include "util/classlogger.h"

namespace neb {

// PREEMPT_RT's threaded interrupts.
constexpr int kIrqThreadPriority = 50;
constexpr int kComputePriority = kIrqThreadPriority - 1;

class ComputePriority {
public:
    // aPid's threads, for some seconds (an engine starts its threads late).
    // aMainThread: its main thread computes (Pd), else threads above
    // kComputePriority and below aJackClients come down.
    void Watch(pid_t aPid, bool aMainThread, int aJackClients);
    // From the main loop: at most every half second while watching.
    void Poll();

private:
    void Apply();

    pid_t mPid = -1;
    bool mMainThread = false;
    int mJackClients = 0;
    std::chrono::steady_clock::time_point mUntil, mNext;
    Logger mLog{"Nebulae"};
};

}  // namespace neb

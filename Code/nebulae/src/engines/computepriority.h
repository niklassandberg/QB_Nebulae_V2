// The engines' compute threads at kComputePriority: below the RT kernel's
// interrupt threads (50: the card's DMA, SPI, I2C) and JACK's clients, above
// everything else. Above the interrupts a heavy engine holds the card up:
// every JACK client is late (Pi-tested, live mode, JACK 32, a 512 frame
// buffer near its limit).
// Each engine sets it once, when it starts its thread: Csound (PiHost),
// scsynth's own buffer (jack-own-buffer.patch), the programs
// (neb_jack_buffer.h). Stock Pd cannot be told: Nebulae sets its main thread
// once after Pd's start (PiHost::EngineStarted). The Pi only.
#pragma once

#include <sys/types.h>

#include "util/classlogger.h"

namespace neb {

// PREEMPT_RT's threaded interrupts.
constexpr int kIrqThreadPriority = 50;
constexpr int kComputePriority = kIrqThreadPriority - 1;

// aTid to SCHED_FIFO kComputePriority; false (logged) without permission.
bool SetComputePriority(pid_t aTid, Logger &aLog);

}  // namespace neb

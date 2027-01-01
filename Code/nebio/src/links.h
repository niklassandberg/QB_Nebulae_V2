// links.h - OSC over UDP (liblo) between nebio and the engines. Out: the
// engines' targets by name (targets.h), each its own socket and lock, so no
// send waits for another. In: one listener on 3011 for every engine.
#pragma once

#include <lo/lo.h>

#include <string>

#include "targets.h"

namespace nebio {

// The engines' targets by name (targets.h), each a socket to 127.0.0.1.
Targets &TheTargets();

// The listener on 3011, for every engine: /neb/led/... (raw encoders),
// /neb/<engine>/ready and /neb/<engine>/idle.
bool StartListener();
void StopListener();
bool ListenerRunning();
// From now on "/neb/<aEngine>/ready" and ".../idle" count (both cleared);
// starts the listener. False: it could not start.
bool ReadyWatch(const std::string &aEngine);
// "/neb/<aEngine>/ready" or ".../idle" came since its ReadyWatch.
bool Ready(const std::string &aEngine);
bool Idle(const std::string &aEngine);

// OSC number argument i as double (an engine sends f, i, d or h).
bool OscNumber(const char *aTypes, lo_arg **aArgv, int aArgc, int aI, double &aOut);

}  // namespace nebio

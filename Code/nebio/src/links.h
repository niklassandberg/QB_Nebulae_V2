// links.h - OSC over UDP (liblo) between nebio and the engines. Out: the
// engine's port (Engine) and any port by number (PortTarget). In: one
// listener on 3011 for every engine. Each target has its own lock: none
// waits for another.
#pragma once

#include <lo/lo.h>

#include <atomic>
#include <mutex>
#include <string>

namespace nebio {

class OscTarget {
public:
    // 127.0.0.1:port, replacing the old address.
    bool Open(int aPort);
    void Close();
    bool IsOpen() const { return mAddress != nullptr; }
    // Nothing is sent while closed. Frees message.
    void Send(const char *aPath, lo_message aMessage);
    void SendInt(const char *aPath, int aValue);
    void SendFloat(const char *aPath, double aValue);

private:
    std::mutex mMutex;
    lo_address mAddress = nullptr;
};

// The bank's engine, nebio_osc_open's port: sends and the raw encoders.
OscTarget &Engine();
// 127.0.0.1:aPort, opened at the first use and kept.
OscTarget &PortTarget(int aPort);

// An OSC message of strings to 127.0.0.1:aPort, for any engine.
void SendStrings(int aPort, const char *aPath, const char *const *aArgs, int aCount);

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

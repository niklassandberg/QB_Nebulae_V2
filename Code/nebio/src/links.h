// links.h - OSC over UDP (liblo) between nebio and the engines. Out: sclang
// (3010), the Pd or program port, scsynth's control buses (57110). In: one
// listener on 3011 for every engine. Each target has its own lock: none
// waits for another.
#pragma once

#include <lo/lo.h>

#include <atomic>
#include <mutex>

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

OscTarget &Sclang();
bool OpenSclang();
// Pd or a program, nebio_osc_open's port.
OscTarget &OscEngine();
OscTarget &Scsynth();
// The bank's engine (NEBIO_ENGINE_*), for the raw encoders.
void SetEngine(int aTarget);
OscTarget &Engine();

// "/sclang/loadScFile <file> <routes>": the routes ride along with the load,
// so sclang has them before the patch runs, and nothing is asked back.
void LoadPatch(const char *aFile, const char *aRoutes);

// The listener on 3011: /neb/sc/ready and /neb/sc/idle from sclang, /neb/led/...
// (raw encoders) from any engine.
bool StartListener();
void StopListener();
bool ListenerRunning();
extern std::atomic<bool> gSynthIsUp;
// /neb/sc/idle: sclang's soft reset is done, the old patch gone, scsynth silent.
extern std::atomic<bool> gScIdle;
// Until /neb/sc/ready arrives (woken by it, as a snapshot by the input thread),
// at most aSeconds; true: it is up.
bool WaitSynthUp(double aSeconds);
// Clears ready and idle, before a load.
void SetSynthDown();

// OSC number argument i as double (an engine sends f, i, d or h).
bool OscNumber(const char *aTypes, lo_arg **aArgv, int aArgc, int aI, double &aOut);

}  // namespace nebio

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
    bool open(int port);
    void close();
    bool isOpen() const { return address_ != nullptr; }
    // Nothing is sent while closed. Frees message.
    void send(const char *path, lo_message message);
    void sendInt(const char *path, int value);
    void sendFloat(const char *path, double value);

private:
    std::mutex mutex_;
    lo_address address_ = nullptr;
};

OscTarget &sclang();
bool openSclang();
// Pd or a program, nebio_osc_open's port.
OscTarget &oscEngine();
OscTarget &scsynth();
// The bank's engine (NEBIO_ENGINE_*), for the raw encoders.
void setEngine(int target);
OscTarget &engine();

// "/sclang/loadScFile <file> <routes>": the routes ride along with the load,
// so sclang has them before the patch runs, and nothing is asked back.
void loadPatch(const char *file, const char *routes);

// The listener on 3011: /neb/sc/up from sclang, /neb/led/... (raw encoders) from
// any engine.
bool startListener();
void stopListener();
bool listenerRunning();
extern std::atomic<bool> synthIsUp;
// Until /neb/sc/up arrives (woken by it, as a snapshot by the input thread),
// at most aSeconds; true: it is up.
bool waitSynthUp(double aSeconds);
void setSynthDown();

// OSC number argument i as double (an engine sends f, i, d or h).
bool oscNumber(const char *types, lo_arg **argv, int argc, int i, double &out);

}  // namespace nebio

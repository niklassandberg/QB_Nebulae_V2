// links.h - OSC over UDP (liblo): to sclang (ScLink), to scsynth's control
// buses (ScsynthLink), and to the engine of the Pd or programs bank (OscLink).
// Each has its own lock: none waits for another.
#pragma once

#include <lo/lo.h>

#include <atomic>
#include <map>
#include <mutex>
#include <string>

namespace nebio {

class ScLink {
public:
    static ScLink &instance();

    bool openSender();
    void closeSender();
    bool senderOpen() const { return target_ != nullptr; }
    bool startListener();
    void stopListener();
    bool listenerRunning() const { return server_ != nullptr; }

    void sendPathInt(const char *path, int value);
    void sendPathFloat(const char *path, double value);
    void loadPatch(const char *file, const char *routes);

    std::atomic<bool> synthIsUp{false};
    std::atomic<bool> handshake{false};

private:
    ScLink() = default;

    static int onSynthUp(const char *, const char *, lo_arg **, int, lo_message, void *);
    static int onReady(const char *, const char *, lo_arg **, int, lo_message, void *);
    static int onLed(const char *, const char *, lo_arg **, int, lo_message, void *);
    static int onOther(const char *, const char *, lo_arg **, int, lo_message, void *);
    static void onError(int num, const char *msg, const char *where);

    std::mutex mutex_;
    lo_address target_ = nullptr;
    lo_server_thread server_ = nullptr;
};

// The engine of the Pd or programs bank: OSC to 127.0.0.1 (Pd on 3000, a
// program on its .prog's oscport), a float to any path. No change check
// here: Python sends only what changed.
class OscLink {
public:
    static OscLink &instance();

    bool open(int port);
    void close();
    bool isOpen() const { return target_ != nullptr; }
    void sendFloat(const char *path, double value);

private:
    OscLink() = default;

    std::mutex mutex_;
    lo_address target_ = nullptr;
};

// scsynth itself (127.0.0.1:57110): /c_set on a control bus, for the
// "/scsynth/<name>" lines of an .scd's nebconfig block. Send only, so a
// value takes no detour through sclang.
class ScsynthLink {
public:
    static ScsynthLink &instance();

    void setBus(int bus, double value);

private:
    ScsynthLink() = default;

    std::mutex mutex_;
    lo_address target_ = nullptr;
};

}  // namespace nebio

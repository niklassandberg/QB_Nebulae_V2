#include "links.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>

#include "leds.h"
#include "log.h"
#include "nebio.h"

namespace nebio {

namespace {
constexpr const char *kHost = "127.0.0.1";
constexpr int kSclangPort = 3010;
constexpr const char *kListenPort = "3011";
constexpr int kScsynthPort = 57110;

// Index = NEBIO_RGB_* id
constexpr const char *kLedPath[4] = {"/neb/led/pitch_pos", "/neb/led/pitch_neg",
                                     "/neb/led/speed_pos", "/neb/led/speed_neg"};

std::atomic<int> gEngineTarget{NEBIO_ENGINE_SCLANG};
std::mutex gListenerMutex;
lo_server_thread gServer = nullptr;

void OnError(int aNum, const char *aMsg, const char *aWhere) {
    LogError("OSC server error %d in %s: %s", aNum, aWhere ? aWhere : "?", aMsg ? aMsg : "?");
}

std::mutex gSynthMutex;
std::condition_variable gSynthCv;

int OnSynthUp(const char *, const char *, lo_arg **, int, lo_message, void *) {
    {
        std::lock_guard<std::mutex> lock(gSynthMutex);
        gSynthIsUp = true;
    }
    gSynthCv.notify_all();
    return 0;
}

int OnScIdle(const char *, const char *, lo_arg **, int, lo_message, void *) {
    gScIdle = true;
    return 0;
}

int OnLed(const char *aPath, const char *aTypes, lo_arg **aArgv, int aArgc, lo_message, void *aUser) {
    int id = static_cast<int>(reinterpret_cast<intptr_t>(aUser));
    double rgb[3];
    for (int k = 0; k < 3; ++k) {
        if (!OscNumber(aTypes, aArgv, aArgc, k, rgb[k])) {
            LogError("%s: expected r g b (0-4095)", aPath);
            return 0;
        }
    }
    Leds::Instance().SetScRgb(id, rgb[0], rgb[1], rgb[2]);
    return 0;
}

int OnProgress(const char *aPath, const char *aTypes, lo_arg **aArgv, int aArgc, lo_message, void *) {
    double fraction, seconds = 0;
    if (!OscNumber(aTypes, aArgv, aArgc, 0, fraction)) {
        LogError("%s: expected a fraction 0-1 (< 0: off) [and seconds 1-10]", aPath);
        return 0;
    }
    // Optional: shown that long after this message.
    if (aArgc > 1 && OscNumber(aTypes, aArgv, aArgc, 1, seconds))
        seconds = seconds < 1 ? 1 : (seconds > 10 ? 10 : seconds);
    Leds::Instance().SetProgress(fraction, seconds);
    return 0;
}

int OnPoint(const char *aPath, const char *aTypes, lo_arg **aArgv, int aArgc, lo_message, void *) {
    double position, spread = 0, seconds = 0;
    if (!OscNumber(aTypes, aArgv, aArgc, 0, position)) {
        LogError("%s: expected a position 0-1 (< 0: off) [spread 0-1] [seconds 1-10]", aPath);
        return 0;
    }
    if (aArgc > 1) OscNumber(aTypes, aArgv, aArgc, 1, spread);
    // Optional: shown that long after this message.
    if (aArgc > 2 && OscNumber(aTypes, aArgv, aArgc, 2, seconds))
        seconds = seconds < 1 ? 1 : (seconds > 10 ? 10 : seconds);
    Leds::Instance().SetPoint(position, spread, seconds);
    return 0;
}

int OnOther(const char *aPath, const char *, lo_arg **, int, lo_message, void *) {
    LogError("OSC message not handled: %s", aPath ? aPath : "?");
    return 0;
}
}  // namespace

std::atomic<bool> gSynthIsUp{false};
std::atomic<bool> gScIdle{false};

bool WaitSynthUp(double aSeconds) {
    std::unique_lock<std::mutex> lock(gSynthMutex);
    return gSynthCv.wait_for(lock, std::chrono::duration<double>(aSeconds), [] { return gSynthIsUp.load(); });
}

void SetSynthDown() {
    std::lock_guard<std::mutex> lock(gSynthMutex);
    gSynthIsUp = false;
    gScIdle = false;
}

bool OscNumber(const char *aTypes, lo_arg **aArgv, int aArgc, int aI, double &aOut) {
    if (aI >= aArgc || !aTypes) return false;
    switch (aTypes[aI]) {
        case 'f': aOut = aArgv[aI]->f; return true;
        case 'i': aOut = aArgv[aI]->i; return true;
        case 'd': aOut = aArgv[aI]->d; return true;
        case 'h': aOut = static_cast<double>(aArgv[aI]->h); return true;
        default: return false;
    }
}

bool OscTarget::Open(int aPort) {
    std::lock_guard<std::mutex> lock(mMutex);
    if (mAddress) lo_address_free(mAddress);
    std::string p = std::to_string(aPort);
    mAddress = lo_address_new(kHost, p.c_str());
    if (!mAddress) LogError("could not create OSC address %s:%s", kHost, p.c_str());
    return mAddress != nullptr;
}

void OscTarget::Close() {
    std::lock_guard<std::mutex> lock(mMutex);
    if (mAddress) lo_address_free(mAddress);
    mAddress = nullptr;
}

void OscTarget::Send(const char *aPath, lo_message aMessage) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mAddress && lo_send_message(mAddress, aPath, aMessage) < 0)
            LogError("could not send %s: %s", aPath, lo_address_errstr(mAddress));
    }
    lo_message_free(aMessage);
}

void OscTarget::SendInt(const char *aPath, int aValue) {
    lo_message m = lo_message_new();
    lo_message_add_int32(m, aValue);
    Send(aPath, m);
}

void OscTarget::SendFloat(const char *aPath, double aValue) {
    lo_message m = lo_message_new();
    lo_message_add_float(m, static_cast<float>(aValue));
    Send(aPath, m);
}

// Never destroyed, see GpioChip.
OscTarget &Sclang() {
    static OscTarget *sTarget = new OscTarget();
    return *sTarget;
}

OscTarget &OscEngine() {
    static OscTarget *sTarget = new OscTarget();
    return *sTarget;
}

OscTarget &Scsynth() {
    static OscTarget *sTarget = [] {
        auto *target = new OscTarget();
        target->Open(kScsynthPort);
        return target;
    }();
    return *sTarget;
}

void SetEngine(int aTarget) { gEngineTarget = aTarget; }

OscTarget &Engine() { return gEngineTarget == NEBIO_ENGINE_OSC ? OscEngine() : Sclang(); }

bool OpenSclang() { return Sclang().Open(kSclangPort); }

void LoadPatch(const char *aFile, const char *aRoutes) {
    lo_message m = lo_message_new();
    lo_message_add_string(m, aFile ? aFile : "");
    lo_message_add_string(m, aRoutes ? aRoutes : "");
    Sclang().Send("/sclang/loadScFile", m);
}

bool StartListener() {
    std::lock_guard<std::mutex> lock(gListenerMutex);
    if (gServer) return true;
    gServer = lo_server_thread_new(kListenPort, &OnError);
    if (!gServer) {
        LogError("could not listen for OSC on port %s", kListenPort);
        return false;
    }
    lo_server_thread_add_method(gServer, "/neb/sc/ready", nullptr, &OnSynthUp, nullptr);
    lo_server_thread_add_method(gServer, "/neb/sc/idle", nullptr, &OnScIdle, nullptr);
    lo_server_thread_add_method(gServer, "/neb/led/progress", nullptr, &OnProgress, nullptr);
    lo_server_thread_add_method(gServer, "/neb/led/point", nullptr, &OnPoint, nullptr);
    for (intptr_t id = 0; id < 4; ++id)
        lo_server_thread_add_method(gServer, kLedPath[id], nullptr, &OnLed, reinterpret_cast<void *>(id));
    lo_server_thread_add_method(gServer, nullptr, nullptr, &OnOther, nullptr);
    if (lo_server_thread_start(gServer) != 0) {
        LogError("could not start OSC listener thread");
        lo_server_thread_free(gServer);
        gServer = nullptr;
        return false;
    }
    return true;
}

void StopListener() {
    std::lock_guard<std::mutex> lock(gListenerMutex);
    if (!gServer) return;
    lo_server_thread_stop(gServer);
    lo_server_thread_free(gServer);
    gServer = nullptr;
}

bool ListenerRunning() {
    std::lock_guard<std::mutex> lock(gListenerMutex);
    return gServer != nullptr;
}

}  // namespace nebio

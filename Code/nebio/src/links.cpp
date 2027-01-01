#include "links.h"

#include <cstdint>
#include <map>
#include <mutex>
#include <string>

#include "leds.h"
#include "log.h"
#include "nebio.h"

namespace nebio {

namespace {
constexpr const char *kHost = "127.0.0.1";
constexpr const char *kListenPort = "3011";

// Index = NEBIO_RGB_* id
constexpr const char *kLedPath[4] = {"/neb/led/pitch_pos", "/neb/led/pitch_neg",
                                     "/neb/led/speed_pos", "/neb/led/speed_neg"};

std::mutex gListenerMutex;
lo_server_thread gServer = nullptr;

void OnError(int aNum, const char *aMsg, const char *aWhere) {
    LogError("OSC server error %d in %s: %s", aNum, aWhere ? aWhere : "?", aMsg ? aMsg : "?");
}

std::mutex gStateMutex;
// Engine name -> its "/neb/<name>/ready" and "/neb/<name>/idle" came since
// its ReadyWatch.
std::map<std::string, bool> gReady, gIdle;

// "/neb/<engine>/ready" and "/neb/<engine>/idle" from any engine: nebio knows
// no engine by name. Anything else goes on to the next method.
int OnEngineState(const char *aPath, const char *, lo_arg **, int, lo_message, void *) {
    const std::string path = aPath ? aPath : "", head = "/neb/";
    size_t slash = path.rfind('/');
    if (path.compare(0, head.size(), head) != 0 || slash == std::string::npos || slash <= head.size())
        return 1;
    std::string name = path.substr(head.size(), slash - head.size()), event = path.substr(slash + 1);
    if (name.find('/') != std::string::npos || (event != "ready" && event != "idle")) return 1;
    std::lock_guard<std::mutex> lock(gStateMutex);
    (event == "ready" ? gReady : gIdle)[name] = true;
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
    Leds::Instance().SetEngineRgb(id, rgb[0], rgb[1], rgb[2]);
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

bool ReadyWatch(const std::string &aEngine) {
    {
        std::lock_guard<std::mutex> lock(gStateMutex);
        gReady[aEngine] = false;
        gIdle[aEngine] = false;
    }
    return StartListener();
}

bool Ready(const std::string &aEngine) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    auto it = gReady.find(aEngine);
    return it != gReady.end() && it->second;
}

bool Idle(const std::string &aEngine) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    auto it = gIdle.find(aEngine);
    return it != gIdle.end() && it->second;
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
OscTarget &Engine() {
    static OscTarget *sTarget = new OscTarget();
    return *sTarget;
}

OscTarget &PortTarget(int aPort) {
    static std::mutex sMutex;
    static auto *sTargets = new std::map<int, OscTarget *>();
    std::lock_guard<std::mutex> lock(sMutex);
    OscTarget *&target = (*sTargets)[aPort];
    if (!target) {
        target = new OscTarget();
        target->Open(aPort);
    }
    return *target;
}

void SendStrings(int aPort, const char *aPath, const char *const *aArgs, int aCount) {
    lo_address address = lo_address_new("127.0.0.1", std::to_string(aPort).c_str());
    if (!address) return;
    lo_message m = lo_message_new();
    for (int i = 0; i < aCount; ++i) lo_message_add_string(m, aArgs[i] ? aArgs[i] : "");
    if (lo_send_message(address, aPath, m) < 0)
        LogError("could not send %s: %s", aPath, lo_address_errstr(address));
    lo_message_free(m);
    lo_address_free(address);
}

bool StartListener() {
    std::lock_guard<std::mutex> lock(gListenerMutex);
    if (gServer) return true;
    gServer = lo_server_thread_new(kListenPort, &OnError);
    if (!gServer) {
        LogError("could not listen for OSC on port %s", kListenPort);
        return false;
    }
    lo_server_thread_add_method(gServer, "/neb/led/progress", nullptr, &OnProgress, nullptr);
    lo_server_thread_add_method(gServer, "/neb/led/point", nullptr, &OnPoint, nullptr);
    for (intptr_t id = 0; id < 4; ++id)
        lo_server_thread_add_method(gServer, kLedPath[id], nullptr, &OnLed, reinterpret_cast<void *>(id));
    lo_server_thread_add_method(gServer, nullptr, nullptr, &OnEngineState, nullptr);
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

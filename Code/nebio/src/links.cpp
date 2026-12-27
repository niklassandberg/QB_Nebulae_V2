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

std::atomic<int> engineTarget{NEBIO_ENGINE_SCLANG};
std::mutex listenerMutex;
lo_server_thread server = nullptr;

void onError(int num, const char *msg, const char *where) {
    logError("OSC server error %d in %s: %s", num, where ? where : "?", msg ? msg : "?");
}

std::mutex synthMutex;
std::condition_variable synthCv;

int onSynthUp(const char *, const char *, lo_arg **, int, lo_message, void *) {
    {
        std::lock_guard<std::mutex> lock(synthMutex);
        synthIsUp = true;
    }
    synthCv.notify_all();
    return 0;
}

int onLed(const char *path, const char *types, lo_arg **argv, int argc, lo_message, void *user) {
    int id = static_cast<int>(reinterpret_cast<intptr_t>(user));
    double rgb[3];
    for (int k = 0; k < 3; ++k) {
        if (!oscNumber(types, argv, argc, k, rgb[k])) {
            logError("%s: expected r g b (0-4095)", path);
            return 0;
        }
    }
    Leds::instance().setScRgb(id, rgb[0], rgb[1], rgb[2]);
    return 0;
}

int onProgress(const char *path, const char *types, lo_arg **argv, int argc, lo_message, void *) {
    double fraction, seconds = 0;
    if (!oscNumber(types, argv, argc, 0, fraction)) {
        logError("%s: expected a fraction 0-1 (< 0: off) [and seconds 1-10]", path);
        return 0;
    }
    // Optional: shown that long after this message.
    if (argc > 1 && oscNumber(types, argv, argc, 1, seconds))
        seconds = seconds < 1 ? 1 : (seconds > 10 ? 10 : seconds);
    Leds::instance().setProgress(fraction, seconds);
    return 0;
}

int onPoint(const char *path, const char *types, lo_arg **argv, int argc, lo_message, void *) {
    double position, spread = 0, seconds = 0;
    if (!oscNumber(types, argv, argc, 0, position)) {
        logError("%s: expected a position 0-1 (< 0: off) [spread 0-1] [seconds 1-10]", path);
        return 0;
    }
    if (argc > 1) oscNumber(types, argv, argc, 1, spread);
    // Optional: shown that long after this message.
    if (argc > 2 && oscNumber(types, argv, argc, 2, seconds))
        seconds = seconds < 1 ? 1 : (seconds > 10 ? 10 : seconds);
    Leds::instance().setPoint(position, spread, seconds);
    return 0;
}

int onOther(const char *path, const char *, lo_arg **, int, lo_message, void *) {
    logError("OSC message not handled: %s", path ? path : "?");
    return 0;
}
}  // namespace

std::atomic<bool> synthIsUp{false};

bool waitSynthUp(double aSeconds) {
    std::unique_lock<std::mutex> lock(synthMutex);
    return synthCv.wait_for(lock, std::chrono::duration<double>(aSeconds), [] { return synthIsUp.load(); });
}

void setSynthDown() {
    std::lock_guard<std::mutex> lock(synthMutex);
    synthIsUp = false;
}

bool oscNumber(const char *types, lo_arg **argv, int argc, int i, double &out) {
    if (i >= argc || !types) return false;
    switch (types[i]) {
        case 'f': out = argv[i]->f; return true;
        case 'i': out = argv[i]->i; return true;
        case 'd': out = argv[i]->d; return true;
        case 'h': out = static_cast<double>(argv[i]->h); return true;
        default: return false;
    }
}

bool OscTarget::open(int port) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (address_) lo_address_free(address_);
    std::string p = std::to_string(port);
    address_ = lo_address_new(kHost, p.c_str());
    if (!address_) logError("could not create OSC address %s:%s", kHost, p.c_str());
    return address_ != nullptr;
}

void OscTarget::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (address_) lo_address_free(address_);
    address_ = nullptr;
}

void OscTarget::send(const char *path, lo_message message) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (address_ && lo_send_message(address_, path, message) < 0)
            logError("could not send %s: %s", path, lo_address_errstr(address_));
    }
    lo_message_free(message);
}

void OscTarget::sendInt(const char *path, int value) {
    lo_message m = lo_message_new();
    lo_message_add_int32(m, value);
    send(path, m);
}

void OscTarget::sendFloat(const char *path, double value) {
    lo_message m = lo_message_new();
    lo_message_add_float(m, static_cast<float>(value));
    send(path, m);
}

// Never destroyed, see GpioChip.
OscTarget &sclang() {
    static OscTarget *t = new OscTarget();
    return *t;
}

OscTarget &oscEngine() {
    static OscTarget *t = new OscTarget();
    return *t;
}

OscTarget &scsynth() {
    static OscTarget *t = [] {
        auto *target = new OscTarget();
        target->open(kScsynthPort);
        return target;
    }();
    return *t;
}

void setEngine(int target) { engineTarget = target; }

OscTarget &engine() { return engineTarget == NEBIO_ENGINE_OSC ? oscEngine() : sclang(); }

bool openSclang() { return sclang().open(kSclangPort); }

void loadPatch(const char *file, const char *routes) {
    lo_message m = lo_message_new();
    lo_message_add_string(m, file ? file : "");
    lo_message_add_string(m, routes ? routes : "");
    sclang().send("/sclang/loadScFile", m);
}

bool startListener() {
    std::lock_guard<std::mutex> lock(listenerMutex);
    if (server) return true;
    server = lo_server_thread_new(kListenPort, &onError);
    if (!server) {
        logError("could not listen for OSC on port %s", kListenPort);
        return false;
    }
    lo_server_thread_add_method(server, "/neb/sc/up", nullptr, &onSynthUp, nullptr);
    lo_server_thread_add_method(server, "/neb/led/progress", nullptr, &onProgress, nullptr);
    lo_server_thread_add_method(server, "/neb/led/point", nullptr, &onPoint, nullptr);
    for (intptr_t id = 0; id < 4; ++id)
        lo_server_thread_add_method(server, kLedPath[id], nullptr, &onLed, reinterpret_cast<void *>(id));
    lo_server_thread_add_method(server, nullptr, nullptr, &onOther, nullptr);
    if (lo_server_thread_start(server) != 0) {
        logError("could not start OSC listener thread");
        lo_server_thread_free(server);
        server = nullptr;
        return false;
    }
    return true;
}

void stopListener() {
    std::lock_guard<std::mutex> lock(listenerMutex);
    if (!server) return;
    lo_server_thread_stop(server);
    lo_server_thread_free(server);
    server = nullptr;
}

bool listenerRunning() {
    std::lock_guard<std::mutex> lock(listenerMutex);
    return server != nullptr;
}

}  // namespace nebio

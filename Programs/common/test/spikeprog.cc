// A test program on neb::JackBuffer: in -> out, and every --every-ms of
// audio one process() call busy-waits --spike-ms (a heavy block, as an FFT).
// Prints at exit the most frames one process() call got (-z).
//   spikeprog [-z <frames>] [-Z <frames>] [--spike-ms 2] [--every-ms 200]
#include <jack/jack.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

#include "neb_jack_buffer.h"

namespace {

volatile sig_atomic_t gQuit = 0;
double gSpikeMs = 2.0;
long long gEveryFrames = 9600;
long long gFrames = 0;
std::atomic<int> gMostFrames{0};

void Process(const float *const *aIn, float *const *aOut, int aFrames) {
    if (aFrames > gMostFrames.load()) gMostFrames.store(aFrames);
    for (int i = 0; i < aFrames; ++i) aOut[0][i] = aIn[0][i];
    long long before = gFrames;
    gFrames += aFrames;
    if (gSpikeMs > 0 && before / gEveryFrames != gFrames / gEveryFrames) {
        auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(static_cast<long>(gSpikeMs * 1000));
        while (std::chrono::steady_clock::now() < end) {
        }
    }
}

void OnSignal(int) { gQuit = 1; }

}  // namespace

int main(int aArgc, char **aArgv) {
    neb::BufferArgs args = neb::TakeBufferArgs(aArgc, aArgv);
    double everyMs = 200;
    for (int i = 1; i + 1 < aArgc; ++i) {
        if (!std::strcmp(aArgv[i], "--spike-ms")) gSpikeMs = std::atof(aArgv[++i]);
        else if (!std::strcmp(aArgv[i], "--every-ms")) everyMs = std::atof(aArgv[++i]);
    }
    std::signal(SIGTERM, OnSignal);
    std::signal(SIGINT, OnSignal);
    jack_client_t *client = jack_client_open("spikeprog", JackNoStartServer, nullptr);
    if (!client) {
        std::fprintf(stderr, "spikeprog: no JACK server\n");
        return 1;
    }
    gEveryFrames = static_cast<long long>(everyMs * jack_get_sample_rate(client) / 1000);
    jack_port_t *in = jack_port_register(client, "in", JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0);
    jack_port_t *out = jack_port_register(client, "out", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    neb::JackBuffer buffer;
    buffer.Attach(client, {in}, {out}, args, Process, "spikeprog");
    jack_activate(client);
    while (!gQuit) {
        usleep(100000);
        buffer.Poll();
    }
    jack_client_close(client);
    std::fprintf(stderr, "spikeprog: at most %d frames per process()\n", gMostFrames.load());
    return 0;
}

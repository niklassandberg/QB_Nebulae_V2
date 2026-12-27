// Measures Pd on JACK from outside: a click every 0.1 s into Pd's first input
// and the frames until it comes back at Pd's first output, minus the same
// through a direct loop (JACK's own delay for a loop through a client), so
// what is left is Pd's own buffer. Also JACK's xruns while it runs.
//   pdbuftest <seconds> [client]    client: "Pure Data" (Pd 0.57), or a program
//                                   (Programs/common/test)
#include <jack/jack.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr long long kEvery = 4800;
// Pd fills its ring first: no clicks in the first second.
constexpr long long kWarmUp = 48000;

struct Loop {
    jack_port_t *mOut = nullptr;
    jack_port_t *mIn = nullptr;
    long long mSent = -1;
    std::vector<long long> mDelays;
    int mLost = 0;
};

Loop gPd, gDirect;
long long gFrame = 0;
std::atomic<int> gXruns{0};
std::atomic<bool> gCounting{false};

void Watch(Loop &aLoop, const float *aIn, long long aStart, jack_nframes_t aFrames) {
    if (aLoop.mSent < 0) return;
    for (jack_nframes_t i = 0; i < aFrames; ++i) {
        if (aIn[i] > 0.5f) {
            if (aLoop.mDelays.size() < aLoop.mDelays.capacity()) aLoop.mDelays.push_back(aStart + i - aLoop.mSent);
            aLoop.mSent = -1;
            return;
        }
    }
    if (aStart + aFrames - aLoop.mSent > kEvery) {
        ++aLoop.mLost;
        aLoop.mSent = -1;
    }
}

int Process(jack_nframes_t aFrames, void *) {
    static long long sFirstClick = -1;
    long long start = gFrame;
    if (gCounting && sFirstClick < 0) sFirstClick = start + kWarmUp;
    for (Loop *loop : {&gPd, &gDirect}) {
        auto *out = static_cast<float *>(jack_port_get_buffer(loop->mOut, aFrames));
        auto *in = static_cast<float *>(jack_port_get_buffer(loop->mIn, aFrames));
        std::memset(out, 0, aFrames * sizeof(float));
        if (gCounting) Watch(*loop, in, start, aFrames);
        long long next = (start + kEvery - 1) / kEvery * kEvery;
        if (gCounting && sFirstClick >= 0 && next >= sFirstClick && next < start + aFrames) {
            if (loop->mSent >= 0) ++loop->mLost;
            out[next - start] = 1.f;
            loop->mSent = next;
        }
    }
    gFrame = start + aFrames;
    return 0;
}

int Xrun(void *) {
    if (gCounting) ++gXruns;
    return 0;
}

void Report(const char *aName, Loop &aLoop) {
    auto &d = aLoop.mDelays;
    if (d.empty()) {
        std::printf("%s: no click came back (%d lost)\n", aName, aLoop.mLost);
        return;
    }
    std::sort(d.begin(), d.end());
    std::printf("%s: %zu clicks back, %d lost, delay %lld .. %lld frames (median %lld)\n", aName, d.size(),
                aLoop.mLost, d.front(), d.back(), d[d.size() / 2]);
}

}  // namespace

int main(int aArgc, char **aArgv) {
    int seconds = aArgc > 1 ? std::atoi(aArgv[1]) : 5;
    std::string pattern = std::string("^") + (aArgc > 2 ? aArgv[2] : "Pure Data") + ":";
    jack_client_t *client = jack_client_open("pdbuftest", JackNoStartServer, nullptr);
    if (!client) {
        std::printf("no JACK server\n");
        return 1;
    }
    gPd.mOut = jack_port_register(client, "to_pd", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    gPd.mIn = jack_port_register(client, "from_pd", JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0);
    gDirect.mOut = jack_port_register(client, "loop_out", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    gDirect.mIn = jack_port_register(client, "loop_in", JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0);
    gPd.mDelays.reserve(seconds * 10 + 20);
    gDirect.mDelays.reserve(seconds * 10 + 20);
    jack_set_process_callback(client, Process, nullptr);
    jack_set_xrun_callback(client, Xrun, nullptr);
    if (jack_activate(client) != 0) {
        std::printf("could not activate\n");
        return 1;
    }

    const char **pdIn = nullptr;
    const char **pdOut = nullptr;
    for (int i = 0; i < 100 && !(pdIn && pdOut); ++i) {
        if (!pdIn) pdIn = jack_get_ports(client, pattern.c_str(), JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput);
        if (!pdOut) pdOut = jack_get_ports(client, pattern.c_str(), JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput);
        if (!(pdIn && pdOut)) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (!pdIn || !pdOut) {
        std::printf("no ports of %s on this JACK server\n", pattern.c_str() + 1);
        return 1;
    }
    jack_connect(client, jack_port_name(gPd.mOut), pdIn[0]);
    jack_connect(client, pdOut[0], jack_port_name(gPd.mIn));
    jack_connect(client, jack_port_name(gDirect.mOut), jack_port_name(gDirect.mIn));
    jack_free(pdIn);
    jack_free(pdOut);

    gCounting = true;
    std::this_thread::sleep_for(std::chrono::seconds(seconds + 1));
    gCounting = false;
    jack_deactivate(client);

    Report(("through " + pattern.substr(1, pattern.size() - 2)).c_str(), gPd);
    Report("direct", gDirect);
    if (!gPd.mDelays.empty() && !gDirect.mDelays.empty())
        std::printf("own delay: %lld frames\n",
                    gPd.mDelays[gPd.mDelays.size() / 2] - gDirect.mDelays[gDirect.mDelays.size() / 2]);
    std::printf("JACK xruns: %d\n", gXruns.load());
    jack_client_close(client);
    return 0;
}

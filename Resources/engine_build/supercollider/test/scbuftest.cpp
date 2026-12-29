// Tests scsynth's own buffer from outside, through JACK.
//
//   scbuftest latency <defdir>          impulse through \thru: frames in -> out
//   scbuftest timing <defdir>           timed bundles of \click: when they sound
//   scbuftest spike <defdir> <synths> <seconds>
//                                       synchronized \fftspike synths: JACK xruns
//   scbuftest ownbuffer <defdir> <frames>
//                                       -Z while running (/cmd nebOwnBuffer), waits for /done
//
// Two JACK clients, so the graph has no cycle: "scb_send" -> SuperCollider ->
// "scb_recv", all in one JACK cycle. scsynth listens on UDP $SCB_PORT (57110).

#include <jack/jack.h>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

// ---- OSC ----------------------------------------------------------------

struct Osc {
    std::vector<char> b;
    void Pad() {
        while (b.size() % 4)
            b.push_back(0);
    }
    void Str(const std::string& aS) {
        b.insert(b.end(), aS.begin(), aS.end());
        b.push_back(0);
        Pad();
    }
    void Int(int32_t aV) {
        uint32_t v = htonl((uint32_t)aV);
        const char* p = (const char*)&v;
        b.insert(b.end(), p, p + 4);
    }
    void Float(float aF) {
        int32_t v;
        memcpy(&v, &aF, 4);
        Int(v);
    }
};

std::vector<char> Message(const std::string& aAddr, const std::string& aTypes, const std::vector<std::string>& aStrs,
                          const std::vector<int32_t>& aInts, const std::vector<float>& aFloats = {}) {
    Osc o;
    o.Str(aAddr);
    o.Str("," + aTypes);
    size_t s = 0, i = 0, f = 0;
    for (char t : aTypes) {
        if (t == 's')
            o.Str(aStrs[s++]);
        else if (t == 'i')
            o.Int(aInts[i++]);
        else if (t == 'f')
            o.Float(aFloats[f++]);
    }
    return o.b;
}

uint64_t NtpNow() {
    timeval tv;
    gettimeofday(&tv, nullptr);
    return ((uint64_t)(tv.tv_sec + 2208988800u) << 32) + (uint64_t)((double)tv.tv_usec * 4294.967296);
}

std::vector<char> Bundle(uint64_t aTime, const std::vector<std::vector<char>>& aMsgs) {
    Osc o;
    o.Str("#bundle");
    o.Int((int32_t)(aTime >> 32));
    o.Int((int32_t)(aTime & 0xffffffff));
    for (auto& m : aMsgs) {
        o.Int((int32_t)m.size());
        o.b.insert(o.b.end(), m.begin(), m.end());
    }
    return o.b;
}

int gSock = -1;
sockaddr_in gServer;

void Send(const std::vector<char>& aPacket) {
    sendto(gSock, aPacket.data(), aPacket.size(), 0, (sockaddr*)&gServer, sizeof gServer);
}

// Waits for /synced (after /sync 1).
bool Sync() {
    Send(Message("/sync", "i", {}, { 1 }));
    char buf[1024];
    for (int i = 0; i < 100; ++i) {
        timeval tv { 0, 100000 };
        setsockopt(gSock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        ssize_t n = recv(gSock, buf, sizeof buf, 0);
        if (n > 0 && strncmp(buf, "/synced", 7) == 0)
            return true;
    }
    return false;
}

// "/cmd nebOwnBuffer <frames>": -Z while scsynth runs; waits for its /done.
int OwnBuffer(int aFrames) {
    Send(Message("/cmd", "si", { "nebOwnBuffer" }, { aFrames }));
    char buf[1024];
    for (int i = 0; i < 30; ++i) {
        timeval tv { 0, 100000 };
        setsockopt(gSock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        ssize_t n = recv(gSock, buf, sizeof buf, 0);
        // "/done\0\0\0,s\0\0nebOwnBuffer\0": the command's name after the type tags.
        if (n > 16 && strncmp(buf, "/done", 5) == 0 && memmem(buf, n, "nebOwnBuffer", 12)) {
            printf("own buffer %d: done\n", aFrames);
            return 0;
        }
    }
    printf("own buffer %d: no /done within 3 s\n", aFrames);
    return 1;
}

// ---- JACK ---------------------------------------------------------------

jack_client_t *gSendClient, *gRecvClient;
jack_port_t *gOut, *gIn;
std::atomic<int64_t> gImpulseAt { -1 }; // absolute frame to send an impulse at
std::atomic<int64_t> gHeardAt { -1 }; // absolute frame the receiver heard it
std::atomic<bool> gListen { false };
std::atomic<int> gXruns { 0 };

int SendProcess(jack_nframes_t aFrames, void*) {
    float* out = (float*)jack_port_get_buffer(gOut, aFrames);
    memset(out, 0, aFrames * sizeof(float));
    int64_t start = jack_last_frame_time(gSendClient);
    int64_t at = gImpulseAt.load();
    if (at >= start && at < start + (int64_t)aFrames) {
        out[at - start] = 1.f;
        gImpulseAt.store(-1);
    }
    return 0;
}

int RecvProcess(jack_nframes_t aFrames, void*) {
    const float* in = (const float*)jack_port_get_buffer(gIn, aFrames);
    if (!gListen.load())
        return 0;
    int64_t start = jack_last_frame_time(gRecvClient);
    for (jack_nframes_t i = 0; i < aFrames; ++i) {
        if (std::fabs(in[i]) > 0.5f) {
            gHeardAt.store(start + i);
            gListen.store(false);
            break;
        }
    }
    return 0;
}

int Xrun(void*) {
    ++gXruns;
    return 0;
}

bool OpenJack() {
    gSendClient = jack_client_open("scb_send", JackNoStartServer, nullptr);
    gRecvClient = jack_client_open("scb_recv", JackNoStartServer, nullptr);
    if (!gSendClient || !gRecvClient)
        return false;
    gOut = jack_port_register(gSendClient, "out", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    gIn = jack_port_register(gRecvClient, "in", JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0);
    jack_set_process_callback(gSendClient, SendProcess, nullptr);
    jack_set_process_callback(gRecvClient, RecvProcess, nullptr);
    jack_set_xrun_callback(gRecvClient, Xrun, nullptr);
    if (jack_activate(gSendClient) || jack_activate(gRecvClient))
        return false;
    jack_connect(gSendClient, "scb_send:out", "SuperCollider:in_1");
    jack_connect(gRecvClient, "SuperCollider:out_1", "scb_recv:in");
    return true;
}

void Sleep(double aSeconds) { std::this_thread::sleep_for(std::chrono::microseconds((int64_t)(aSeconds * 1e6))); }

// Frames of the period JACK runs at now.
int Period() { return (int)jack_get_buffer_size(gRecvClient); }

int Latency(const std::string& aDefs) {
    Send(Message("/d_load", "s", { aDefs + "/thru.scsyndef" }, {}));
    Sync();
    Send(Message("/s_new", "siii", { "thru" }, { 1000, 0, 0 }));
    Sync();
    Sleep(0.3);
    int bad = 0;
    for (int i = 0; i < 5; ++i) {
        gHeardAt.store(-1);
        gListen.store(true);
        int64_t at = jack_frame_time(gSendClient) + 4 * Period() + i * 7;
        gImpulseAt.store(at);
        for (int w = 0; w < 200 && gHeardAt.load() < 0; ++w)
            Sleep(0.005);
        int64_t heard = gHeardAt.load();
        if (heard < 0) {
            printf("latency: impulse %d never came back\n", i);
            ++bad;
            continue;
        }
        printf("latency: %lld frames\n", (long long)(heard - at));
    }
    Send(Message("/n_free", "i", {}, { 1000 }));
    Sync();
    return bad;
}

// The frame a time of day (NTP) falls on, from one reading of both clocks.
int64_t FrameOf(uint64_t aNtp) {
    jack_time_t usecs = jack_get_time();
    uint64_t ntp = NtpNow();
    int64_t frameNow = jack_time_to_frames(gRecvClient, usecs);
    double seconds = ((double)(int64_t)(aNtp - ntp)) / 4294967296.0;
    return frameNow + (int64_t)llround(seconds * jack_get_sample_rate(gRecvClient));
}

int Timing(const std::string& aDefs) {
    Send(Message("/d_load", "s", { aDefs + "/click.scsyndef" }, {}));
    Sync();
    for (int i = 0; i < 6; ++i) {
        gHeardAt.store(-1);
        gListen.store(true);
        uint64_t when = NtpNow() + (uint64_t)(0.3 * 4294967296.0) + (uint64_t)i * 12345678u;
        Send(Bundle(when, { Message("/s_new", "siii", { "click" }, { -1, 0, 0 }) }));
        int64_t expected = FrameOf(when);
        for (int w = 0; w < 200 && gHeardAt.load() < 0; ++w)
            Sleep(0.005);
        int64_t heard = gHeardAt.load();
        if (heard < 0) {
            printf("timing: click %d never came\n", i);
            continue;
        }
        printf("timing: %+lld frames from its time\n", (long long)(heard - expected));
    }
    return 0;
}

int Spike(const std::string& aDefs, int aSynths, double aSeconds) {
    Send(Message("/d_load", "s", { aDefs + "/fftspike.scsyndef" }, {}));
    Sync();
    std::vector<std::vector<char>> msgs;
    for (int i = 0; i < aSynths; ++i)
        msgs.push_back(Message("/s_new", "siii", { "fftspike" }, { 2000 + i, 0, 0 }));
    // One bundle: every synth starts in the same block, so their FFTs come
    // at the same moment.
    Send(Bundle(NtpNow() + (uint64_t)(0.2 * 4294967296.0), msgs));
    Sleep(0.5);
    int before = gXruns.load();
    Sleep(aSeconds);
    int xruns = gXruns.load() - before;
    printf("spike: %d synths, %.0f s: %d JACK xruns\n", aSynths, aSeconds, xruns);
    Send(Message("/g_freeAll", "i", {}, { 0 }));
    Sync();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: scbuftest latency|timing|spike|ownbuffer <defdir> [synths seconds | frames]\n");
        return 2;
    }
    std::string test = argv[1], defs = argv[2];
    gSock = socket(AF_INET, SOCK_DGRAM, 0);
    gServer.sin_family = AF_INET;
    const char* port = getenv("SCB_PORT");
    gServer.sin_port = htons(port ? atoi(port) : 57110);
    inet_pton(AF_INET, "127.0.0.1", &gServer.sin_addr);
    if (!OpenJack()) {
        fprintf(stderr, "no JACK or no SuperCollider client\n");
        return 2;
    }
    if (!Sync()) {
        fprintf(stderr, "scsynth does not answer on %s\n", port ? port : "57110");
        return 2;
    }
    int bad = 0;
    if (test == "latency")
        bad = Latency(defs);
    else if (test == "timing")
        bad = Timing(defs);
    else if (test == "spike")
        bad = Spike(defs, argc > 3 ? atoi(argv[3]) : 20, argc > 4 ? atof(argv[4]) : 5);
    else if (test == "ownbuffer")
        bad = OwnBuffer(argc > 3 ? atoi(argv[3]) : 0);
    jack_client_close(gSendClient);
    jack_client_close(gRecvClient);
    return bad ? 1 : 0;
}

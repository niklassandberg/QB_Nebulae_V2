// A program's own buffer on JACK (-z, -Z), as scsynth's in the Nebulae's
// SuperCollider package (Resources/engine_build/supercollider/README.md).
//
// Without -Z, or with -Z at most JACK's period, the program computes in
// JACK's callback as before. With -Z larger, JACK's callback only moves
// samples: its input into a ring, its output from a ring, and every -Z
// frames it wakes a thread of the program's own, which computes the whole
// chunk at once. Chunk n's input is frames [n*Z, (n+1)*Z); its output plays
// from frame (n+2)*Z on: the thread has one chunk of time, and the buffer
// adds 2*Z frames from input to output. A chunk not ready in time plays as
// silence ("own buffer too small"). -z: the program's process() gets at most
// that many frames at a time (0: what comes).
//
//   neb::BufferArgs args = neb::TakeBufferArgs(argc, argv);   // first in main
//   neb::JackBuffer buffer;
//   buffer.Attach(client, {in}, {out_l, out_r}, args, process, "audrey");
//   jack_activate(client);
//   while (!quit) { usleep(100000); buffer.Poll(); }
//
// process(in, out, frames): in[ch] and out[ch] hold `frames` samples. It runs
// in JACK's thread or in the own one, never in both at once.
#pragma once

#include <arpa/inet.h>
#include <jack/jack.h>
#include <jack/thread.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace neb {

struct BufferArgs {
    int block = 0;
    int buffer = 0;
};

// Takes "-z <frames>" and "-Z <frames>" out of argv (argc shrinks), so the
// program's own argument loop does not see them.
inline BufferArgs TakeBufferArgs(int &aArgc, char **aArgv) {
    BufferArgs out;
    int kept = 1;
    for (int i = 1; i < aArgc; ++i) {
        bool block = !std::strcmp(aArgv[i], "-z"), buffer = !std::strcmp(aArgv[i], "-Z");
        if ((block || buffer) && i + 1 < aArgc) {
            int frames = std::atoi(aArgv[++i]);
            (block ? out.block : out.buffer) = frames > 0 ? frames : 0;
        } else {
            aArgv[kept++] = aArgv[i];
        }
    }
    aArgc = kept;
    aArgv[kept] = nullptr;
    return out;
}

class JackBuffer {
public:
    using Process = std::function<void(const float *const *aIn, float *const *aOut, int aFrames)>;

    ~JackBuffer() { StopRing(); }

    // Instead of jack_set_process_callback, before jack_activate.
    bool Attach(jack_client_t *aClient, std::vector<jack_port_t *> aIn, std::vector<jack_port_t *> aOut,
                BufferArgs aArgs, Process aProcess, std::string aName) {
        if (aIn.size() > kMaxChannels || aOut.size() > kMaxChannels) return false;
        mClient = aClient;
        mInPorts = std::move(aIn);
        mOutPorts = std::move(aOut);
        mArgs = aArgs;
        mProcess = std::move(aProcess);
        mName = std::move(aName);
        mPeriod.store(static_cast<int>(jack_get_buffer_size(aClient)));
        jack_set_process_callback(aClient, &JackBuffer::OnProcess, this);
        jack_set_buffer_size_callback(aClient, &JackBuffer::OnBufferSize, this);
        Configure();
        return true;
    }

    // In the program's main loop: follows a new JACK period, reports late
    // chunks (at most every 5 s), tells Nebulae once that it runs. Not real time.
    void Poll() {
        if (mChanged.exchange(false)) {
            StopRing();
            Configure();
        }
        if (!mSentReady && mRan.load(std::memory_order_acquire)) {
            mSentReady = true;
            SendReady();
        }
        Ring *ring = mRing.get();
        auto now = std::chrono::steady_clock::now();
        if (ring && now - mReportedAt >= std::chrono::seconds(5) &&
            (ring->Late() != mReportedLate || ring->Skipped() != mReportedSkipped)) {
            mReportedAt = now;
            mReportedLate = ring->Late();
            mReportedSkipped = ring->Skipped();
            std::fprintf(stderr, "%s: own buffer too small: %lld periods late, %lld chunks skipped in total\n",
                         mName.c_str(), static_cast<long long>(mReportedLate),
                         static_cast<long long>(mReportedSkipped));
        }
    }

    int Latency() const { return mRing ? 2 * mRing->Chunk() : 0; }

private:
    static constexpr size_t kMaxChannels = 8;

    class Ring {
    public:
        using Compute = std::function<void(const float *const *, float *const *, int)>;

        ~Ring() { Stop(); }

        bool Start(int aIn, int aOut, int aPeriod, int aChunk, int aPriority, Compute aCompute) {
            mNumIn = aIn;
            mNumOut = aOut;
            mPeriod = aPeriod;
            mChunk = aChunk;
            mSize = kSlots * aChunk;
            mCompute = std::move(aCompute);
            mIn.assign(static_cast<size_t>(aIn) * mSize, 0.f);
            mOut.assign(static_cast<size_t>(aOut) * mSize, 0.f);
            for (auto &c : mOutChunk) c.store(-1);
            mRun.store(true);
            sem_init(&mWake, 0, 0);
            pthread_attr_t attr;
            pthread_attr_init(&attr);
            if (aPriority > 0) {
                sched_param param{};
                param.sched_priority = aPriority;
                pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
                pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
                pthread_attr_setschedparam(&attr, &param);
            }
            int err = pthread_create(&mThread, &attr, &Ring::Main, this);
            mRealTime = aPriority > 0 && err == 0;
            // No permission for real time: a normal thread still works.
            if (err && aPriority > 0) {
                pthread_attr_setinheritsched(&attr, PTHREAD_INHERIT_SCHED);
                err = pthread_create(&mThread, &attr, &Ring::Main, this);
            }
            pthread_attr_destroy(&attr);
            mStarted = err == 0;
            if (!mStarted) sem_destroy(&mWake);
            return mStarted;
        }

        void Stop() {
            if (!mStarted) return;
            mRun.store(false);
            sem_post(&mWake);
            pthread_join(mThread, nullptr);
            sem_destroy(&mWake);
            mStarted = false;
        }

        // JACK's thread, once per period: copies and one sem_post per chunk.
        void Callback(const float *const *aIn, float *const *aOut) {
            size_t slot = mFrames % mSize;
            for (int ch = 0; ch < mNumIn; ++ch)
                std::memcpy(&mIn[ch * mSize + slot], aIn[ch], mPeriod * sizeof(float));
            int64_t chunk = static_cast<int64_t>(mFrames / mChunk) - 2;
            bool ready = chunk >= 0 && mOutChunk[(chunk + 2) % kSlots].load(std::memory_order_acquire) == chunk;
            for (int ch = 0; ch < mNumOut; ++ch) {
                if (ready)
                    std::memcpy(aOut[ch], &mOut[ch * mSize + slot], mPeriod * sizeof(float));
                else
                    std::memset(aOut[ch], 0, mPeriod * sizeof(float));
            }
            if (!ready && chunk >= 0) mLate.fetch_add(1, std::memory_order_relaxed);
            mFrames += mPeriod;
            if (mFrames % mChunk == 0) {
                mPosted.store(static_cast<int64_t>(mFrames / mChunk), std::memory_order_release);
                sem_post(&mWake);
            }
        }

        int Chunk() const { return mChunk; }
        bool RealTime() const { return mRealTime; }
        int64_t Late() const { return mLate.load(std::memory_order_relaxed); }
        int64_t Skipped() const { return mSkipped.load(std::memory_order_relaxed); }

    private:
        static constexpr int kSlots = 4;

        static void *Main(void *aSelf) {
            static_cast<Ring *>(aSelf)->Loop();
            return nullptr;
        }

        void Loop() {
            const float *in[kMaxChannels];
            float *out[kMaxChannels];
            while (true) {
                sem_wait(&mWake);
                if (!mRun.load()) return;
                int64_t posted = mPosted.load(std::memory_order_acquire);
                // More than a chunk behind: the older ones could not be played
                // in time anyway, and their ring slots are being refilled.
                if (posted - mNext > 2) {
                    mSkipped.fetch_add(posted - 1 - mNext, std::memory_order_relaxed);
                    mNext = posted - 1;
                }
                while (mNext < posted) {
                    int64_t n = mNext++;
                    size_t inPos = static_cast<size_t>(n % kSlots) * mChunk;
                    size_t outPos = static_cast<size_t>((n + 2) % kSlots) * mChunk;
                    for (int ch = 0; ch < mNumIn; ++ch) in[ch] = &mIn[ch * mSize + inPos];
                    for (int ch = 0; ch < mNumOut; ++ch) out[ch] = &mOut[ch * mSize + outPos];
                    mCompute(in, out, mChunk);
                    mOutChunk[(n + 2) % kSlots].store(n, std::memory_order_release);
                }
            }
        }

        int mNumIn = 0, mNumOut = 0, mPeriod = 0, mChunk = 0;
        size_t mSize = 0;
        // Planar: channel ch at ch * mSize.
        std::vector<float> mIn, mOut;
        // Slot (n + 2) % kSlots holds chunk n's output.
        std::atomic<int64_t> mOutChunk[kSlots];
        uint64_t mFrames = 0;
        std::atomic<int64_t> mPosted{0};
        int64_t mNext = 0;
        std::atomic<int64_t> mLate{0}, mSkipped{0};
        std::atomic<bool> mRun{false};
        Compute mCompute;
        sem_t mWake;
        pthread_t mThread{};
        bool mStarted = false, mRealTime = false;
    };

    // -z pieces of a chunk or a period.
    void RunBlocks(const float *const *aIn, float *const *aOut, int aFrames) {
        int step = mArgs.block > 0 ? mArgs.block : aFrames;
        if (step >= aFrames) {
            mProcess(aIn, aOut, aFrames);
            return;
        }
        const float *in[kMaxChannels];
        float *out[kMaxChannels];
        for (int done = 0; done < aFrames; done += step) {
            int frames = std::min(step, aFrames - done);
            for (size_t ch = 0; ch < mInPorts.size(); ++ch) in[ch] = aIn[ch] + done;
            for (size_t ch = 0; ch < mOutPorts.size(); ++ch) out[ch] = aOut[ch] + done;
            mProcess(in, out, frames);
        }
    }

    // Chooses the way for JACK's period now; starts the own thread if needed.
    void Configure() {
        int period = mPeriod.load();
        int z = mArgs.buffer;
        std::unique_ptr<Ring> ring;
        if (z > period) {
            if (z % period || (mArgs.block > 0 && z % mArgs.block)) {
                std::fprintf(stderr,
                             "%s: -Z %d is not a multiple of JACK's period (%d) and -z (%d): no own buffer\n",
                             mName.c_str(), z, period, mArgs.block);
            } else {
                // Below the RT kernel's interrupt threads (50: the card's DMA), as
                // Nebulae's other engines: above them a heavy program holds the card up.
                int priority = std::min(jack_client_real_time_priority(mClient), 50);
                ring = std::make_unique<Ring>();
                auto compute = [this](const float *const *aIn, float *const *aOut, int aFrames) {
                    RunBlocks(aIn, aOut, aFrames);
                };
                if (ring->Start(static_cast<int>(mInPorts.size()), static_cast<int>(mOutPorts.size()), period, z,
                                priority > 1 ? priority - 1 : 0, compute)) {
                    std::fprintf(stderr, "%s: own buffer of %d frames (%d JACK periods), %.1f ms more latency, %s\n",
                                 mName.c_str(), z, z / period, 2000.0 * z / jack_get_sample_rate(mClient),
                                 ring->RealTime() ? "real time thread" : "normal thread");
                } else {
                    std::fprintf(stderr, "%s: no thread for the own buffer: in JACK's callback\n", mName.c_str());
                    ring.reset();
                }
            }
        }
        mReportedLate = mReportedSkipped = 0;
        mRing = std::move(ring);
        mActive.store(mRing.get(), std::memory_order_release);
        mReady.store(true, std::memory_order_release);
    }

    // "/neb/prog/ready" (OSC, int 1) to Nebulae's nebio listener on
    // 127.0.0.1:3011, as Pd's control patch sends /neb/pd/ready.
    static void SendReady() {
        static const char kMsg[] = "/neb/prog/ready\0,i\0\0\0\0\0\1";
        int sock = socket(AF_INET, SOCK_DGRAM, 0);
        if (sock < 0) return;
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(3011);
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sendto(sock, kMsg, sizeof kMsg - 1, 0, reinterpret_cast<sockaddr *>(&to), sizeof to);
        close(sock);
    }

    // The callback no longer uses the ring when this returns.
    void StopRing() {
        mReady.store(false, std::memory_order_release);
        mActive.store(nullptr, std::memory_order_release);
        // A callback that read the old pointer is finished after two more.
        uint64_t start = mCycles.load();
        for (int i = 0; i < 100 && mCycles.load() < start + 2; ++i) usleep(1000);
        mRing.reset();
    }

    static int OnProcess(jack_nframes_t aFrames, void *aSelf) {
        auto *self = static_cast<JackBuffer *>(aSelf);
        const float *in[kMaxChannels];
        float *out[kMaxChannels];
        for (size_t ch = 0; ch < self->mInPorts.size(); ++ch)
            in[ch] = static_cast<const float *>(jack_port_get_buffer(self->mInPorts[ch], aFrames));
        for (size_t ch = 0; ch < self->mOutPorts.size(); ++ch)
            out[ch] = static_cast<float *>(jack_port_get_buffer(self->mOutPorts[ch], aFrames));
        Ring *ring = self->mActive.load(std::memory_order_acquire);
        if (!self->mReady.load(std::memory_order_acquire) || static_cast<int>(aFrames) != self->mPeriod.load()) {
            for (size_t ch = 0; ch < self->mOutPorts.size(); ++ch) std::memset(out[ch], 0, aFrames * sizeof(float));
        } else if (ring) {
            ring->Callback(in, out);
            self->mRan.store(true, std::memory_order_release);
        } else {
            self->RunBlocks(in, out, static_cast<int>(aFrames));
            self->mRan.store(true, std::memory_order_release);
        }
        self->mCycles.fetch_add(1, std::memory_order_release);
        return 0;
    }

    // Poll() starts again for the new period; silence until then.
    static int OnBufferSize(jack_nframes_t aFrames, void *aSelf) {
        auto *self = static_cast<JackBuffer *>(aSelf);
        if (static_cast<int>(aFrames) == self->mPeriod.load()) return 0;
        self->mReady.store(false, std::memory_order_release);
        self->mPeriod.store(static_cast<int>(aFrames));
        self->mChanged.store(true);
        return 0;
    }

    jack_client_t *mClient = nullptr;
    std::vector<jack_port_t *> mInPorts, mOutPorts;
    BufferArgs mArgs;
    Process mProcess;
    std::string mName;
    std::unique_ptr<Ring> mRing;
    std::atomic<Ring *> mActive{nullptr};
    std::atomic<bool> mReady{false}, mChanged{false};
    std::atomic<int> mPeriod{0};
    std::atomic<uint64_t> mCycles{0};
    // A JACK cycle ran the program (or filled its ring): it is set up and runs.
    std::atomic<bool> mRan{false};
    bool mSentReady = false;
    int64_t mReportedLate = 0, mReportedSkipped = 0;
    std::chrono::steady_clock::time_point mReportedAt{};
};

}  // namespace neb

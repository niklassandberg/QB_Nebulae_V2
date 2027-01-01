// A program's audio: through JACK (its own buffer: neb_jack_buffer.h) or
// straight on the card (--alsa <device>), as Nebulae starts it.
//
//   neb::Audio audio;
//   if (!audio.Open(argc, argv, "audrey", 1, 2, process)) return 1;  // first in main
//   while (!quit && audio.Running()) { usleep(100000); audio.Poll(); }
//   audio.Close();
//
// Open() takes its own arguments out of argv (argc shrinks): -z, -Z, and on the
// card --alsa <device> and -r <rate>. process(in, out, frames) runs in one
// audio thread at a time: JACK's, the own buffer's, or the card's. On the card
// a period is -Z frames (else -z, else 128), the card's buffer three of them;
// the thread runs real time at 49, below a real-time kernel's interrupt
// threads, as Nebulae's other engines. Both ways tell Nebulae once that the
// program runs (/neb/prog/ready).
#pragma once

#include <alsa/asoundlib.h>
#include <jack/jack.h>

#include "neb_jack_buffer.h"

namespace neb {

class Audio {
public:
    using Process = JackBuffer::Process;
    // Once the sample rate is known, before the first audio (a buffer of its size).
    using Prepare = std::function<void(int aRate)>;

    ~Audio() { Close(); }

    bool Open(int &aArgc, char **aArgv, const char *aName, int aIns, int aOuts, Process aProcess,
              Prepare aPrepare = nullptr) {
        mName = aName;
        mProcess = std::move(aProcess);
        mPrepare = std::move(aPrepare);
        mIns = aIns;
        mOuts = aOuts;
        mArgs = TakeBufferArgs(aArgc, aArgv);
        TakeCardArgs(aArgc, aArgv);
        if (aIns > static_cast<int>(kMaxChannels) || aOuts > static_cast<int>(kMaxChannels))
            return false;
        return mDevice.empty() ? OpenJack() : OpenCard();
    }

    // Not real time: the main loop's, as JackBuffer::Poll().
    void Poll() {
        if (mClient) {
            mJack.Poll();
            return;
        }
        if (!mSentReady && mRan.load(std::memory_order_acquire)) {
            mSentReady = true;
            SendReady();
        }
        if (mXruns.load() != mReportedXruns) {
            mReportedXruns = mXruns.load();
            std::fprintf(stderr, "%s: card xruns: %lld in total\n", mName.c_str(),
                         static_cast<long long>(mReportedXruns));
        }
    }

    // Before Open(): JACK's ports left unconnected (a program's --no-connect).
    void SetConnect(bool aOn) { mConnect = aOn; }

    // False once JACK went (its shutdown) or the card stopped.
    bool Running() const { return mRunning.load(); }
    int SampleRate() const { return mRate; }
    int Period() const { return mPeriod; }

    void Close() {
        if (mClient) {
            jack_client_close(mClient);
            mClient = nullptr;
        }
        if (mThreadStarted) {
            mRun.store(false);
            pthread_join(mThread, nullptr);
            mThreadStarted = false;
        }
        for (snd_pcm_t **pcm : {&mCapture, &mPlayback}) {
            if (*pcm) snd_pcm_close(*pcm);
            *pcm = nullptr;
        }
        mRunning.store(false);
    }

private:
    static constexpr size_t kMaxChannels = 8;
    static constexpr int kPeriods = 3;
    static constexpr int kCardPriority = 49;

    // --alsa <device> and -r <rate>, as TakeBufferArgs.
    void TakeCardArgs(int &aArgc, char **aArgv) {
        int kept = 1;
        for (int i = 1; i < aArgc; ++i) {
            bool device = !std::strcmp(aArgv[i], "--alsa"), rate = !std::strcmp(aArgv[i], "-r");
            if ((device || rate) && i + 1 < aArgc) {
                if (device)
                    mDevice = aArgv[++i];
                else
                    mRate = std::atoi(aArgv[++i]);
            } else {
                aArgv[kept++] = aArgv[i];
            }
        }
        aArgc = kept;
        aArgv[kept] = nullptr;
    }

    bool OpenJack() {
        // jackd runs, but may not take clients yet.
        for (int i = 0; i < 100 && !mClient; ++i) {
            mClient = jack_client_open(mName.c_str(), JackNoStartServer, nullptr);
            if (!mClient) usleep(100000);
        }
        if (!mClient) {
            std::fprintf(stderr, "%s: cannot connect to jackd\n", mName.c_str());
            return false;
        }
        std::vector<jack_port_t *> ins, outs;
        for (int c = 0; c < mIns; ++c)
            ins.push_back(jack_port_register(mClient, ("in_" + std::to_string(c + 1)).c_str(),
                                             JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0));
        for (int c = 0; c < mOuts; ++c)
            outs.push_back(jack_port_register(mClient, ("out_" + std::to_string(c + 1)).c_str(),
                                              JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0));
        for (jack_port_t *p : ins)
            if (!p) return Fail("cannot register its JACK ports");
        for (jack_port_t *p : outs)
            if (!p) return Fail("cannot register its JACK ports");
        mRate = static_cast<int>(jack_get_sample_rate(mClient));
        mPeriod = static_cast<int>(jack_get_buffer_size(mClient));
        if (mPrepare) mPrepare(mRate);
        mJack.Attach(mClient, ins, outs, mArgs, mProcess, mName);
        jack_on_shutdown(mClient, &Audio::OnShutdown, this);
        if (jack_activate(mClient) != 0) return Fail("cannot activate its JACK client");
        mRunning.store(true);
        if (!mConnect) return true;
        // The card's inputs and outputs; a mono one gets the first, a mono
        // output plays on both.
        for (int c = 0; c < mIns; ++c)
            jack_connect(mClient, ("system:capture_" + std::to_string(c + 1)).c_str(),
                         jack_port_name(ins[c]));
        for (int c = 0; c < std::max(mOuts, 2); ++c)
            jack_connect(mClient, jack_port_name(outs[c % mOuts]),
                         ("system:playback_" + std::to_string(c + 1)).c_str());
        return true;
    }

    bool Fail(const char *aWhat) {
        std::fprintf(stderr, "%s: %s\n", mName.c_str(), aWhat);
        Close();
        return false;
    }

    // ---- the card ---------------------------------------------------------

    bool OpenPcm(snd_pcm_t **aPcm, snd_pcm_stream_t aStream, unsigned aWant, unsigned &aChannels) {
        const char *what = aStream == SND_PCM_STREAM_PLAYBACK ? "playback" : "capture";
        int err = snd_pcm_open(aPcm, mDevice.c_str(), aStream, 0);
        if (err < 0) {
            std::fprintf(stderr, "%s: cannot open %s for %s: %s\n", mName.c_str(), mDevice.c_str(),
                         what, snd_strerror(err));
            return false;
        }
        snd_pcm_hw_params_t *hw;
        snd_pcm_hw_params_alloca(&hw);
        snd_pcm_hw_params_any(*aPcm, hw);
        snd_pcm_hw_params_set_access(*aPcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
        if (snd_pcm_hw_params_set_format(*aPcm, hw, SND_PCM_FORMAT_S32_LE) == 0)
            mFormat = SND_PCM_FORMAT_S32_LE;
        else if (snd_pcm_hw_params_set_format(*aPcm, hw, SND_PCM_FORMAT_S16_LE) == 0)
            mFormat = SND_PCM_FORMAT_S16_LE;
        else
            return CardFail(what, "no S32 or S16 format");
        // The card's own channels (2 on the Nebulae): more than the program
        // uses are left silent, a mono program's output plays on both.
        aChannels = std::max(aWant, 2u);
        snd_pcm_hw_params_set_channels_near(*aPcm, hw, &aChannels);
        unsigned rate = static_cast<unsigned>(mRate);
        snd_pcm_hw_params_set_rate_near(*aPcm, hw, &rate, nullptr);
        snd_pcm_uframes_t period = static_cast<snd_pcm_uframes_t>(mPeriod);
        snd_pcm_hw_params_set_period_size_near(*aPcm, hw, &period, nullptr);
        unsigned periods = kPeriods;
        snd_pcm_hw_params_set_periods_near(*aPcm, hw, &periods, nullptr);
        if ((err = snd_pcm_hw_params(*aPcm, hw)) < 0) return CardFail(what, snd_strerror(err));
        if (rate != static_cast<unsigned>(mRate) ||
            period != static_cast<snd_pcm_uframes_t>(mPeriod) || periods != kPeriods) {
            std::fprintf(stderr, "%s: %s: the card wants %u Hz, %lu x %u, not %d Hz, %d x %d\n",
                         mName.c_str(), what, rate, static_cast<unsigned long>(period), periods,
                         mRate, mPeriod, kPeriods);
            return false;
        }
        snd_pcm_sw_params_t *sw;
        snd_pcm_sw_params_alloca(&sw);
        snd_pcm_sw_params_current(*aPcm, sw);
        snd_pcm_sw_params_set_avail_min(*aPcm, sw, period);
        // Playback starts with its buffer full (Prefill()), capture with it (linked).
        snd_pcm_sw_params_set_start_threshold(
            *aPcm, sw, aStream == SND_PCM_STREAM_PLAYBACK ? period * kPeriods : 0x7fffffff);
        snd_pcm_sw_params(*aPcm, sw);
        return true;
    }

    bool CardFail(const char *aWhat, const char *aWhy) {
        std::fprintf(stderr, "%s: %s: %s\n", mName.c_str(), aWhat, aWhy);
        return false;
    }

    bool OpenCard() {
        if (mRate <= 0) mRate = 48000;
        mPeriod = mArgs.buffer > 0 ? mArgs.buffer : (mArgs.block > 0 ? mArgs.block : 128);
        if (!OpenPcm(&mPlayback, SND_PCM_STREAM_PLAYBACK, static_cast<unsigned>(mOuts),
                     mOutChannels) ||
            (mIns > 0 && !OpenPcm(&mCapture, SND_PCM_STREAM_CAPTURE, static_cast<unsigned>(mIns),
                                  mInChannels))) {
            Close();
            return false;
        }
        if (mCapture && snd_pcm_link(mCapture, mPlayback) < 0)
            std::fprintf(stderr, "%s: capture and playback not linked: they may drift apart\n",
                         mName.c_str());
        int bytes = snd_pcm_format_physical_width(mFormat) / 8;
        mInRaw.assign(static_cast<size_t>(mPeriod) * mInChannels * bytes, 0);
        mOutRaw.assign(static_cast<size_t>(mPeriod) * mOutChannels * bytes, 0);
        mInData.assign(static_cast<size_t>(mPeriod) * kMaxChannels, 0.f);
        mOutData.assign(static_cast<size_t>(mPeriod) * kMaxChannels, 0.f);
        snd_pcm_prepare(mPlayback);
        if (mCapture) snd_pcm_prepare(mCapture);
        if (mPrepare) mPrepare(mRate);
        mRun.store(true);
        mRunning.store(true);
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        sched_param param{};
        param.sched_priority = kCardPriority;
        pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
        pthread_attr_setschedparam(&attr, &param);
        int err = pthread_create(&mThread, &attr, &Audio::CardMain, this);
        bool realTime = err == 0;
        // No permission for real time: a normal thread still works.
        if (err) {
            pthread_attr_setinheritsched(&attr, PTHREAD_INHERIT_SCHED);
            err = pthread_create(&mThread, &attr, &Audio::CardMain, this);
        }
        pthread_attr_destroy(&attr);
        if (err) return Fail("cannot start its audio thread");
        mThreadStarted = true;
        std::fprintf(stderr, "%s: on the card %s, %d Hz, period %d x %d (%.1f ms out), %s thread\n",
                     mName.c_str(), mDevice.c_str(), mRate, mPeriod, kPeriods,
                     1000.0 * mPeriod * kPeriods / mRate, realTime ? "real time" : "normal");
        return true;
    }

    void Prefill() {
        std::fill(mOutRaw.begin(), mOutRaw.end(), 0);
        for (int i = 0; i < kPeriods; ++i)
            snd_pcm_writei(mPlayback, mOutRaw.data(), static_cast<snd_pcm_uframes_t>(mPeriod));
    }

    bool Recover() {
        mXruns.fetch_add(1);
        snd_pcm_drop(mPlayback);
        if (mCapture) snd_pcm_drop(mCapture);
        if (snd_pcm_prepare(mPlayback) < 0 || (mCapture && snd_pcm_prepare(mCapture) < 0))
            return false;
        Prefill();
        return true;
    }

    static void *CardMain(void *aSelf) {
        static_cast<Audio *>(aSelf)->CardLoop();
        return nullptr;
    }

    void CardLoop() {
        const float *in[kMaxChannels];
        float *out[kMaxChannels];
        for (size_t c = 0; c < kMaxChannels; ++c) {
            in[c] = &mInData[c * static_cast<size_t>(mPeriod)];
            out[c] = &mOutData[c * static_cast<size_t>(mPeriod)];
        }
        auto frames = static_cast<snd_pcm_uframes_t>(mPeriod);
        Prefill();
        while (mRun.load()) {
            if (mCapture) {
                if (snd_pcm_readi(mCapture, mInRaw.data(), frames) !=
                    static_cast<snd_pcm_sframes_t>(frames)) {
                    if (!Recover()) break;
                    continue;
                }
                Deinterleave();
            }
            RunBlocks(in, out);
            mRan.store(true, std::memory_order_release);
            Interleave();
            // Without capture writei blocks until a period is free: the clock.
            if (snd_pcm_writei(mPlayback, mOutRaw.data(), frames) !=
                    static_cast<snd_pcm_sframes_t>(frames) &&
                !Recover())
                break;
        }
        mRunning.store(false);
    }

    // -z pieces of a period, as JackBuffer's.
    void RunBlocks(const float *const *aIn, float *const *aOut) {
        int step = mArgs.block > 0 && mArgs.block < mPeriod ? mArgs.block : mPeriod;
        const float *in[kMaxChannels];
        float *out[kMaxChannels];
        for (int done = 0; done < mPeriod; done += step) {
            int frames = std::min(step, mPeriod - done);
            for (int c = 0; c < mIns; ++c) in[c] = aIn[c] + done;
            for (int c = 0; c < mOuts; ++c) out[c] = aOut[c] + done;
            mProcess(in, out, frames);
        }
    }

    void Deinterleave() {
        int n = mPeriod;
        if (mFormat == SND_PCM_FORMAT_S32_LE) {
            const auto *s = reinterpret_cast<const int32_t *>(mInRaw.data());
            for (int i = 0; i < n; ++i)
                for (unsigned c = 0; c < mInChannels; ++c, ++s)
                    if (c < kMaxChannels)
                        mInData[c * n + i] = static_cast<float>(*s * (1.0 / 2147483648.0));
        } else {
            const auto *s = reinterpret_cast<const int16_t *>(mInRaw.data());
            for (int i = 0; i < n; ++i)
                for (unsigned c = 0; c < mInChannels; ++c, ++s)
                    if (c < kMaxChannels)
                        mInData[c * n + i] = static_cast<float>(*s * (1.0 / 32768.0));
        }
    }

    void Interleave() {
        int n = mPeriod;
        auto sample = [&](unsigned aC, int aI) {
            // A mono program plays on every channel of the card.
            float v = mOutData[(aC % static_cast<unsigned>(mOuts)) * n + aI];
            return std::max(-1.0f, std::min(1.0f, v));
        };
        if (mFormat == SND_PCM_FORMAT_S32_LE) {
            auto *d = reinterpret_cast<int32_t *>(mOutRaw.data());
            for (int i = 0; i < n; ++i)
                for (unsigned c = 0; c < mOutChannels; ++c)
                    *d++ = static_cast<int32_t>(sample(c, i) * 2147483647.0);
        } else {
            auto *d = reinterpret_cast<int16_t *>(mOutRaw.data());
            for (int i = 0; i < n; ++i)
                for (unsigned c = 0; c < mOutChannels; ++c)
                    *d++ = static_cast<int16_t>(sample(c, i) * 32767.0f);
        }
    }

    // "/neb/prog/ready" (OSC, int 1) to Nebulae's nebio listener, as JackBuffer's.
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

    static void OnShutdown(void *aSelf) { static_cast<Audio *>(aSelf)->mRunning.store(false); }

    std::string mName, mDevice;
    Process mProcess;
    Prepare mPrepare;
    int mIns = 0, mOuts = 0, mRate = 0, mPeriod = 0;
    BufferArgs mArgs;
    // JACK
    jack_client_t *mClient = nullptr;
    JackBuffer mJack;
    // The card
    snd_pcm_t *mPlayback = nullptr, *mCapture = nullptr;
    snd_pcm_format_t mFormat = SND_PCM_FORMAT_S32_LE;
    unsigned mInChannels = 0, mOutChannels = 0;
    std::vector<char> mInRaw, mOutRaw;
    // Planar: channel c at c * mPeriod.
    std::vector<float> mInData, mOutData;
    pthread_t mThread{};
    bool mThreadStarted = false, mSentReady = false, mConnect = true;
    std::atomic<bool> mRun{false}, mRunning{false}, mRan{false};
    std::atomic<int64_t> mXruns{0};
    int64_t mReportedXruns = 0;
};

}  // namespace neb

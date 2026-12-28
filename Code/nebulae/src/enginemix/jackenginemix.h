// The Pi's EngineMix: a JACK client "enginemix" in Nebulae's process. The
// engines connect to the card (system:playback_1/2) as without it; a thread
// moves each such connection to the engine's input here as soon as JACK
// reports it, by the client's name. JACK runs enginemix after the engines in
// the same period: no latency added.
#pragma once

#include <jack/jack.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#include "enginemix/enginemix.h"
#include "enginemix/gainramp.h"
#include "util/classlogger.h"

namespace neb {

class JackEngineMix : public EngineMix {
public:
    ~JackEngineMix() override { Close(); }

    bool Open() override;
    void Close() override;
    bool IsOpen() const override { return mClient && !mGone.load(); }
    void Starting(MixSlot aSlot) override { mStarting = static_cast<int>(aSlot); }
    void Fade(MixSlot aSlot, float aGain, float aSeconds) override;
    void FadeAtSound(MixSlot aSlot, float aGain, float aSeconds) override;
    bool Sounded(MixSlot aSlot) const override { return mRamps[static_cast<int>(aSlot)].Sounded(); }

private:
    static int OnProcess(jack_nframes_t aFrames, void *aSelf);
    static void OnConnect(jack_port_id_t, jack_port_id_t, int aConnect, void *aSelf);
    static void OnShutdown(void *aSelf);
    void Wake();
    void MoverLoop();
    // Every connection to the card that is not enginemix's comes here.
    void Gather();
    // csound, SuperCollider, Pure Data; else the engine that started last.
    MixSlot SlotOf(const std::string &aClient) const;

    jack_client_t *mClient = nullptr;
    std::array<std::array<jack_port_t *, 2>, kMixSlots> mIn{};
    std::array<jack_port_t *, 2> mOut{};
    std::array<GainRamp, kMixSlots> mRamps;
    std::atomic<bool> mGone{false};
    std::atomic<int> mStarting{static_cast<int>(MixSlot::kPrograms)};

    std::thread mMover;
    std::mutex mMutex;
    std::condition_variable mWakeUp;
    bool mPending = false, mStopping = false;
    Logger mLog{"EngineMix"};
};

}  // namespace neb

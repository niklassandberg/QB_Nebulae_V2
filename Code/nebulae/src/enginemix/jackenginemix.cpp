#include "enginemix/jackenginemix.h"

#include <cstring>
#include <vector>

namespace neb {

namespace {

const char *const kClient = "enginemix";
const char *const kSlotNames[kMixSlots] = {"csound", "sc", "pd", "programs"};
const char *const kCard[2] = {"system:playback_1", "system:playback_2"};

std::vector<std::string> Connections(jack_client_t *aClient, jack_port_t *aPort) {
    std::vector<std::string> out;
    const char **names = jack_port_get_all_connections(aClient, aPort);
    if (!names) return out;
    for (const char **n = names; *n; ++n) out.emplace_back(*n);
    jack_free(names);
    return out;
}

}  // namespace

MixSlot JackEngineMix::SlotOf(const std::string &aClient) const {
    if (aClient == "csound") return MixSlot::kCsound;
    if (aClient == "SuperCollider") return MixSlot::kSc;
    if (aClient.compare(0, 9, "Pure Data") == 0 || aClient.compare(0, 9, "pure_data") == 0)
        return MixSlot::kPd;
    return static_cast<MixSlot>(mStarting.load());
}

bool JackEngineMix::Open() {
    if (IsOpen()) return true;
    Close();
    jack_status_t status;
    mClient = jack_client_open(kClient, JackOptions(JackNoStartServer | JackUseExactName),
                               &status);
    if (!mClient) {
        NLOG(mLog, ERROR, "Could not open the JACK client %s (status 0x%x)", kClient,
             static_cast<unsigned>(status));
        return false;
    }
    mGone = false;
    for (int s = 0; s < kMixSlots; ++s) {
        for (int ch = 0; ch < 2; ++ch) {
            std::string name = std::string(kSlotNames[s]) + "_" + std::to_string(ch + 1);
            mIn[s][ch] = jack_port_register(mClient, name.c_str(), JACK_DEFAULT_AUDIO_TYPE,
                                            JackPortIsInput, 0);
        }
        mRamps[s].Set(0.0f, 0);
    }
    for (int ch = 0; ch < 2; ++ch)
        mOut[ch] = jack_port_register(mClient, ("out_" + std::to_string(ch + 1)).c_str(),
                                      JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    jack_set_process_callback(mClient, OnProcess, this);
    jack_set_port_connect_callback(mClient, OnConnect, this);
    jack_on_shutdown(mClient, OnShutdown, this);
    if (jack_activate(mClient) != 0) {
        NLOG(mLog, ERROR, "Could not activate the JACK client %s", kClient);
        jack_client_close(mClient);
        mClient = nullptr;
        return false;
    }
    for (int ch = 0; ch < 2; ++ch) jack_connect(mClient, jack_port_name(mOut[ch]), kCard[ch]);
    mStopping = false;
    mMover = std::thread(&JackEngineMix::MoverLoop, this);
    Wake();
    NLOG(mLog, INFO, "%s on JACK", kClient);
    return true;
}

void JackEngineMix::Close() {
    if (!mClient) return;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mStopping = true;
    }
    mWakeUp.notify_one();
    if (mMover.joinable()) mMover.join();
    if (!mGone) {
        std::vector<std::string> back[2];
        for (auto &slot : mIn)
            for (int ch = 0; ch < 2; ++ch)
                for (auto &port : Connections(mClient, slot[ch])) back[ch].push_back(port);
        jack_deactivate(mClient);
        for (int ch = 0; ch < 2; ++ch)
            for (auto &port : back[ch]) jack_connect(mClient, port.c_str(), kCard[ch]);
    }
    jack_client_close(mClient);
    mClient = nullptr;
    NLOG(mLog, INFO, "%s closed: the engines play to the card", kClient);
}

void JackEngineMix::Fade(MixSlot aSlot, float aGain, float aSeconds) {
    if (!IsOpen()) return;
    int frames = static_cast<int>(aSeconds * jack_get_sample_rate(mClient));
    mRamps[static_cast<int>(aSlot)].Set(aGain, frames);
}

void JackEngineMix::FadeAtSound(MixSlot aSlot, float aGain, float aSeconds) {
    if (!IsOpen()) return;
    int frames = static_cast<int>(aSeconds * jack_get_sample_rate(mClient));
    // -60 dB: an engine's first sound, not its noise floor.
    mRamps[static_cast<int>(aSlot)].SetAtSound(aGain, frames, 0.001f);
}

int JackEngineMix::OnProcess(jack_nframes_t aFrames, void *aSelf) {
    auto &self = *static_cast<JackEngineMix *>(aSelf);
    auto *outL = static_cast<float *>(jack_port_get_buffer(self.mOut[0], aFrames));
    auto *outR = static_cast<float *>(jack_port_get_buffer(self.mOut[1], aFrames));
    std::memset(outL, 0, aFrames * sizeof(float));
    std::memset(outR, 0, aFrames * sizeof(float));
    for (int s = 0; s < kMixSlots; ++s) {
        auto *inL = static_cast<const float *>(jack_port_get_buffer(self.mIn[s][0], aFrames));
        auto *inR = static_cast<const float *>(jack_port_get_buffer(self.mIn[s][1], aFrames));
        self.mRamps[s].Mix(inL, inR, outL, outR, static_cast<int>(aFrames));
    }
    return 0;
}

// JACK's notification thread may not call the server: the mover does.
void JackEngineMix::OnConnect(jack_port_id_t, jack_port_id_t, int aConnect, void *aSelf) {
    if (aConnect) static_cast<JackEngineMix *>(aSelf)->Wake();
}

void JackEngineMix::OnShutdown(void *aSelf) {
    auto &self = *static_cast<JackEngineMix *>(aSelf);
    self.mGone = true;
    self.Wake();
}

void JackEngineMix::Wake() {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mPending = true;
    }
    mWakeUp.notify_one();
}

void JackEngineMix::MoverLoop() {
    std::unique_lock<std::mutex> lock(mMutex);
    while (true) {
        mWakeUp.wait(lock, [this] { return mPending || mStopping; });
        if (mStopping) return;
        mPending = false;
        if (mGone) {
            NLOG(mLog, WARNING, "JACK went: %s is gone", kClient);
            return;
        }
        lock.unlock();
        Gather();
        lock.lock();
    }
}

void JackEngineMix::Gather() {
    std::string own = std::string(kClient) + ":";
    for (int ch = 0; ch < 2; ++ch) {
        jack_port_t *card = jack_port_by_name(mClient, kCard[ch]);
        if (!card) continue;
        for (auto &port : Connections(mClient, card)) {
            if (port.compare(0, own.size(), own) == 0) continue;
            MixSlot slot = SlotOf(port.substr(0, port.find(':')));
            jack_disconnect(mClient, port.c_str(), kCard[ch]);
            jack_connect(mClient, port.c_str(), jack_port_name(mIn[static_cast<int>(slot)][ch]));
            NLOG(mLog, DEBUG, "%s -> %s", port.c_str(), kSlotNames[static_cast<int>(slot)]);
        }
    }
    // A known engine whose outputs lead nowhere: the mix it played into went
    // without closing (Nebulae killed or restarted while sclang kept scsynth).
    static const struct {
        const char *pattern;
        MixSlot slot;
    } kEngines[] = {{"^SuperCollider:", MixSlot::kSc},
                    {"^csound:", MixSlot::kCsound},
                    {"^(pure_data|Pure Data)[^:]*:", MixSlot::kPd}};
    for (auto &engine : kEngines) {
        const char **ports =
            jack_get_ports(mClient, engine.pattern, JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput);
        if (!ports) continue;
        for (int ch = 0; ch < 2 && ports[ch]; ++ch) {
            jack_port_t *port = jack_port_by_name(mClient, ports[ch]);
            if (!port || jack_port_connected(port) > 0) continue;
            int slot = static_cast<int>(engine.slot);
            jack_connect(mClient, ports[ch], jack_port_name(mIn[slot][ch]));
            NLOG(mLog, INFO, "%s had no connection -> %s", ports[ch], kSlotNames[slot]);
        }
        jack_free(ports);
    }
}

}  // namespace neb

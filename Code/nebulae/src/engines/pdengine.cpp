#include "engines/pdengine.h"

#include "controls/controlhandlerPD.h"

namespace neb {

std::unique_ptr<EncoderControlHandler> PdEngine::MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                             const std::string &aInstr,
                                                             const std::string &aBank,
                                                             const std::string &aName,
                                                             const NebConfig &aConfig) {
    return std::make_unique<PDControlHandler>(nullptr, aFiles, aBlock, aInstr, aBank,
                                              OscPort(aName, aConfig, kPdPort),
                                              mHost.MakeHandlerEnv());
}

// Older patches take their controls as "/<name>"; Nebulae's own messages and
// the raw encoders go under "/pd".
std::vector<nebio::TargetSpec> PdTargets(int aPort) {
    return {{"pd", aPort, nebio::TargetForm::kPath, "", "/pd", kNebMessages, {}}};
}

std::vector<nebio::TargetSpec> PdEngine::Targets(const std::string &aName,
                                                 const NebConfig &aConfig) const {
    return PdTargets(OscPort(aName, aConfig, kPdPort));
}

bool PdEngine::Start(EncoderControlHandler &aHandler, const std::string &aName,
                     const std::string &aPath, const NebConfig &aConfig,
                     const JackSettings &aJack, const AudioDevice &aAudio, const OnIdle &aOnIdle) {
    // A new process: silent until it runs.
    if (aOnIdle) aOnIdle();
    if (!aHandler.mRefused.empty()) return true;
    AddTargets(aName, aConfig);
    WatchReady();
    StartProcess(mHost.PdCommand(aPath, AudioFlags(aName, aConfig, aJack, aAudio)), aHandler.mOscPort, aName);
    // The OSC port is bound while the patch still loads: ready is the control
    // patch's /neb/pd/ready, at Pd's first DSP tick.
    WaitForReady(aName, kReadyTimeout, true);
    return true;
}

// On the card: Pd's buffer is all its latency, the nebconfig's -audiobuf, else
// as much as its JACK settings would give (blocksize x -n). Pd takes the first
// card. Through JACK: Pd's own buffer (-audiobuf), or its callback.
std::vector<std::string> PdEngine::AudioFlags(const std::string &aName, const NebConfig &aConfig,
                                              const JackSettings &aJack, const AudioDevice &aAudio) {
    if (aAudio.api == "alsa") {
        auto [period, periods, rate] = aJack;
        int ms = aConfig.PdAudioBuf().value_or(0);
        if (ms <= 0) ms = static_cast<int>((1000LL * period * periods + rate - 1) / rate);
        return {"-alsa", "-r", std::to_string(rate), "-audiobuf", std::to_string(std::max(ms, kMinAlsaMs))};
    }
    std::vector<std::string> flags;
    if (aAudio.api == "jack") flags.push_back("-jack");
    int audioBuf = mOptions.PdAudioBuf(aName, aConfig, aJack);
    if (audioBuf > 0)
        flags.insert(flags.end(), {"-audiobuf", std::to_string(audioBuf)});
    else
        flags.push_back("-callback");
    return flags;
}

}  // namespace neb

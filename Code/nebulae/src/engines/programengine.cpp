#include "engines/programengine.h"

#include <filesystem>

#include "controls/controlhandlerProg.h"

namespace neb {

namespace fs = std::filesystem;

namespace {

bool EndsWith(const std::string &aS, const std::string &aEnd) {
    return aS.size() >= aEnd.size() && aS.compare(aS.size() - aEnd.size(), aEnd.size(), aEnd) == 0;
}

}  // namespace

std::unique_ptr<EncoderControlHandler> ProgramEngine::MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                                  const std::string &aInstr,
                                                                  const std::string &aBank,
                                                                  const std::string &aName,
                                                                  const NebConfig &aConfig) {
    return std::make_unique<ProgControlHandler>(nullptr, aFiles, aBlock, aInstr, aBank,
                                                OscPort(aName, aConfig, kProgPort),
                                                mHost.MakeHandlerEnv());
}

bool ProgramEngine::HasAlsa(const NebConfig &aConfig) const {
    auto v = aConfig.Value("alsa");
    return v && Strip(*v) == "on";
}

// Controls as "/<name>", its own messages and raw encoders under its name.
std::vector<nebio::TargetSpec> ProgramTargets(const std::string &aName, int aPort) {
    return {{aName, aPort, nebio::TargetForm::kPath, "", OscPrefix(aName), kNebMessages, {}}};
}

std::vector<nebio::TargetSpec> ProgramEngine::Targets(const std::string &aName,
                                                      const NebConfig &aConfig) const {
    return ProgramTargets(aName, OscPort(aName, aConfig, kProgPort));
}

bool ProgramEngine::Start(EncoderControlHandler &aHandler, const std::string &aName,
                          const std::string &aPath, const NebConfig &aConfig,
                          const JackSettings &aJack, const AudioDevice &aAudio, const OnIdle &aOnIdle) {
    // A new process: silent until it runs.
    if (aOnIdle) aOnIdle();
    if (!aHandler.mRefused.empty()) return true;
    auto program = aConfig.Run();
    if (!program) {
        NLOG(mLog, ERROR, "%s has no run entry: nothing started", aPath.c_str());
        return true;
    }
    std::vector<std::string> cmd = {*program, "--port", std::to_string(aHandler.mOscPort)};
    // -z/-Z only when the .prog has them: a program that does not know
    // them is started as before. On the card -Z is its period: else as long
    // as its JACK period.
    bool card = aAudio.api == "alsa";
    if (aConfig.Value("-z") || aConfig.Value("-Z") || card) {
        EngineBuffer buffer = mOptions.Buffer(aName, aConfig, std::get<0>(aJack));
        if (card && buffer.buffer == 0) buffer.buffer = std::get<0>(aJack);
        if (aConfig.Value("-z")) cmd.insert(cmd.end(), {"-z", std::to_string(buffer.blockSize)});
        if (buffer.buffer > 0) cmd.insert(cmd.end(), {"-Z", std::to_string(buffer.buffer)});
    }
    if (card) cmd.insert(cmd.end(), {"--alsa", aAudio.card, "-r", std::to_string(std::get<2>(aJack))});
    cmd.push_back(aPath);
    std::error_code ec;
    if (EndsWith(*program, ".sh")) {
        cmd.insert(cmd.begin(), "sh");
    } else if (EndsWith(*program, ".py")) {
        cmd.insert(cmd.begin(), "python3");
    } else if (fs::is_regular_file(*program, ec) && (fs::status(*program, ec).permissions() &
                                                     fs::perms::owner_exec) == fs::perms::none) {
        fs::permissions(*program,
                        fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                            fs::perms::others_read | fs::perms::others_exec,
                        ec);
    }
    AddTargets(aName, aConfig);
    WatchReady();
    StartProcess(cmd, aHandler.mOscPort, aName);
    // Programs with neb_jack_buffer.h send /neb/prog/ready at their first JACK
    // cycle; one without it is ready at its port, after this wait.
    WaitForReady(aName, kReadyTimeout, false);
    return true;
}

}  // namespace neb

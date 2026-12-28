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

void ProgramEngine::Start(EncoderControlHandler &aHandler, const std::string &aName,
                          const std::string &aPath, const NebConfig &aConfig,
                          const JackSettings &aJack, const OnIdle &aOnIdle) {
    // A new process: silent until it runs.
    if (aOnIdle) aOnIdle();
    if (!aHandler.mRefused.empty()) return;
    auto program = aConfig.Run();
    if (!program) {
        NLOG(mLog, ERROR, "%s has no run entry: nothing started", aPath.c_str());
        return;
    }
    std::vector<std::string> cmd = {*program, "--port", std::to_string(aHandler.mOscPort)};
    // -z/-Z only when the .prog has them: a program that does not know
    // them is started as before.
    if (aConfig.Value("-z") || aConfig.Value("-Z")) {
        EngineBuffer buffer = mOptions.Buffer(aName, aConfig, std::get<0>(aJack));
        if (aConfig.Value("-z")) cmd.insert(cmd.end(), {"-z", std::to_string(buffer.blockSize)});
        if (buffer.buffer > 0) cmd.insert(cmd.end(), {"-Z", std::to_string(buffer.buffer)});
    }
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
    StartProcess(cmd, aHandler.mOscPort, aName);
}

}  // namespace neb

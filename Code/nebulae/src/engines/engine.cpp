#include "engines/engine.h"

#include <algorithm>

#include "host/nebio.h"

namespace neb {

std::string Joined(const std::vector<std::string> &aWords) {
    std::string out;
    for (auto &w : aWords) out += (out.empty() ? "" : " ") + w;
    return out;
}

bool Engine::Prepare(const std::string &, const NebConfig &aConfig, ConfigBlock &aBlock, std::string &aError) {
    aBlock = aConfig.AsConfigBlock();
    auto period = aConfig.OutputPeriod(&aError);
    if (!period) return false;
    aBlock["output_period"] = {NumText(*period)};
    return true;
}

int Engine::OscPort(const std::string &aName, const NebConfig &aConfig, int aDefault) const {
    std::string error;
    auto port = aConfig.OscPort(aDefault, &error);
    if (port) return *port;
    NLOG(mLog, ERROR, "%s: %s", aName.c_str(), error.c_str());
    return aDefault;
}

void Engine::AddTargets(const std::string &aName, const NebConfig &aConfig) {
    for (auto &spec : Targets(aName, aConfig)) {
        if (!nebio::TargetAdd(spec.name, spec.port, spec.form, spec.prefix, spec.ownPrefix))
            continue;
        for (auto &[control, bus] : spec.buses) nebio::TargetBus(spec.name, control, bus);
        if (std::find(mTargets.begin(), mTargets.end(), spec.name) == mTargets.end())
            mTargets.push_back(spec.name);
    }
}

void Engine::DropTargets() {
    for (auto &target : mTargets) nebio::TargetRemove(target);
    mTargets.clear();
}

void Engine::StartProcess(const std::vector<std::string> &aCommand, int aPort,
                          const std::string &aName) {
    NLOG(mLog, INFO, "Starting %s", Joined(aCommand).c_str());
    if (!mHost.StartProcess(aCommand)) {
        NLOG(mLog, ERROR, "Could not start %s", aCommand.front().c_str());
        return;
    }
    WaitForPort(aPort, aName);
}

void Engine::WaitForReady(const std::string &aInstr, double aTimeout, bool aRequired) {
    double start = TheClock().Time();
    while (!Ready()) {
        if (!Alive()) return;
        if (TheClock().Time() - start > aTimeout) {
            if (aRequired)
                NLOG(mLog, WARNING, "%s: %s not ready within %.0f s", aInstr.c_str(), Name().c_str(), aTimeout);
            else
                NLOG(mLog, INFO, "%s: no /neb/%s/ready within %.0f s: ready at its port", aInstr.c_str(),
                     Name().c_str(), aTimeout);
            return;
        }
        TheClock().Sleep(0.01);
    }
    NLOG(mLog, INFO, "%s ready after %.2f s", aInstr.c_str(), TheClock().Time() - start);
}

// Until Pd or the program listens on its OSC port: what is sent before is
// lost (UDP), what comes after waits in the socket until it is read.
void Engine::WaitForPort(int aPort, const std::string &aWhat, double aTimeout) {
    double start = TheClock().Time();
    while (TheClock().Time() - start < aTimeout) {
        if (!mHost.ProcessRunning()) {
            NLOG(mLog, ERROR, "%s exited during startup", aWhat.c_str());
            return;
        }
        if (mHost.UdpPortBusy(aPort)) {
            NLOG(mLog, INFO, "%s listening after %.2f s", aWhat.c_str(), TheClock().Time() - start);
            return;
        }
        TheClock().Sleep(0.02);
    }
    NLOG(mLog, WARNING, "%s not listening on port %d after %.1f s", aWhat.c_str(), aPort, aTimeout);
}

}  // namespace neb

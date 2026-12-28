#include "engines/engine.h"

#include "host/nebio.h"

namespace neb {

std::string Joined(const std::vector<std::string> &aWords) {
    std::string out;
    for (auto &w : aWords) out += (out.empty() ? "" : " ") + w;
    return out;
}

int Engine::OscPort(const std::string &aName, const NebConfig &aConfig, int aDefault) const {
    std::string error;
    auto port = aConfig.OscPort(aDefault, &error);
    if (port) return *port;
    NLOG(mLog, ERROR, "%s: %s", aName.c_str(), error.c_str());
    return aDefault;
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

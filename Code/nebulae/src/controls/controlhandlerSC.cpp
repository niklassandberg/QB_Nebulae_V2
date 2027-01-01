#include "controls/controlhandlerSC.h"

#include <cstdio>
#include <fstream>
#include <sstream>

#include "host/nebio.h"

namespace neb {

SCControlHandler::SCControlHandler(Csound *aCsound, int aNumberFiles, const ConfigBlock *aConfigData,
                                   std::string aInstr, std::string aBank, HandlerEnv aEnv)
    : EncoderControlHandler(aCsound, aNumberFiles, aConfigData, std::move(aInstr), std::move(aBank), kSclangPort, std::move(aEnv)) {}

void SCControlHandler::CloseSockets() {
    CloseScSynthProcess();
    EncoderControlHandler::CloseSockets();
}

void SCControlHandler::SendPath(const std::string &aPath, double aValue) {
    if (aPath.compare(0, kScsynthPrefix.size(), kScsynthPrefix) == 0) {
        std::string_view name = std::string_view(aPath).substr(kScsynthPrefix.size());
        for (auto &[busName, bus] : mScsynthBuses)
            if (busName == name) {
                nebio::OscSendIntFloat(kScsynthPort, "/c_set", bus, aValue);
                return;
            }
    } else {
        nebio::OscSend(aPath, aValue);
    }
}

std::optional<std::string> SCControlHandler::EnginePath(const std::string &aAddress) const {
    std::string target, name;
    if (!SplitAddress(aAddress, target, name)) return std::nullopt;
    if (target == "scsynth") return kScsynthPrefix + name;
    if (target == "sclang") return kSclangPrefix + name;
    return std::nullopt;
}

void SCControlHandler::SetConfig(const NebConfig &aConfig, const std::string &aPagesPath) {
    EncoderControlHandler::SetConfig(aConfig, aPagesPath);
    mScsynthBuses = aConfig.ScsynthBuses();
    mScRoutes = aConfig.ScRoutes();
}



void SCControlHandler::SynthIsUpStatus() {
    int retries = 0;
    NLOG(mLog, INFO, "Waiting for sclang's /neb/sc/ready...");
    if (mOnIdle) {
        // Short waits, so /neb/sc/idle is taken within 20 ms; the pings stay
        // every 0.5 s.
        for (int i = 1; !nebio::WaitReady(kScEngine, 0.02); ++i) {
            if (mOnIdle && nebio::Idle(kScEngine)) {
                NLOG(mLog, INFO, "sclang is idle: the old patch is gone");
                Idle();
            }
            if (i % 25 != 0) continue;
            if (nebio::OscIsOpen()) SendEngine("hasbeenloaded");
            if (++retries > 50) {
                NLOG(mLog, ERROR, "sclang not ready after 50 pings, giving up!");
                Idle();
                return;
            }
        }
        NLOG(mLog, INFO, "sclang is ready");
        // No /neb/sc/idle (nothing loaded before, or an older NebInterface).
        Idle();
        return;
    }
    while (!nebio::WaitReady(kScEngine, 0.5)) {
        NLOG(mLog, INFO, "sclang not ready yet, pinging SC...");
        if (nebio::OscIsOpen()) SendEngine("hasbeenloaded");
        ++retries;
        if (retries > 50) {
            NLOG(mLog, ERROR, "sclang not ready after 50 pings, giving up!");
            return;
        }
    }
    NLOG(mLog, INFO, "sclang is ready");
}

// A row's local address (second field) ends in the port; a row with fewer
// fields ends the table.
bool UdpTableHasPort(const std::string &aTable, const std::string &aPort) {
    std::ifstream f(aTable);
    if (!f) return false;
    std::string line;
    if (!std::getline(f, line)) return false;  // header
    while (std::getline(f, line)) {
        std::istringstream fields(line);
        std::string first, local;
        if (!(fields >> first >> local)) return false;
        if (local.size() >= aPort.size() && local.compare(local.size() - aPort.size(), aPort.size(), aPort) == 0)
            return true;
    }
    return false;
}

bool SCControlHandler::WaitForSclangPort(double aTimeout) {
    NLOG(mLog, INFO, "wait until sclang listens on port %d", kSclangPort);
    char port[16];
    std::snprintf(port, sizeof port, ":%04X", kSclangPort);
    double start = TheClock().Time();
    while (TheClock().Time() - start < aTimeout) {
        for (auto &table : mUdpTables)
            if (UdpTableHasPort(table, port)) return true;
        TheClock().Sleep(0.1);
    }
    NLOG(mLog, WARNING, "sclang does not listen on %d after %.0f s, loading anyway", kSclangPort, aTimeout);
    return false;
}

void SCControlHandler::LoadScSynth(const std::string &aPatch) {
    OpenEngine();
    nebio::EngineStartListener();
    nebio::ReadyWatch(kScEngine);
    WaitForSclangPort();
    if (!mRefused.empty()) {
        SendEngine("free");
        Idle();
        return;
    }
    // The routes ride along with the load ("scsynth:<name>=<bus> ...
    // sclang:<name> ..."), so sclang has them before the patch runs.
    nebio::OscSendStrings(kSclangPort, "/sclang/loadScFile", {aPatch, mScRoutes});
    SynthIsUpStatus();
}

void SCControlHandler::Idle() {
    if (!mOnIdle) return;
    std::function<void()> onIdle = std::move(mOnIdle);
    mOnIdle = nullptr;
    onIdle();
}

void SCControlHandler::CloseScSynthProcess() {
    SendEngine("quit");
}


}  // namespace neb

#include "controlhandlerSC.h"

#include <cstdio>
#include <fstream>
#include <sstream>

#include "nebio.h"

namespace neb {

SCControlHandler::SCControlHandler(Csound *aCsound, int aNumberFiles, const ConfigBlock *aConfigData,
                                   std::string aInstr, std::string aBank, HandlerEnv aEnv)
    : EncoderControlHandler(aCsound, aNumberFiles, aConfigData, std::move(aInstr), std::move(aBank), 0, std::move(aEnv)) {}

void SCControlHandler::CloseSockets() {
    CloseScSynthProcess();
    EncoderControlHandler::CloseSockets();
}

void SCControlHandler::SendPath(const std::string &aPath, double aValue) {
    if (aPath.compare(0, kScsynthPrefix.size(), kScsynthPrefix) == 0) {
        std::string_view name = std::string_view(aPath).substr(kScsynthPrefix.size());
        for (auto &[busName, bus] : mScsynthBuses)
            if (busName == name) {
                nebio::ScsynthSet(bus, aValue);
                return;
            }
    } else {
        nebio::ScSendPathFloat(aPath, aValue);
        auto it = mDefaultBuses.find(std::string_view(aPath).substr(1));
        if (it != mDefaultBuses.end()) nebio::ScsynthSet(it->second, aValue);
    }
}

void SCControlHandler::SetConfig(const NebConfig &aConfig, const std::string &aPagesPath) {
    EncoderControlHandler::SetConfig(aConfig, aPagesPath);
    mScsynthBuses = aConfig.ScsynthBuses(mDefaultNames);
    mScRoutes = aConfig.ScRoutes(mDefaultNames);
    mDefaultBuses.clear();
    for (auto &name : mDefaultNames)
        for (auto &[busName, bus] : mScsynthBuses)
            if (busName == name) mDefaultBuses[name] = bus;
}

void SCControlHandler::OpenEngine() { nebio::ScOpen(); }

void SCControlHandler::CloseEngine() { nebio::ScClose(); }

void SCControlHandler::SynthIsUpStatus() {
    int retries = 0;
    NLOG(mLog, INFO, "Waiting for synth handshake...");
    while (!nebio::ScWaitSynthUp(0.5)) {
        NLOG(mLog, INFO, "synth is not up yet, pinging SC...");
        if (nebio::ScIsOpen()) nebio::ScSend("hasbeenloaded");
        ++retries;
        if (retries > 50) {
            NLOG(mLog, ERROR, "Synth did not respond after 50 pings, giving up!");
            return;
        }
    }
    NLOG(mLog, INFO, "Synth is up!");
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
    nebio::ScOpen();
    nebio::EngineStartListener();
    nebio::ScSetSynthDown();
    WaitForSclangPort();
    if (!mRefused.empty()) {
        nebio::ScSend("free");
        return;
    }
    nebio::ScLoad(aPatch, mScRoutes);
    SynthIsUpStatus();
}

void SCControlHandler::CloseScSynthProcess() {
    nebio::ScSend("quit");
}


}  // namespace neb

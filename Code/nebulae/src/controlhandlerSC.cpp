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
        for (auto &[bus_name, bus] : scsynthBuses)
            if (bus_name == name) {
                nebio::scsynth_set(bus, aValue);
                return;
            }
    } else {
        nebio::sc_send_path_float(aPath, aValue);
        auto it = defaultBuses.find(std::string_view(aPath).substr(1));
        if (it != defaultBuses.end()) nebio::scsynth_set(it->second, aValue);
    }
}

void SCControlHandler::SetConfig(const NebConfig &aConfig, const std::string &aPagesPath) {
    EncoderControlHandler::SetConfig(aConfig, aPagesPath);
    scsynthBuses = aConfig.ScsynthBuses(defaultNames);
    scRoutes = aConfig.ScRoutes(defaultNames);
    defaultBuses.clear();
    for (auto &name : defaultNames)
        for (auto &[bus_name, bus] : scsynthBuses)
            if (bus_name == name) defaultBuses[name] = bus;
}

void SCControlHandler::OpenEngine() { nebio::sc_open(); }

void SCControlHandler::CloseEngine() { nebio::sc_close(); }

void SCControlHandler::SynthIsUpStatus() {
    try {
        int retries = 0;
        NLOG(mLog, INFO, "Waiting for synth handshake...");
        while (!nebio::sc_wait_synth_up(0.5)) {
            NLOG(mLog, INFO, "synth is not up yet, pinging SC...");
            if (nebio::sc_is_open()) nebio::sc_send("hasbeenloaded");
            ++retries;
            if (retries > 50) {
                NLOG(mLog, ERROR, "Synth did not respond after 50 pings, giving up!");
                return;
            }
        }
        NLOG(mLog, INFO, "Synth is up!");
    } catch (const std::exception &e) {
        NLOG(mLog, ERROR, "Error in synthIsUpStatus(): %s", e.what());
    }
}

// A row's local address (second field) ends in the port; a row with fewer
// fields ends the table, as Python's IndexError leaves its loop.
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
    double start = TheClock().time();
    while (TheClock().time() - start < aTimeout) {
        for (auto &table : udpTables)
            if (UdpTableHasPort(table, port)) return true;
        TheClock().sleep(0.1);
    }
    NLOG(mLog, WARNING, "sclang does not listen on %d after %.0f s, loading anyway", kSclangPort, aTimeout);
    return false;
}

void SCControlHandler::LoadScSynth(const std::string &aPatch) {
    nebio::sc_open();
    nebio::engine_start_listener();
    nebio::sc_set_synth_down();
    WaitForSclangPort();
    if (!refused.empty()) {
        nebio::sc_send("free");
        return;
    }
    nebio::sc_load(aPatch, scRoutes);
    SynthIsUpStatus();
}

void SCControlHandler::CloseScSynthProcess() {
    try {
        nebio::sc_send("quit");
    } catch (const std::exception &e) {
        NLOG(mLog, ERROR, "Error in closeScSynthProcess(): %s", e.what());
    }
}


}  // namespace neb

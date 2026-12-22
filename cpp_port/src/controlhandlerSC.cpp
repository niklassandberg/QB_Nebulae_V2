#include "controlhandlerSC.h"

#include <cstdio>
#include <fstream>
#include <sstream>

#include "nebio.h"

namespace neb {

SCControlHandler::SCControlHandler(Csound *csound, const Value &numberFiles, const OrderedDict *configData,
                                   std::string instr, std::string bank, HandlerEnv env)
    : EncoderControlHandler(csound, numberFiles, configData, std::move(instr), std::move(bank), std::move(env)) {}

void SCControlHandler::closeSockets() {
    closeScSynthProcess();
    EncoderControlHandler::closeSockets();
    nebio::sc_close();
}

void SCControlHandler::sendPath(const std::string &path, double value) {
    if (path.compare(0, SCSYNTH_PREFIX.size(), SCSYNTH_PREFIX) == 0) {
        std::string name = path.substr(SCSYNTH_PREFIX.size());
        for (auto &[bus_name, bus] : scsynth_buses)
            if (bus_name == name) {
                nebio::scsynth_set(bus, value);
                return;
            }
    } else {
        nebio::sc_send_path_float(path, value);
        auto it = default_buses.find(path.substr(1));
        if (it != default_buses.end()) nebio::scsynth_set(it->second, value);
    }
}

void SCControlHandler::setConfig(const NebConfig &config, const std::string &pages_path) {
    EncoderControlHandler::setConfig(config, pages_path);
    scsynth_buses = config.scsynthBuses(default_names);
    sc_routes = config.scRoutes(default_names);
    default_buses.clear();
    for (auto &name : default_names)
        for (auto &[bus_name, bus] : scsynth_buses)
            if (bus_name == name) default_buses[name] = bus;
}

void SCControlHandler::enterNormalMode() {
    nebio::sc_open();
    EncoderControlHandler::enterNormalMode();
}

void SCControlHandler::synthIsUpStatus() {
    try {
        int retries = 0;
        NLOG(log_, INFO, "Waiting for synth handshake...");
        while (!nebio::sc_wait_synth_up(0.5)) {
            NLOG(log_, INFO, "synth is not up yet, pinging SC...");
            if (nebio::sc_is_open()) nebio::sc_send("hasbeenloaded");
            ++retries;
            if (retries > 50) {
                NLOG(log_, ERROR, "Synth did not respond after 50 pings, giving up!");
                return;
            }
        }
        NLOG(log_, INFO, "Synth is up!");
    } catch (const std::exception &e) {
        NLOG(log_, ERROR, "Error in synthIsUpStatus(): %s", e.what());
    }
}

namespace {

// A row's local address (second field) ends in the port; a row with fewer
// fields ends the table, as Python's IndexError leaves its loop.
bool tableHasPort(const std::string &table, const std::string &port) {
    std::ifstream f(table);
    if (!f) return false;
    std::string line;
    if (!std::getline(f, line)) return false;  // header
    while (std::getline(f, line)) {
        std::istringstream fields(line);
        std::string first, local;
        if (!(fields >> first >> local)) return false;
        if (local.size() >= port.size() && local.compare(local.size() - port.size(), port.size(), port) == 0)
            return true;
    }
    return false;
}

}  // namespace

bool SCControlHandler::waitForSclangPort(double timeout) {
    NLOG(log_, INFO, "wait until sclang listens on port %d", SCLANG_PORT);
    char port[16];
    std::snprintf(port, sizeof port, ":%04X", SCLANG_PORT);
    double start = clock().time();
    while (clock().time() - start < timeout) {
        for (auto &table : udpTables)
            if (tableHasPort(table, port)) return true;
        clock().sleep(0.1);
    }
    NLOG(log_, WARNING, "sclang does not listen on %d after %.0f s, loading anyway", SCLANG_PORT, timeout);
    return false;
}

void SCControlHandler::loadScSynth(const Value &patch) {
    nebio::sc_open();
    nebio::engine_start_listener();
    nebio::sc_set_synth_down();
    waitForSclangPort();
    if (!refused.empty()) {
        nebio::sc_send("free");
        return;
    }
    nebio::sc_load(pyStr(patch), sc_routes);
    synthIsUpStatus();
}

void SCControlHandler::closeScSynthProcess() {
    try {
        nebio::sc_send("quit");
    } catch (const std::exception &e) {
        NLOG(log_, ERROR, "Error in closeScSynthProcess(): %s", e.what());
    }
}


}  // namespace neb

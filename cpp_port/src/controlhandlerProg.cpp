#include "controlhandlerProg.h"

#include "nebio.h"

namespace neb {

ProgControlHandler::ProgControlHandler(Csound *csound, const Value &numberFiles, const OrderedDict *configData,
                                       std::string instr, std::string bank, int oscPort_, HandlerEnv env)
    : EncoderControlHandler(csound, numberFiles, configData, std::move(instr), std::move(bank), std::move(env)),
      oscPort(oscPort_) {}

void ProgControlHandler::closeSockets() {
    saveInstrument();
    EncoderControlHandler::closeSockets();
    nebio::osc_close();
}

void ProgControlHandler::saveInstrument() {
    EncoderControlHandler::saveInstrument();
    nebio::osc_send("/neb/save", 1);
}

void ProgControlHandler::sendPath(const std::string &path, double value) { nebio::osc_send(path, value); }

void ProgControlHandler::enterProgramsMode() {
    nebio::osc_open(oscPort);
    enterEngineMode("programs");
}

}  // namespace neb

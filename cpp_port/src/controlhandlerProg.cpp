#include "controlhandlerProg.h"

#include "nebio.h"

namespace neb {

ProgControlHandler::ProgControlHandler(Csound *csound, const Value &numberFiles, const OrderedDict *configData,
                                       std::string instr, std::string bank, int oscPort_, HandlerEnv env)
    : EncoderControlHandler(csound, numberFiles, configData, std::move(instr), std::move(bank), std::move(env)),
      oscPort(oscPort_) {}

void ProgControlHandler::closeSockets() {
    EncoderControlHandler::closeSockets();
    nebio::osc_close();
}

void ProgControlHandler::sendPath(const std::string &path, double value) { nebio::osc_send(path, value); }

void ProgControlHandler::enterNormalMode() {
    nebio::osc_open(oscPort);
    EncoderControlHandler::enterNormalMode();
}

}  // namespace neb

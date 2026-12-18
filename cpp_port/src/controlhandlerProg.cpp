#include "controlhandlerProg.h"

#include "nebio.h"

namespace neb {

ProgControlHandler::ProgControlHandler(Csound *csound, const Value &numberFiles, const OrderedDict *configData,
                                       std::string instr, std::string bank, int oscPort_,
                                       const std::vector<OscBinding> &oscBindings, HandlerEnv env)
    : EncoderControlHandler(csound, numberFiles, configData, std::move(instr), std::move(bank), std::move(env)),
      oscPort(oscPort_) {
    setBindings(oscBindings);
}

void ProgControlHandler::setConfig(const NebConfig &config, const std::string &pages_path) {
    EncoderControlHandler::setConfig(config, pages_path);
    setSpeedLeds(config);
}

void ProgControlHandler::closeSockets() {
    saveInstrument();
    EncoderControlHandler::closeSockets();
    nebio::osc_close();
}

void ProgControlHandler::saveInstrument() {
    EncoderControlHandler::saveInstrument();
    nebio::osc_send("/neb/save", 1);
}

void ProgControlHandler::sendControl(const std::string &name, const Value &value) {
    sendBound(name, value, true);
}

void ProgControlHandler::sendPath(const std::string &path, double value) { nebio::osc_send(path, value); }

void ProgControlHandler::enterProgramsMode() {
    prev_control_mode = control_mode;
    if (control_mode == "secondary controls") resistSecondarySettings();
    for (auto *chn : channels) chn->muteCSound(true);
    nebio::osc_open(oscPort);
    control_mode = "programs";
    saveInstrument();
}

void ProgControlHandler::sendProgMessages(const std::vector<ControlChannel *> &chans) {
    for (auto *chn : chans)
        if (sendsControl(chn->name)) sendBound(chn->name, chn->getValue());
    sendPages();
}

void ProgControlHandler::updateAll() {
    countUpdateAll();
    shiftReg_.update();
    handleSourceHold();

    if (control_mode == "secondary controls") {
        std::vector<ControlChannel *> all(channels);
        all.insert(all.end(), altchannels.begin(), altchannels.end());
        for (auto *chn : all) chn->update();
        sendProgMessages(all);
        setInputLevel(getAltValue("speed_alt"));
    } else if (control_mode == "instr selector") {
        updateInstrSelector();
    } else {
        updateCvAssign();
        updateHolds();
        for (auto *chn : channels) {
            if (chn->name != "sourcegate") chn->setIgnoreHID(buttonBlocked(chn->name));
            chn->update();
        }
        sendProgMessages(channels);
    }
}

}  // namespace neb

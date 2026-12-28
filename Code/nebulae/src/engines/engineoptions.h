// The engine settings of an instrument's nebconfig, checked: JACK's
// (period, periods, rate), an own buffer's -z/-Z, Pd's -audiobuf. A value
// that is not possible is logged and replaced.
#pragma once

#include <string>

#include "util/classlogger.h"
#include "config/nebconfig.h"
#include "host/nebulaehost.h"

namespace neb {

// "jack@<period>-<periods>-<rate>.service"
std::string JackUnit(const JackSettings &aSettings);

class EngineOptions {
public:
    EngineOptions(NebulaeHost &aHost, Logger &aLog) : mHost(aHost), mLog(aLog) {}

    // The rate snapped to one the card runs.
    JackSettings Jack(const std::string &aInstr, const NebConfig &aConfig) const;
    // -z and -Z (scsynth, a program), checked against JACK's period.
    EngineBuffer Buffer(const std::string &aInstr, const NebConfig &aConfig, int aPeriod) const;
    // -audiobuf in ms, checked against JACK's period; 0: -callback.
    int PdAudioBuf(const std::string &aInstr, const NebConfig &aConfig,
                   const JackSettings &aJack) const;

private:
    NebulaeHost &mHost;
    Logger &mLog;
};

}  // namespace neb

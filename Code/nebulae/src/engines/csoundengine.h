// Csound's audio for the Csound bank (Csound runs in Nebulae itself): on the
// card (ALSA) with JACK stopped, or through JACK (config csound_jack or live
// mode), each with the instrument's -b and -B.
#pragma once

#include <string>
#include <vector>

#include "config/bootinstr.h"
#include "engines/engineoptions.h"
#include "host/nebulaehost.h"
#include "util/classlogger.h"

namespace neb {

class CsoundEngine {
public:
    CsoundEngine(NebulaeHost &aHost, Logger &aLog, const EngineOptions &aOptions,
                 BootInstr &aBootInstr)
        : mHost(aHost), mLog(aLog), mOptions(aOptions), mBootInstr(aBootInstr) {}

    // Csound opens the card itself (JACK has gone, LeaveJack()); no early
    // jackd at the next boot either.
    std::vector<std::string> CardOptions(const ConfigBlock &aBlock);
    // JACK as the instrument wants it started first; aBank/aInstr: the boot instrument.
    std::vector<std::string> JackOptions(const std::string &aBank, const std::string &aInstr,
                                         const NebConfig &aConfig, const ConfigBlock &aBlock);
    // Before Csound takes the card.
    void LeaveJack();

private:
    NebulaeHost &mHost;
    Logger &mLog;
    const EngineOptions &mOptions;
    BootInstr &mBootInstr;
};

}  // namespace neb

#include "config/bootinstr.h"

#include "util/textfile.h"

namespace neb {

BootInstr::BootInstr(NebulaeHost &aHost, Logger &aLog)
    : mHost(aHost), mLog(aLog), mPath(aHost.BootInstrPath()) {}

// The jack and sc lines let startup.sh start jackd and startup.scd scsynth early.
void BootInstr::Write(const std::string &aBank, const std::string &aInstr,
                      std::optional<JackSettings> aJack, std::optional<EngineBuffer> aSc,
                      std::optional<std::string> aCard) {
    std::string text = "bank," + aBank + "\n" + "instr," + aInstr + "\n";
    if (aJack)
        text += "jack," + std::to_string(std::get<0>(*aJack)) + "-" +
                std::to_string(std::get<1>(*aJack)) + "-" + std::to_string(std::get<2>(*aJack)) +
                "\n";
    if (aSc)
        text += "sc," + std::to_string(aSc->blockSize) + "-" + std::to_string(aSc->buffer) +
                (aSc->rate ? "-" + std::to_string(aSc->rate) : "") + "\n";
    if (aCard) text += "card," + *aCard + "\n";
    if (textfile::Read(mPath) == text) return;
    std::string error;
    if (!mHost.WriteSystemFile(mPath, text, error))
        NLOG(mLog, ERROR, "Could not write config file: %s", error.c_str());
}

}  // namespace neb

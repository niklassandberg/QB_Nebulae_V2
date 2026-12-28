#include "config/bootinstr.h"

#include <sstream>

#include "util/textfile.h"

namespace neb {

BootInstr::BootInstr(NebulaeHost &aHost, Logger &aLog)
    : mHost(aHost), mLog(aLog), mPath(aHost.BootInstrPath()) {}

// The jack and sc lines let startup.sh start jackd and startup.scd scsynth early.
void BootInstr::Write(const std::string &aBank, const std::string &aInstr,
                      std::optional<JackSettings> aJack, std::optional<EngineBuffer> aSc) {
    std::string text = "bank," + aBank + "\n" + "instr," + aInstr + "\n";
    if (aJack)
        text += "jack," + std::to_string(std::get<0>(*aJack)) + "-" +
                std::to_string(std::get<1>(*aJack)) + "-" + std::to_string(std::get<2>(*aJack)) +
                "\n";
    if (aSc)
        text += "sc," + std::to_string(aSc->blockSize) + "-" + std::to_string(aSc->buffer) + "\n";
    if (textfile::Read(mPath) == text) return;
    std::string error;
    if (!mHost.WriteSystemFile(mPath, text, error))
        NLOG(mLog, ERROR, "Could not write config file: %s", error.c_str());
}

// The boot instrument stays (also when Nebulae falls back to the factory one).
void BootInstr::DropJack() {
    auto read = textfile::Read(mPath);
    if (!read) return;
    const std::string &text = *read;
    std::string kept, line;
    std::istringstream lines(text);
    while (std::getline(lines, line))
        if (line.compare(0, 5, "jack,") != 0) kept += line + "\n";
    if (kept == text) return;
    std::string error;
    if (!mHost.WriteSystemFile(mPath, kept, error))
        NLOG(mLog, ERROR, "Could not write config file: %s", error.c_str());
}

}  // namespace neb

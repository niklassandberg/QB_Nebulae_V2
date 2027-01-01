// bootinstr.txt: the instrument Nebulae starts at the next boot, and the JACK
// and scsynth settings startup.sh and startup.scd start early with; card: the
// instrument plays on the card itself (no JACK), scsynth too (startup.scd).
#pragma once

#include <optional>
#include <string>

#include "host/nebulaehost.h"
#include "util/classlogger.h"

namespace neb {

class BootInstr {
public:
    BootInstr(NebulaeHost &aHost, Logger &aLog);

    const std::string &Path() const { return mPath; }
    // Written only when it changes.
    void Write(const std::string &aBank, const std::string &aInstr,
               std::optional<JackSettings> aJack = std::nullopt,
               std::optional<EngineBuffer> aSc = std::nullopt,
               std::optional<std::string> aCard = std::nullopt);

private:
    NebulaeHost &mHost;
    Logger &mLog;
    std::string mPath;
};

}  // namespace neb

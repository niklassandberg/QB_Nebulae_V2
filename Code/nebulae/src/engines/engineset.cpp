#include "engines/engineset.h"

#include "engines/csoundengine.h"
#include "engines/pdengine.h"
#include "engines/programengine.h"
#include "engines/scengine.h"

namespace neb {

EngineSet::EngineSet(NebulaeHost &aHost, Logger &aLog, const EngineOptions &aOptions, Conductor &aConductor) {
    mEngines["instr"] = std::make_unique<CsoundEngine>(aHost, aLog, aOptions, aConductor);
    mEngines["supercollider"] = std::make_unique<ScEngine>(aHost, aLog, aOptions);
    mEngines["puredata"] = std::make_unique<PdEngine>(aHost, aLog, aOptions);
    mEngines["programs"] = std::make_unique<ProgramEngine>(aHost, aLog, aOptions);
}

Engine *EngineSet::For(const std::string &aBank) const {
    auto it = mEngines.find(aBank);
    return it == mEngines.end() ? nullptr : it->second.get();
}

void EngineSet::Shutdown() {
    for (auto &[bank, engine] : mEngines) engine->Shutdown();
}

}  // namespace neb

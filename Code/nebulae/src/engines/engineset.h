// The engines of the banks, one each.
#pragma once

#include <map>
#include <memory>
#include <string>

#include "engines/conductor.h"
#include "engines/engine.h"

namespace neb {

class EngineSet {
public:
    EngineSet(NebulaeHost &aHost, Logger &aLog, const EngineOptions &aOptions, Conductor &aConductor);

    // nullptr: no such bank.
    Engine *For(const std::string &aBank) const;
    // At the end: what is left of every engine (an idle Csound instance).
    void Shutdown();

private:
    std::map<std::string, std::unique_ptr<Engine>> mEngines;
};

}  // namespace neb

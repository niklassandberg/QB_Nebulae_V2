// The engines of the banks that run in their own process, one each.
#pragma once

#include <map>
#include <memory>
#include <string>

#include "engines/engine.h"

namespace neb {

class EngineSet {
public:
    EngineSet(NebulaeHost &aHost, Logger &aLog, const EngineOptions &aOptions);

    // nullptr: no such bank (Csound's runs in Nebulae).
    Engine *For(const std::string &aBank) const;

private:
    std::map<std::string, std::unique_ptr<Engine>> mEngines;
};

}  // namespace neb

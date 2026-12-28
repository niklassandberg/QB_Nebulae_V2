// An engine of the banks that run in their own process (SuperCollider, Pd,
// programs): makes the bank's handler and starts the engine for an
// instrument. What every bank does the same stays in Nebulae::StartEngine;
// Csound runs in Nebulae itself (CsoundEngine).
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "util/classlogger.h"
#include "controls/controlhandlerEncoders.h"
#include "engines/engineoptions.h"
#include "config/nebconfig.h"
#include "host/nebulaehost.h"

namespace neb {

std::string Joined(const std::vector<std::string> &aWords);

using OnIdle = std::function<void()>;

class Engine {
public:
    Engine(NebulaeHost &aHost, Logger &aLog, const EngineOptions &aOptions)
        : mHost(aHost), mLog(aLog), mOptions(aOptions) {}
    virtual ~Engine() = default;

    // The handler of aInstr (aName's file); it keeps aBlock, which must outlive it.
    virtual std::unique_ptr<EncoderControlHandler> MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                               const std::string &aInstr,
                                                               const std::string &aBank,
                                                               const std::string &aName,
                                                               const NebConfig &aConfig) = 0;
    // The engine of an instrument whose handler is set up. aOnIdle (may be
    // empty) is called once, as soon as the engine is silent: no old
    // instrument left, the new one not sounding yet (the mix starts to listen).
    virtual void Start(EncoderControlHandler &aHandler, const std::string &aName,
                       const std::string &aPath, const NebConfig &aConfig,
                       const JackSettings &aJack, const OnIdle &aOnIdle) = 0;
    // Its input of the engines' mix (live_keep_engines).
    virtual MixSlot Slot() const = 0;
    // The running process of the instrument.
    virtual void Stop() { mHost.StopProcess(); }

protected:
    int OscPort(const std::string &aName, const NebConfig &aConfig, int aDefault) const;
    // The process, then until it listens on its OSC port.
    void StartProcess(const std::vector<std::string> &aCommand, int aPort,
                      const std::string &aName);

    NebulaeHost &mHost;
    Logger &mLog;
    const EngineOptions &mOptions;

private:
    void WaitForPort(int aPort, const std::string &aWhat, double aTimeout = 5.0);
};

}  // namespace neb

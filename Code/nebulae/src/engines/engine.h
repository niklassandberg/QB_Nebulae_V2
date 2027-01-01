// The engine of a bank (Csound, SuperCollider, Pd, programs): makes the bank's
// handler and starts the engine for an instrument. What every bank does the
// same stays in Nebulae::StartEngine.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "config/nebconfig.h"
#include "controls/controlhandlerEncoders.h"
#include "engines/engineoptions.h"
#include "host/nebio.h"
#include "host/nebulaehost.h"
#include "util/classlogger.h"

namespace neb {

std::string Joined(const std::vector<std::string> &aWords);

using OnIdle = std::function<void()>;

class Engine {
public:
    Engine(NebulaeHost &aHost, Logger &aLog, const EngineOptions &aOptions)
        : mHost(aHost), mLog(aLog), mOptions(aOptions) {}
    virtual ~Engine() = default;

    // Before the handler: the block it gets (aBlock). False and aError: the
    // instrument cannot start.
    virtual bool Prepare(const std::string &aName, const NebConfig &aConfig, ConfigBlock &aBlock,
                         std::string &aError);
    // aConfig's instrument can play straight on the card (AudioApi::Alsa);
    // else always through JACK.
    virtual bool HasAlsa(const NebConfig &) const { return false; }
    // The handler of aInstr (aName's file); it keeps aBlock, which must outlive it.
    virtual std::unique_ptr<EncoderControlHandler> MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                               const std::string &aInstr,
                                                               const std::string &aBank,
                                                               const std::string &aName,
                                                               const NebConfig &aConfig) = 0;
    // The engine of an instrument whose handler is set up, on aAudio (JACK
    // runs then, else the card is free: the engine writes its own flags). aOnIdle (may be
    // empty) is called once, as soon as the engine is silent: no old
    // instrument left, the new one not sounding yet (the mix starts to listen).
    // False: it did not start (FallbackPath() is tried, if any).
    virtual bool Start(EncoderControlHandler &aHandler, const std::string &aName,
                       const std::string &aPath, const NebConfig &aConfig,
                       const JackSettings &aJack, const AudioDevice &aAudio, const OnIdle &aOnIdle) = 0;
    // The instrument started instead of one that did not; empty: none.
    virtual std::string FallbackPath() const { return ""; }
    // Its input of the engines' mix (live_keep_engines).
    virtual MixSlot Slot() const = 0;
    // The engine runs (its process, Csound's performance).
    virtual bool Alive() { return mHost.ProcessRunning(); }
    // It ended by itself and Nebulae ends with it (Csound).
    virtual bool Ended() { return false; }
    // The instrument goes for the next one (Csound in live mode: the instance
    // stays, empty). Stop(): the engine goes.
    virtual void Release() { Stop(); }
    virtual void Stop() { mHost.StopProcess(); }
    // At the end, whether it runs or not: what is left of it.
    virtual void Shutdown() {}
    // Its name in "/neb/<name>/ready" and other engine messages.
    virtual std::string Name() const = 0;

protected:
    // The started instrument is loaded and can sound: its "/neb/<Name()>/ready"
    // came (nebio). An engine that knows it another way overrides it.
    virtual bool Ready() { return nebio::Ready(Name()); }
    // Before the start: an old ready no longer counts.
    void WatchReady() { nebio::ReadyWatch(Name()); }
    // Until Ready(), the engine ends (Alive()), or aTimeout seconds. aRequired: a
    // missing ready is a warning (else the port counted as ready).
    void WaitForReady(const std::string &aInstr, double aTimeout, bool aRequired);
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

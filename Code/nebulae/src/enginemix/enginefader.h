// Live mode with live_keep_engines: an engine fades in after it starts and
// out before it stops (live_fade), through the host's EngineMix. Otherwise
// nothing happens, and an open mix closes: the engines play to the card.
#pragma once

#include "enginemix/enginemix.h"
#include "host/nebulaehost.h"
#include "util/classlogger.h"

namespace neb {

class EngineFader {
public:
    EngineFader(NebulaeHost &aHost, Logger &aLog) : mHost(aHost), mLog(aLog) {}

    // On a running JACK, before the engine of aSlot starts: aSlot silent.
    void BeforeStart(MixSlot aSlot);
    void AfterStart(MixSlot aSlot);
    // As AfterStart, but the mix starts the fade at aSlot's first sound.
    void AfterStartAtSound(MixSlot aSlot);
    bool Sounded(MixSlot aSlot);
    // Before the engine of aSlot stops; returns when it is silent.
    void FadeOut(MixSlot aSlot);
    // The engines play through the open mix: it silences a switch, so the
    // card's output switch (nebmixer) must stay on for the fades to be heard.
    bool Active();

private:
    // The mix when it is wanted, else nullptr (and a mix that is open closes).
    EngineMix *Wanted();

    NebulaeHost &mHost;
    Logger &mLog;
};

}  // namespace neb

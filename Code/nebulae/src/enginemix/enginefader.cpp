#include "enginemix/enginefader.h"

#include <chrono>
#include <thread>

#include "config/configsettings.h"

namespace neb {

namespace {

float FadeSeconds() { return TheConfigSettings().Live().fadeMs / 1000.0f; }

}  // namespace

EngineMix *EngineFader::Wanted() {
    EngineMix *mix = mHost.Mix();
    if (!mix) return nullptr;
    live::Settings live = TheConfigSettings().Live();
    if (live.on && live.keepEngines) return mix;
    if (mix->IsOpen()) mix->Close();
    return nullptr;
}

bool EngineFader::Active() {
    EngineMix *mix = Wanted();
    return mix && mix->IsOpen();
}

void EngineFader::BeforeStart(MixSlot aSlot) {
    EngineMix *mix = Wanted();
    if (!mix || !mix->Open()) return;
    mix->Starting(aSlot);
    mix->Fade(aSlot, 0.0f, 0.0f);
}

void EngineFader::AfterStart(MixSlot aSlot) {
    EngineMix *mix = Wanted();
    if (!mix || !mix->IsOpen()) return;
    mix->Fade(aSlot, 1.0f, FadeSeconds());
}

void EngineFader::AfterStartAtSound(MixSlot aSlot) {
    EngineMix *mix = Wanted();
    if (!mix || !mix->IsOpen()) return;
    mix->FadeAtSound(aSlot, 1.0f, FadeSeconds());
}

bool EngineFader::Sounded(MixSlot aSlot) {
    EngineMix *mix = Wanted();
    return mix && mix->IsOpen() && mix->Sounded(aSlot);
}

void EngineFader::FadeOut(MixSlot aSlot) {
    EngineMix *mix = Wanted();
    if (!mix || !mix->IsOpen()) return;
    float seconds = FadeSeconds();
    mix->Fade(aSlot, 0.0f, seconds);
    NLOG(mLog, DEBUG, "Fading out in %.3f s", seconds);
    // 10 ms more: the last periods at gain 0 have reached the card.
    std::this_thread::sleep_for(std::chrono::duration<float>(seconds + 0.01f));
}

}  // namespace neb

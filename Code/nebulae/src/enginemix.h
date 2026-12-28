// The engines' sound on its way to the card in live mode with live_keep_engines:
// one JACK client (enginemix) on the same JACK, a stereo input per engine and
// a gain for each, so an engine fades in and out. The Pi's is JackEngineMix
// (NebulaeHost::Mix); a host without JACK has none.
#pragma once

namespace neb {

enum class MixSlot { kCsound, kSc, kPd, kPrograms };
constexpr int kMixSlots = 4;

class EngineMix {
public:
    virtual ~EngineMix() = default;

    // On the running JACK; false: not opened (logged).
    virtual bool Open() = 0;
    // The engines' outputs go back to the card.
    virtual void Close() = 0;
    // False also when JACK went.
    virtual bool IsOpen() const = 0;
    // The engine of aSlot starts: outputs of a JACK client the mix does not
    // know by name go to aSlot.
    virtual void Starting(MixSlot aSlot) = 0;
    // aSlot's gain to aGain (0..1) in aSeconds.
    virtual void Fade(MixSlot aSlot, float aGain, float aSeconds) = 0;
    // The same, starting at aSlot's first sound (a sample over -60 dB): the
    // engine's start and its first sound can be seconds apart.
    virtual void FadeAtSound(MixSlot aSlot, float aGain, float aSeconds) = 0;
    // That first sound came.
    virtual bool Sounded(MixSlot aSlot) const = 0;
};

}  // namespace neb

#include "nebmixer.h"

#include <algorithm>

namespace neb::nebmixer {

namespace {
Asound *gLib = nullptr;
bool gHaveMixer = false;  // _mixer is not None
void *gMixer = nullptr;
void *gCapture = nullptr;
void *gHifi = nullptr;
bool gEnabled = true;
}  // namespace

void SetAsound(Asound *aL) { gLib = aL; }

bool Init(const std::string &aDevice, const std::string &aCapturecontrol, const std::string &aHifiControlName) {
    if (gHaveMixer) return true;
    if (!gLib) return false;
    gHaveMixer = true;
    gMixer = nullptr;
    if (gLib->MixerOpen(&gMixer, 0) < 0) {
        gHaveMixer = false;
        return false;
    }
    if (gLib->MixerAttach(gMixer, aDevice) < 0) {
        gLib->MixerClose(gMixer);
        gHaveMixer = false;
        return false;
    }
    if (gLib->MixerSelemRegister(gMixer) < 0 || gLib->MixerLoad(gMixer) < 0) {
        Remove();
        return false;
    }
    gCapture = gLib->MixerFindSelemName(gMixer, aCapturecontrol);
    if (!gCapture) {
        Remove();
        return false;
    }
    void *sid = nullptr;
    gLib->SelemIdMalloc(&sid);
    gLib->SelemIdSetName(sid, aHifiControlName);
    gLib->SelemIdSetIndex(sid, 0);
    gHifi = gLib->MixerFindSelem(gMixer, sid);  // missing: no output switch
    return true;
}

bool Remove(const std::string &aDevice) {
    if (!gHaveMixer) return true;
    gLib->MixerDetach(gMixer, aDevice);
    gLib->MixerClose(gMixer);
    gCapture = gHifi = nullptr;
    gMixer = nullptr;
    gHaveMixer = false;
    return true;
}

void Enable() {
    gEnabled = true;
    if (!gLib || !gHifi) return;
    gLib->SelemSetPlaybackSwitchAll(gHifi, 1);
}

void Disable() {
    gEnabled = false;
    if (!gLib || !gHifi) return;
    gLib->SelemSetPlaybackSwitchAll(gHifi, 0);
}

void InputLevel(double aVolume) {
    if (!gEnabled) return;
    if (!Init()) return;
    if (!gCapture) return;
    long v = static_cast<long>(std::max<long long>(0, std::min<long long>(31, static_cast<long long>(aVolume))));
    gLib->SelemSetCaptureVolume(gCapture, kLeft, v);
    gLib->SelemSetCaptureVolume(gCapture, kRight, v);
}

void ResetForTests() {
    gHaveMixer = false;
    gMixer = gCapture = gHifi = nullptr;
    gEnabled = true;
}

}  // namespace neb::nebmixer

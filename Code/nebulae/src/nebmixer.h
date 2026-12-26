// nebmixer.py: the WM8731's ALSA mixer: input gain ("Capture", 0-31) and the
// HiFi output switch.
#pragma once

#include <string>

#include "textnum.h"

namespace neb {

// The libasound mixer calls nebmixer makes. The real one (nebmixer_alsa.cpp)
// looks "Capture" up by a proper selem id, where the original passed the
// name's text as the id.
class Asound {
public:
    virtual ~Asound() = default;
    virtual int MixerOpen(void **aMixer, int aMode) = 0;
    virtual int MixerAttach(void *aMixer, const std::string &aDevice) = 0;
    virtual int MixerDetach(void *aMixer, const std::string &aDevice) = 0;
    virtual int MixerSelemRegister(void *aMixer) = 0;
    virtual int MixerLoad(void *aMixer) = 0;
    virtual int MixerClose(void *aMixer) = 0;
    virtual void *MixerFindSelemName(void *aMixer, const std::string &aName) = 0;  // "Capture"
    virtual int SelemIdMalloc(void **aSid) = 0;
    virtual void SelemIdSetName(void *aSid, const std::string &aName) = 0;
    virtual void SelemIdSetIndex(void *aSid, unsigned aIndex) = 0;
    virtual void *MixerFindSelem(void *aMixer, void *aSid) = 0;
    virtual int SelemSetCaptureVolume(void *aElem, int aChannel, long aValue) = 0;
    virtual int SelemSetPlaybackSwitchAll(void *aElem, int aValue) = 0;
};

namespace nebmixer {

constexpr int kLeft = 0;
constexpr int kRight = 1;

void SetAsound(Asound *aLib);  // nullptr: libasound could not be loaded
bool Init(const std::string &aDevice = "hw:sndrpiproto", const std::string &aCapturecontrol = "Capture",
          const std::string &aHifiControlName = "Output Mixer HiFi");
bool Remove(const std::string &aDevice = "hw:sndrpiproto");
void Enable();
void Disable();
void InputLevel(double aVolume);
void ResetForTests();

}  // namespace nebmixer
}  // namespace neb

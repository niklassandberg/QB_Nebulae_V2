#include "engines/csoundengine.h"

#include <algorithm>

#include "config/configsettings.h"
#include "config/livemode.h"

namespace neb {

namespace {

// The instrument's -b or -B (its nebconfig), in frames.
std::optional<long long> CsoundBuffer(const ConfigBlock &aBlock, const char *aKey) {
    auto it = aBlock.find(aKey);
    if (it == aBlock.end() || it->second.empty()) return std::nullopt;
    return ParseInt(it->second.at(0));
}

}  // namespace

void CsoundEngine::LeaveJack() {
    mHost.QuitScsynth();
    mHost.LeaveJack();
}

std::vector<std::string> CsoundEngine::CardOptions(const ConfigBlock &aBlock) {
    mBootInstr.DropJack();
    std::vector<std::string> options = mHost.CsoundAudioOptions();
    int extra = mHost.ExtraBufferFrames();
    options.push_back("-B" + std::to_string(CsoundBuffer(aBlock, "-B").value_or(512) + extra));
    if (aBlock.count("-b"))
        options.push_back("-b" + std::to_string(CsoundBuffer(aBlock, "-b").value_or(0) + extra));
    return options;
}

// A running jackd stays, unless the instrument wants other JACK settings
// (blocksize, -n, -r, as an SC or Pd instrument). Csound's JACK module wants
// -b a multiple of JACK's period and -B a multiple of -b, at least two.
std::vector<std::string> CsoundEngine::JackOptions(const std::string &aBank,
                                                   const std::string &aInstr,
                                                   const NebConfig &aConfig,
                                                   const ConfigBlock &aBlock) {
    mHost.QuitScsynth();
    JackSettings jack = mOptions.Jack(aInstr, aConfig);
    mBootInstr.Write(aBank, aInstr, jack);
    mHost.SetJackOptions(live::JackEnvironment(TheConfigSettings().Live()));
    mHost.StartJack(jack);
    mHost.WaitForJackToStart();

    long long period = std::get<0>(jack);
    int extra = mHost.ExtraBufferFrames();
    auto roundUp = [](long long aFrames, long long aStep) {
        return (aFrames + aStep - 1) / aStep * aStep;
    };
    long long small = CsoundBuffer(aBlock, "-b").value_or(period) + extra;
    small = roundUp(std::max(small, period), period);
    long long big = CsoundBuffer(aBlock, "-B").value_or(512) + extra;
    big = roundUp(std::max(big, 2 * small), small);
    NLOG(mLog, INFO, "Csound through JACK (%s): -b %lld -B %lld", JackUnit(jack).c_str(), small,
         big);

    std::vector<std::string> options = mHost.CsoundJackOptions();
    options.push_back("-B" + std::to_string(big));
    options.push_back("-b" + std::to_string(small));
    return options;
}

}  // namespace neb

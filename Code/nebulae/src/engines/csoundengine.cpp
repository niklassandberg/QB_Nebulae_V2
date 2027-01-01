#include "engines/csoundengine.h"

#include <algorithm>

#include "config/configsettings.h"
#include "controls/controlhandlerCsound.h"

namespace neb {

namespace {

// In the firmware: started when an instrument's Csound does not start.
const char *const kFactoryInstr = "Code/instr/a_granularlooper.instr";

// The shared Csound's ksmps (live mode): the factory granular looper's; an
// instrument that wants less runs its instr blocks at it (setksmps).
constexpr int kSharedKsmps = 64;
// The granular looper's init takes ~3 s on a Pi 4.
constexpr double kReadyTimeout = 15.0;

// The instrument's -b or -B (its nebconfig), in frames.
std::optional<long long> CsoundBuffer(const ConfigBlock &aBlock, const char *aKey) {
    auto it = aBlock.find(aKey);
    if (it == aBlock.end() || it->second.empty()) return std::nullopt;
    return ParseInt(it->second.at(0));
}

// "-b512 -B2048" of Csound's options, for the log.
std::string Buffers(const std::vector<std::string> &aOptions) {
    std::string out;
    for (auto &o : aOptions)
        if (o.rfind("-b", 0) == 0 || o.rfind("-B", 0) == 0) out += (out.empty() ? "" : " ") + o;
    return out;
}

}  // namespace

bool CsoundEngine::Shared() const { return TheConfigSettings().Live().on; }

bool CsoundEngine::Prepare(const std::string &aName, const NebConfig &aConfig, ConfigBlock &aBlock,
                           std::string &aError) {
    if (aConfig.mBody.empty()) {
        aError = "no orchestra";
        return false;
    }
    bool shared = Shared();
    if (mIdle && !shared) Stop();
    mConductor.mSharedKsmps = shared ? kSharedKsmps : 0;
    mConductor.GenerateOrc(aName, "instr", aConfig);
    if (!mConductor.mKsmpsNote.empty())
        NLOG(mLog, INFO, "%s: %s (one Csound for every instrument)", aName.c_str(),
             mConductor.mKsmpsNote.c_str());
    aBlock = mConductor.GetConfigBlock();
    mBlock = &aBlock;
    return true;
}

std::unique_ptr<EncoderControlHandler> CsoundEngine::MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                                 const std::string &aInstr,
                                                                 const std::string &aBank,
                                                                 const std::string &,
                                                                 const NebConfig &) {
    // Its channels point into Csound once it runs (Start).
    return std::make_unique<CsoundControlHandler>(nullptr, aFiles, aBlock, aInstr, aBank,
                                                  mHost.MakeHandlerEnv());
}

bool CsoundEngine::Start(EncoderControlHandler &aHandler, const std::string &aName,
                         const std::string &, const NebConfig &, const JackSettings &aJack,
                         const AudioDevice &aAudio, const OnIdle &aOnIdle) {
    if (!aHandler.mRefused.empty()) return true;
    bool shared = Shared();
    std::vector<std::string> options = AudioOptions(aAudio, aJack, *mBlock);
    // --realtime runs Csound's init passes on a thread of its own, which races
    // with a soft reset or a compile into the running instance (heap
    // corruption on the Pi, Csound 6.18).
    if (!shared) options.push_back("--realtime");
    options.push_back("-m0");
    options.push_back("-d");
    // No MIDI in Nebulae: no MIDI module either (one on Windows stopped the
    // tester's panel).
    options.push_back("-+rtmidi=null");
    bool started = false;
    if (mIdle) {
        // Nothing of the old instrument left: the mix listens from here.
        if (aOnIdle) aOnIdle();
        started = mHost.CompileCsound(mConductor.mWarmOrc, mConductor.mWarmSco);
        if (started) {
            std::string buffers = Buffers(options);
            if (buffers != mBuffers)
                NLOG(mLog, INFO, "%s: Csound keeps %s (the running instance's), not %s",
                     aName.c_str(), mBuffers.c_str(), buffers.c_str());
        } else {
            NLOG(mLog, WARNING, "%s did not compile into the running Csound: a new one",
                 aName.c_str());
            Stop();
        }
    }
    if (!started) {
        // A new Csound is silent until it runs: the mix listens from here.
        if (aOnIdle) aOnIdle();
        started = mHost.StartCsound(options, mConductor.mCurOrc, mConductor.mCurSco);
    }
    if (!started && aAudio.api == "alsa") {
        // A jackd that came up after Nebulae stopped JACK (startup.sh starts
        // one early) can hold the card.
        NLOG(mLog, WARNING, "Csound did not start %s: leaving JACK, once more", aName.c_str());
        mHost.QuitScsynth();
        mHost.LeaveJack();
        started = mHost.StartCsound(options, mConductor.mCurOrc, mConductor.mCurSco);
    }
    if (!started) {
        NLOG(mLog, ERROR, "Csound did not start %s", aName.c_str());
        return false;
    }
    if (!mIdle) mBuffers = Buffers(options);
    mRunning = true;
    mInstr = aName;
    mIdle = false;
    mConductor.mInstanceFiles = mConductor.mFilehandler->mFiles;
    // Started is not loaded: instr 1's init (its tables, its files) runs in the
    // first k-cycles; NebReady, right behind it in the score, says when it ended.
    WaitForReady(aName, kReadyTimeout, true);
    aHandler.AttachCsound(mHost.GetCsound());
    // An instrument chosen in the selector starts with its secondary settings.
    if (mStartedOnce) {
        NLOG(mLog, INFO, "Changing Instr File -- Resetting Secondary Settings");
        aHandler.RestoreAltToDefault();
    }
    mStartedOnce = true;
    return true;
}

std::string CsoundEngine::FallbackPath() const { return mHost.FirmwareDir() + kFactoryInstr; }

void CsoundEngine::ReleaseEngine() {
    if (!Shared()) {
        Stop();
        return;
    }
    mRunning = false;
    int files = static_cast<int>(mConductor.mInstanceFiles.size());
    if (!mHost.SoftResetCsound(mConductor.mInstrIds, kFirstAudioTable, files)) {
        Stop();
        return;
    }
    mIdle = true;
    NLOG(mLog, INFO, "Csound is idle: %s is gone, the instance stays", mInstr.c_str());
}

void CsoundEngine::StopEngine() {
    NLOG(mLog, INFO, "Cleaning Up");
    mHost.StopCsound();
    mRunning = false;
    mIdle = false;
    mConductor.mInstanceFiles.clear();
}

// The device in Csound's words, with the instrument's -b and -B. Through JACK
// its module wants -b a multiple of JACK's period and -B a multiple of -b, at
// least two.
std::vector<std::string> CsoundEngine::AudioOptions(const AudioDevice &aAudio,
                                                    const JackSettings &aJack,
                                                    const ConfigBlock &aBlock) {
    int extra = aAudio.extraFrames;
    if (aAudio.api == "jack") {
        std::vector<std::string> options = {"-iadc:" + aAudio.capture, "-odac:" + aAudio.playback,
                                            "-+rtaudio=jack", "-+jack_client=csound"};
        long long period = std::get<0>(aJack);
        auto roundUp = [](long long aFrames, long long aStep) {
            return (aFrames + aStep - 1) / aStep * aStep;
        };
        long long small = CsoundBuffer(aBlock, "-b").value_or(period) + extra;
        small = roundUp(std::max(small, period), period);
        long long big = CsoundBuffer(aBlock, "-B").value_or(512) + extra;
        big = roundUp(std::max(big, 2 * small), small);
        NLOG(mLog, INFO, "Csound through JACK (%s): -b %lld -B %lld", JackUnit(aJack).c_str(),
             small, big);
        options.push_back("-B" + std::to_string(big));
        options.push_back("-b" + std::to_string(small));
        return options;
    }
    std::string card = aAudio.card.empty() ? "" : ":" + aAudio.card;
    std::vector<std::string> options = {"-iadc" + card, "-odac" + card};
    if (!aAudio.api.empty()) options.push_back("-+rtaudio=" + aAudio.api);
    options.push_back("-B" + std::to_string(CsoundBuffer(aBlock, "-B").value_or(512) + extra));
    if (aBlock.count("-b"))
        options.push_back("-b" + std::to_string(CsoundBuffer(aBlock, "-b").value_or(0) + extra));
    return options;
}

}  // namespace neb

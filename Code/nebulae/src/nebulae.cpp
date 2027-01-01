#include "nebulae.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "config/configsettings.h"
#include "config/livemode.h"
#include "controls/controlhandlerSC.h"
#include "controls/encoderpages.h"
#include "host/nebio.h"
#include "host/nebmixer.h"
#include "util/textfile.h"

namespace neb {

namespace fs = std::filesystem;

namespace {

bool EndsWith(const std::string &aS, const std::string &aEnd) {
    return aS.size() >= aEnd.size() && aS.compare(aS.size() - aEnd.size(), aEnd.size(), aEnd) == 0;
}

// In the firmware: the instrument when there is none at all.
const char *const kFactoryInstr = "Code/instr/a_granularlooper.instr";

// Only -Z changes, between two own buffers scsynth can switch while running:
// the same -z, both above JACK's period aPeriod, multiples of it and of -z.
bool OwnBufferOnly(const EngineBuffer &aOld, const EngineBuffer &aNew, int aPeriod) {
    auto own = [aPeriod](const EngineBuffer &aB) {
        return aPeriod > 0 && aB.buffer > aPeriod && aB.buffer % aPeriod == 0 && aB.blockSize > 0 &&
               aB.buffer % aB.blockSize == 0 && aB.buffer <= kScsynthMaxOwnBuffer;
    };
    return aOld.blockSize == aNew.blockSize && own(aOld) && own(aNew);
}

}  // namespace

Nebulae::Nebulae(NebulaeHost &aHost)
    : mHost(aHost), mBootInstr(aHost, mLog), mOptions(aHost, mLog),
      mEngines(aHost, mLog, mOptions, mOrcHandle), mFader(aHost, mLog) {
    NLOG(mLog, INFO, "Nebulae Initializing");
    const std::string &bootInstr = mBootInstr.Path();
    std::error_code ec;
    if (fs::is_regular_file(bootInstr, ec) && fs::file_size(bootInstr, ec) > 0) {
        NLOG(mLog, INFO, "Reading bootinstr.txt");
        for (std::string line : textfile::Lines(bootInstr).value_or(std::vector<std::string>())) {
            line = Strip(line);
            size_t comma = line.find(',');
            if (comma == std::string::npos) continue;
            std::string key = line.substr(0, comma), value = line.substr(comma + 1);
            value = value.substr(0, value.find(','));
            if (key == "bank") mNewBank = value;
            if (key == "instr") mNewInstr = value;
        }
    }
    bool known = std::any_of(gInstrDirs.begin(), gInstrDirs.end(),
                             [&](const auto &aKv) { return aKv.first == mNewBank; });
    if (!known || mNewInstr.empty() || !fs::is_regular_file(InstrumentPath(mNewBank, mNewInstr), ec)) {
        if (!mNewBank.empty())
            NLOG(mLog, INFO, "Boot instrument %s (%s) not found", mNewInstr.c_str(), mNewBank.c_str());
        std::tie(mNewBank, mNewInstr) = FirstInstrument();
    }
    mCurrentInstr = mNewInstr;
    nebmixer::Disable();
}

Nebulae::~Nebulae() { Stop(); }

std::pair<std::string, std::string> Nebulae::FirstInstrument() {
    for (const char *bank : {"instr", "supercollider", "puredata", "programs"}) {
        std::string ext = InstrumentPath(bank, "").substr(InstrumentDir(bank).size());
        std::vector<std::string> names;
        std::error_code ec;
        for (auto &entry : fs::directory_iterator(InstrumentDir(bank), ec)) {
            std::string f = entry.path().filename().string();
            if (EndsWith(f, ext) && f[0] != '.') names.push_back(f.substr(0, f.size() - ext.size()));
        }
        std::sort(names.begin(), names.end());
        if (!names.empty()) {
            NLOG(mLog, INFO, "Starting %s (%s)", names[0].c_str(), bank);
            return {bank, names[0]};
        }
    }
    std::string folder = InstrumentDir("instr");
    NLOG(mLog, INFO, "No instrument at all: adding the granular looper");
    std::error_code ec;
    fs::create_directories(folder, ec);
    fs::copy_file(mHost.FirmwareDir() + kFactoryInstr, folder + "a_granularlooper.instr",
                  fs::copy_options::overwrite_existing, ec);
    return {"instr", "a_granularlooper"};
}

bool Nebulae::ScHandler() const { return dynamic_cast<SCControlHandler *>(mCHandle.get()) != nullptr; }

void Nebulae::StartBank(const std::string &aBank, const std::string &aInstr) {
    mProfile = std::make_unique<LoopProfile>(mLog);
    StartEngine(aBank, aInstr);
}

void Nebulae::Load(const std::string &aBank, const std::string &aInstr) {
    if (!mFader.Active()) nebmixer::Disable();
    // An engine's progress bar (/neb/led/progress): the LEDs back to the UI.
    nebio::LedProgress(-1);
    if (mCHandle) mFader.FadeOut(RunningSlot());
    // sclang stays from one SC patch to the next.
    if (mCHandle && !(aBank == "supercollider" && ScHandler())) CloseEngine();
    mNewBank = aBank;
    mNewInstr = aInstr;
    NLOG(mLog, INFO, "Reloading %s from %s", mNewInstr.c_str(), mNewBank.c_str());
    mBootInstr.Write(mNewBank, mNewInstr);
    StartBank(mNewBank, mNewInstr);
}

bool Nebulae::Step() {
    if (!mCHandle || !mUi) return true;
    if (mProfile) mProfile->Tick();
    if (mEngine && mEngine->Ended()) {
        NLOG(mLog, INFO, "Run Loop Ending.");
        mEngine->Stop();
        NLOG(mLog, INFO, "Goodbye!");
        return false;
    }
    mUi->Update();
    mCHandle->UpdateAll();
    TakeSoundStart();
    TakeReloadRequest();
    return true;
}

void Nebulae::WaitForSound(MixSlot aSlot, const std::string &aWhat) {
    mSoundStartPending = false;
    if (!mFader.Active()) return;
    mSoundStartSlot = aSlot;
    mSoundStartWhat = aWhat;
    // An engine that stays silent (waiting for input, an empty buffer) is
    // faded in after live_fadein_timeout anyway.
    mSoundStartBegin = TheClock().Time();
    mSoundStartDeadline = mSoundStartBegin + TheConfigSettings().Live().fadeInTimeoutMs / 1000.0;
    mSoundStartPending = true;
    mFader.AfterStartAtSound(aSlot);
}

void Nebulae::TakeSoundStart() {
    if (!mSoundStartPending) return;
    bool up = mFader.Sounded(mSoundStartSlot);
    if (!up && TheClock().Time() < mSoundStartDeadline) return;
    mSoundStartPending = false;
    double after = TheClock().Time() - mSoundStartBegin;
    if (up) {
        // The mix started the fade itself, at the sound.
        NLOG(mLog, INFO, "%s sounds after %.2f s: fading in", mSoundStartWhat.c_str(), after);
    } else {
        NLOG(mLog, INFO, "No sound from %s within %.2f s: fading in", mSoundStartWhat.c_str(), after);
        mFader.AfterStart(mSoundStartSlot);
    }
}

void Nebulae::TakeReloadRequest() {
    if (!mUi->GetReloadRequest()) return;
    NLOG(mLog, INFO, "Received Reload Request from UI");
    auto instr = mUi->GetNewInstr();
    std::string bank = mCHandle->GetInstrSelBank();
    mUi->mReloadFlag = false;
    if (instr)
        Load(bank, *instr);
    else
        NLOG(mLog, ERROR, "no instrument chosen in the %s bank", bank.c_str());
}

void Nebulae::Stop() {
    if (!mFader.Active()) nebmixer::Disable();
    if (mCHandle) {
        mFader.FadeOut(RunningSlot());
        CloseEngine(true);
    }
    mEngines.Shutdown();
    // Each engine removed its own; none is left for a later start.
    nebio::TargetClear();
    if (mUi) mUi->mControlhandler = nullptr;
    mCHandle.reset();
    mEngine = nullptr;
}

// The same steps for every bank; the Engine's Prepare, MakeHandler and Start
// are the bank's own.
void Nebulae::StartEngine(const std::string &aBank, const std::string &aName, const std::string &aPath) {
    Engine *found = mEngines.For(aBank);
    if (!found) {
        NLOG(mLog, ERROR, "No engine for the bank %s", aBank.c_str());
        return;
    }
    Engine &engine = *found;
    std::string path = aPath.empty() ? InstrumentPath(aBank, aName) : aPath;
    mHost.SpillBasicInfo();
    LaunchBootled();
    if (aPath.empty())
        mHost.ReloadKeeping(aBank, aName);
    else
        mHost.ReloadFiles();
    mHost.SetupConductor(mOrcHandle);
    mOrcHandle.RefreshFileHandler();
    NebConfig config({});
    std::string error;
    if (auto read = NebConfig::ReadFile(path, &error))
        config = *read;
    else
        NLOG(mLog, WARNING, "No nebconfig from %s: %s", aName.c_str(), error.c_str());
    if (!live::Apply(aBank, aName, config, mLog)) {
        KillBootled();
        nebio::LedAnimation("error", "pulse");
        return;
    }

    auto &cs = TheConfigSettings();
    // sclang and its scsynth stay from one patch to the next, unless the
    // audio (card or JACK), the JACK settings or the server's (-z, -Z) change.
    bool reuse = aBank == "supercollider" && ScHandler();
    mHost.SwitchKernel(aName, config);
    Audio playing = AudioFor(aBank, aName, engine, config);
    AudioApi api = playing.api;
    const AudioDevice &audio = playing.device;
    const JackSettings &jack = playing.jack;
    std::optional<EngineBuffer> sc = playing.sc;
    auto running = mHost.RunningJack();
    if (reuse && api != mApi) {
        NLOG(mLog, INFO, "%s plays %s: restarting scsynth", aName.c_str(),
             api == AudioApi::Jack ? "through JACK" : "on the card");
        CloseEngine();
        mHost.QuitScsynth();
        reuse = false;
    } else if (reuse && running && *running != jack) {
        NLOG(mLog, INFO, "%s wants %s: restarting scsynth", aName.c_str(), JackUnit(jack).c_str());
        CloseEngine();
        reuse = false;
    } else if (reuse && static_cast<SCControlHandler &>(*mCHandle).mServerOptions != *sc) {
        const EngineBuffer &old = static_cast<SCControlHandler &>(*mCHandle).mServerOptions;
        if (OwnBufferOnly(old, *sc, std::get<0>(jack)) && mHost.SetScsynthBuffer(sc->buffer)) {
            NLOG(mLog, INFO, "%s wants -Z %d: scsynth's own buffer changed, no restart", aName.c_str(),
                 sc->buffer);
        } else {
            std::string rate = sc->rate ? " at " + std::to_string(sc->rate) + " Hz" : "";
            NLOG(mLog, INFO, "%s wants -z %d -Z %d%s: restarting scsynth", aName.c_str(), sc->blockSize,
                 sc->buffer, rate.c_str());
            CloseEngine();
            mHost.QuitScsynth();
            reuse = false;
        }
    }
    // After close_engine(), which logs the instrument it stops.
    mCurrentInstr = aName;

    if (!reuse) {
        if (mUi) mUi->mControlhandler = nullptr;
        mCHandle.reset();
        mEngine = nullptr;
        if (!engine.Prepare(aName, config, mConfigData, error)) {
            NLOG(mLog, ERROR, "Could not start the %s instrument: %s", aBank.c_str(), error.c_str());
            KillBootled();
            nebio::LedAnimation("error", "pulse");
            return;
        }
    }
    // A fallback (aPath) leaves the boot instrument as it was chosen.
    if (aPath.empty()) {
        mChosenBank = mNewBank;
        mChosenInstr = mNewInstr;
        WriteBootInstr(mNewBank, mNewInstr, playing);
    }
    if (api == AudioApi::Jack) {
        if (aBank != "supercollider") mHost.QuitScsynth();
        mHost.SetJackOptions(live::JackEnvironment(cs.Live()));
        mHost.StartJack(jack);
        mHost.WaitForJackToStart();
    } else {
        if (aBank != "supercollider") mHost.QuitScsynth();
        mHost.LeaveJack();
    }
    if (!reuse) {
        mCHandle = engine.MakeHandler(mOrcHandle.NumFiles(), &mConfigData, mNewInstr, aBank, aName, config);
        mHost.HandlerCreated(*mCHandle);
    }
    mEngine = &engine;
    mApi = api;
    auto &enc = static_cast<EncoderControlHandler &>(*mCHandle);
    if (sc) static_cast<SCControlHandler &>(enc).mServerOptions = *sc;
    // A reused handler: its addresses' target is the new instrument's.
    enc.SetCurrentInstr(mNewInstr);
    // The addresses resolve with the engine's targets, which its start adds.
    enc.SetTargets(engine.Targets(aName, config));
    enc.SetConfig(config, PagesPath(aBank, aName));
    enc.EnterNormalMode();
    if (!enc.mRefused.empty())
        NLOG(mLog, ERROR, "%s not started: its nebconfig block sends to %s (another engine's or reserved)",
             path.c_str(), Joined(enc.mRefused).c_str());
    mFader.BeforeStart(engine.Slot());
    // The mix listens for the first sound from the moment the engine says it
    // is silent (Engine::Start's aOnIdle); without the fade nothing waits.
    OnIdle onIdle;
    if (mFader.Active()) onIdle = [this, &engine, &aBank] { WaitForSound(engine.Slot(), aBank); };
    if (!engine.Start(enc, aName, path, config, jack, audio, onIdle)) {
        mSoundStartPending = false;
        if (mUi) mUi->mControlhandler = nullptr;
        mCHandle.reset();
        mEngine = nullptr;
        std::string fallback = engine.FallbackPath();
        if (!fallback.empty() && path != fallback) {
            NLOG(mLog, WARNING, "Starting %s instead", fallback.c_str());
            mNewBank = aBank;
            mNewInstr = fs::path(fallback).stem().string();
            StartEngine(mNewBank, mNewInstr, fallback);
        } else {
            nebio::LedAnimation("error", "pulse");
        }
        return;
    }
    mHost.EngineStarted(aBank);
    enc.StartRawEncoders();

    KillBootled();
    if (!enc.mRefused.empty()) nebio::LedAnimation("error", "pulse");
    LoadUi();
    enc.SendAll();
    enc.UpdateAll();
    nebmixer::Init();
    nebmixer::Enable();
}

Nebulae::Audio Nebulae::AudioFor(const std::string &aBank, const std::string &aName,
                                 const Engine &aEngine, const NebConfig &aConfig) {
    auto &cs = TheConfigSettings();
    Audio out;
    out.api = cs.RunAsJack() || cs.Live().on || !aEngine.HasAlsa(aConfig) ? AudioApi::Jack : AudioApi::Alsa;
    out.device = mHost.Audio(out.api);
    out.jack = mOptions.Jack(aName, aConfig);
    if (aBank == "supercollider") out.sc = mOptions.Buffer(aName, aConfig, std::get<0>(out.jack));
    // On the card scsynth's period is -Z, else as long as the instrument's JACK
    // period, at its rate.
    if (out.sc && out.api == AudioApi::Alsa) {
        if (out.sc->buffer == 0) out.sc->buffer = std::get<0>(out.jack);
        out.sc->rate = std::get<2>(out.jack);
    }
    return out;
}

// Through JACK: its settings for an early jackd. On the card: the card for
// scsynth and no early jackd.
void Nebulae::WriteBootInstr(const std::string &aBank, const std::string &aInstr, const Audio &aAudio) {
    if (aAudio.api == AudioApi::Jack)
        mBootInstr.Write(aBank, aInstr, aAudio.jack, aAudio.sc);
    else
        mBootInstr.Write(aBank, aInstr, std::nullopt, aAudio.sc, aAudio.device.card);
}

void Nebulae::WriteBootInstr() {
    Engine *engine = mEngines.For(mChosenBank);
    if (!engine) return;
    NebConfig config({});
    std::string error;
    if (auto read = NebConfig::ReadFile(InstrumentPath(mChosenBank, mChosenInstr), &error)) config = *read;
    if (!live::Apply(mChosenBank, mChosenInstr, config, mLog)) return;
    NLOG(mLog, INFO, "bootinstr.txt for %s with the settings now", mChosenInstr.c_str());
    WriteBootInstr(mChosenBank, mChosenInstr, AudioFor(mChosenBank, mChosenInstr, *engine, config));
}

MixSlot Nebulae::RunningSlot() const { return mEngine ? mEngine->Slot() : MixSlot::kCsound; }

void Nebulae::CloseEngine(bool aStop) {
    mSoundStartPending = false;
    mCHandle->CloseSockets();
    if (!mEngine) return;
    mEngine->DropTargets();
    if (!mEngine->Alive()) return;
    NLOG(mLog, INFO, "Stopping %s", mCurrentInstr.c_str());
    if (aStop)
        mEngine->Stop();
    else
        mEngine->Release();
}

std::string Nebulae::PagesPath(const std::string &aBank, const std::string &aName) {
    return InstrumentDir(aBank) + aName + kPagesExt;
}

void Nebulae::LoadUi() {
    mHost.KillBootLedProgram();
    if (!mUi) {
        TheConfigSettings().ApplyAtStart();
        mUi = std::make_unique<UserInterface>(mCHandle.get());
        mUi->mBeforeRestart = [this] { WriteBootInstr(); };
    } else {
        mUi->mControlhandler = mCHandle.get();
        mUi->ClearAllLeDs();
    }
    mCHandle->SetInstrSelBank(mNewBank);
    mUi->SetCurrentInstr(mNewInstr);
}

void Nebulae::LaunchBootled() {
    NLOG(mLog, INFO, "Starting loading LED animation");
    nebio::LedAnimation("loading", "rainbow");
}

void Nebulae::KillBootled() {
    NLOG(mLog, INFO, "Stopping loading LED animation");
    nebio::LedAnimationStop();
}

}  // namespace neb

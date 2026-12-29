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

// In the firmware: started when an instrument's Csound does not start.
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
    : mHost(aHost), mBootInstr(aHost, mLog), mOptions(aHost, mLog), mCsound(aHost, mLog, mOptions, mBootInstr),
      mEngines(aHost, mLog, mOptions), mFader(aHost, mLog) {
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

bool Nebulae::IsEngineBank(const std::string &aBank) const {
    return aBank == "supercollider" || aBank == "puredata" || aBank == "programs";
}

bool Nebulae::ScHandler() const { return dynamic_cast<SCControlHandler *>(mCHandle.get()) != nullptr; }

void Nebulae::StartBank(const std::string &aBank, const std::string &aInstr) {
    mProfile = std::make_unique<LoopProfile>(mLog);
    if (IsEngineBank(aBank)) {
        StartEngine(aBank, aInstr);
        return;
    }
    Start(aInstr, aBank, InstrumentPath("instr", aInstr));
    // run(): the secondary settings of the instrument chosen in the selector.
    if (!mFirstRun && mCHandle) mCHandle->RestoreAltToDefault();
}

void Nebulae::Load(const std::string &aBank, const std::string &aInstr) {
    if (!mFader.Active()) nebmixer::Disable();
    // An engine's progress bar (/neb/led/progress): the LEDs back to the UI.
    nebio::LedProgress(-1);
    if (mCHandle) {
        mFirstRun = false;
        mFader.FadeOut(RunningSlot());
    }
    if (mCsoundRunning) {
        Cleanup();
    } else if (mCHandle && !(aBank == "supercollider" && ScHandler())) {
        CloseEngine();
    }
    mNewBank = aBank;
    mNewInstr = aInstr;
    NLOG(mLog, INFO, "Reloading %s from %s", mNewInstr.c_str(), mNewBank.c_str());
    mBootInstr.Write(mNewBank, mNewInstr);
    StartBank(mNewBank, mNewInstr);
}

void Nebulae::Start(const std::string &aInstr, const std::string &aInstrBank, const std::string &aPath) {
    // On the card it is Csound's: jackd goes first, as before. Live mode: JACK.
    mCsoundOnJack = TheConfigSettings().CsoundJack() || TheConfigSettings().Live().on;
    if (!mCsoundOnJack) mCsound.LeaveJack();
    NLOG(mLog, INFO, "Nebulae Starting");
    bool resetSettings = mCurrentInstr != mNewInstr;
    mCurrentInstr = aInstr;
    mHost.SpillBasicInfo();
    mHost.ReloadFiles();
    mHost.SetupConductor(mOrcHandle);
    std::string error;
    auto read = NebConfig::ReadFile(aPath, &error);
    if (!read) {
        NLOG(mLog, ERROR, "Could not start the Csound instrument: %s", error.c_str());
        return;
    }
    NebConfig config = *read;
    if (!live::Apply("instr", aInstr, config, mLog)) {
        nebio::LedAnimation("error", "pulse");
        return;
    }
    mHost.SwitchKernel(aInstr, config);
    mOrcHandle.GenerateOrc(aInstr, aInstrBank, config);
    mConfigData = mOrcHandle.GetConfigBlock();

    std::vector<std::string> options = mCsoundOnJack ? mCsound.JackOptions(mNewBank, mNewInstr, config, mConfigData)
                                                     : mCsound.CardOptions(mConfigData);
    options.push_back("--realtime");
    options.push_back("-m0");
    options.push_back("-d");
    mFader.BeforeStart(MixSlot::kCsound);
    // A new Csound is silent until it runs: the mix listens from here.
    WaitForSound(MixSlot::kCsound, "Csound");
    bool started = mHost.StartCsound(options, mOrcHandle.mCurOrc, mOrcHandle.mCurSco);
    if (!started && !mCsoundOnJack) {
        // A jackd that came up after LeaveJack() (startup.sh starts one
        // early) can hold the card.
        NLOG(mLog, WARNING, "Csound did not start %s: leaving JACK, once more", aInstr.c_str());
        mCsound.LeaveJack();
        started = mHost.StartCsound(options, mOrcHandle.mCurOrc, mOrcHandle.mCurSco);
    }
    if (!started) {
        mSoundStartPending = false;
        NLOG(mLog, ERROR, "Csound did not start %s", aInstr.c_str());
        // The old handler's channels point into the Csound that went.
        if (mUi) mUi->mControlhandler = nullptr;
        mCHandle.reset();
        std::string factory = mHost.FirmwareDir() + kFactoryInstr;
        if (aPath != factory) {
            NLOG(mLog, WARNING, "Starting the factory granular looper instead");
            mNewBank = "instr";
            mNewInstr = "a_granularlooper";
            Start(mNewInstr, mNewBank, factory);
        } else {
            nebio::LedAnimation("error", "pulse");
        }
        return;
    }
    mCsoundRunning = true;
    mCHandle = std::make_unique<ControlHandler>(mHost.GetCsound(), mOrcHandle.NumFiles(), &mConfigData,
                                                mNewInstr, mNewBank, mHost.MakeHandlerEnv());
    LoadUi();
    nebmixer::Init();
    nebmixer::Enable();
    mCHandle->UpdateAll();
    if (resetSettings) {
        NLOG(mLog, INFO, "Changing Instr File -- Resetting Secondary Settings");
        mCHandle->RestoreAltToDefault();
    }
}

bool Nebulae::Step() {
    if (!mCHandle || !mUi) return true;
    if (mProfile) mProfile->Tick();
    mHost.Poll();
    return mCsoundRunning ? Run() : RunEngine();
}

bool Nebulae::Run() {
    if (!mHost.CsoundPlaying()) {
        NLOG(mLog, INFO, "Run Loop Ending.");
        Cleanup();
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

bool Nebulae::RunEngine() {
    mCHandle->UpdateAll();
    mUi->Update();
    TakeSoundStart();
    TakeReloadRequest();
    return true;
}

void Nebulae::Cleanup() {
    NLOG(mLog, INFO, "Cleaning Up");
    mHost.StopCsound();
    mCsoundRunning = false;
    mSoundStartPending = false;
}

void Nebulae::Stop() {
    if (!mFader.Active()) nebmixer::Disable();
    if (mCHandle) mFader.FadeOut(RunningSlot());
    if (mCsoundRunning)
        Cleanup();
    else if (mCHandle)
        CloseEngine();
    if (mUi) mUi->mControlhandler = nullptr;
    mCHandle.reset();
}

// The same steps for SC, Pd and programs; only the Engine's MakeHandler and
// Start are the bank's own.
void Nebulae::StartEngine(const std::string &aBank, const std::string &aName) {
    Engine &engine = *mEngines.For(aBank);
    mHost.SpillBasicInfo();
    LaunchBootled();
    // Csound's instance is used up: start() makes a new one.
    if (mCsoundRunning) Cleanup();
    mHost.ReloadKeeping(aBank, aName);
    mHost.SetupConductor(mOrcHandle);
    mOrcHandle.RefreshFileHandler();
    NebConfig config({});
    std::string error;
    if (auto read = NebConfig::ReadFile(InstrumentPath(aBank, aName), &error))
        config = *read;
    else
        NLOG(mLog, WARNING, "No nebconfig from %s: %s", aName.c_str(), error.c_str());
    if (!live::Apply(aBank, aName, config, mLog)) {
        KillBootled();
        nebio::LedAnimation("error", "pulse");
        return;
    }

    // sclang and its scsynth stay from one patch to the next, unless the
    // JACK settings or the server's (-z, -Z) change.
    bool reuse = aBank == "supercollider" && ScHandler();
    mHost.SwitchKernel(aName, config);
    JackSettings jack = mOptions.Jack(aName, config);
    std::optional<EngineBuffer> sc;
    if (aBank == "supercollider") sc = mOptions.Buffer(aName, config, std::get<0>(jack));
    auto running = mHost.RunningJack();
    if (reuse && running && *running != jack) {
        NLOG(mLog, INFO, "%s wants %s: restarting scsynth", aName.c_str(), JackUnit(jack).c_str());
        CloseEngine();
        reuse = false;
    } else if (reuse && static_cast<SCControlHandler &>(*mCHandle).mServerOptions != *sc) {
        const EngineBuffer &old = static_cast<SCControlHandler &>(*mCHandle).mServerOptions;
        if (OwnBufferOnly(old, *sc, std::get<0>(jack)) && mHost.SetScsynthBuffer(sc->buffer)) {
            NLOG(mLog, INFO, "%s wants -Z %d: scsynth's own buffer changed, no restart", aName.c_str(),
                 sc->buffer);
        } else {
            NLOG(mLog, INFO, "%s wants -z %d -Z %d: restarting scsynth", aName.c_str(), sc->blockSize,
                 sc->buffer);
            CloseEngine();
            mHost.QuitScsynth();
            reuse = false;
        }
    }
    // After close_engine(), which logs the instrument it stops.
    mCurrentInstr = aName;
    mBootInstr.Write(mNewBank, mNewInstr, jack, sc);
    if (aBank != "supercollider") mHost.QuitScsynth();
    mHost.SetJackOptions(live::JackEnvironment(TheConfigSettings().Live()));
    mHost.StartJack(jack);
    mHost.WaitForJackToStart();

    if (!reuse) {
        if (mUi) mUi->mControlhandler = nullptr;
        mCHandle.reset();
        mConfigData = config.AsConfigBlock();
        auto period = config.OutputPeriod(&error);
        if (!period) {
            NLOG(mLog, ERROR, "Could not start the %s instrument: %s", aBank.c_str(), error.c_str());
            return;
        }
        mConfigData["output_period"] = {NumText(*period)};
        mCHandle = engine.MakeHandler(mOrcHandle.NumFiles(), &mConfigData, mNewInstr, aBank, aName, config);
        mHost.HandlerCreated(*mCHandle);
    }
    auto &enc = static_cast<EncoderControlHandler &>(*mCHandle);
    if (sc) static_cast<SCControlHandler &>(enc).mServerOptions = *sc;
    enc.SetConfig(config, PagesPath(aBank, aName));
    enc.EnterNormalMode();
    if (!enc.mRefused.empty())
        NLOG(mLog, ERROR, "%s not started: its nebconfig block uses %s, reserved for Nebulae",
             InstrumentPath(aBank, aName).c_str(), Joined(enc.mRefused).c_str());
    mFader.BeforeStart(engine.Slot());
    // The mix listens for the first sound from the moment the engine says it
    // is silent (Engine::Start's aOnIdle); without the fade nothing waits.
    OnIdle onIdle;
    if (mFader.Active()) onIdle = [this, &engine, &aBank] { WaitForSound(engine.Slot(), aBank); };
    engine.Start(enc, aName, InstrumentPath(aBank, aName), config, jack, onIdle);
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

MixSlot Nebulae::RunningSlot() const {
    Engine *engine = mCsoundRunning ? nullptr : mEngines.For(mNewBank);
    return engine ? engine->Slot() : MixSlot::kCsound;
}

void Nebulae::CloseEngine() {
    mSoundStartPending = false;
    mCHandle->CloseSockets();
    if (mHost.ProcessRunning()) {
        NLOG(mLog, INFO, "Stopping %s", mCurrentInstr.c_str());
        if (Engine *engine = mEngines.For(mNewBank))
            engine->Stop();
        else
            mHost.StopProcess();
    }
}

std::string Nebulae::PagesPath(const std::string &aBank, const std::string &aName) {
    return InstrumentDir(aBank) + aName + kPagesExt;
}

void Nebulae::LoadUi() {
    mHost.KillBootLedProgram();
    if (!mUi) {
        TheConfigSettings().ApplyAtStart();
        mUi = std::make_unique<UserInterface>(mCHandle.get());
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

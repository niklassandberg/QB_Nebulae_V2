#include "nebulae.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "configsettings.h"
#include "controlhandlerPD.h"
#include "controlhandlerProg.h"
#include "controlhandlerSC.h"
#include "encoderpages.h"
#include "livemode.h"
#include "nebio.h"
#include "nebmixer.h"
#include "textfile.h"

namespace neb {

namespace fs = std::filesystem;

namespace {

bool EndsWith(const std::string &aS, const std::string &aEnd) {
    return aS.size() >= aEnd.size() && aS.compare(aS.size() - aEnd.size(), aEnd.size(), aEnd) == 0;
}

std::string Joined(const std::vector<std::string> &aWords) {
    std::string out;
    for (auto &w : aWords) out += (out.empty() ? "" : " ") + w;
    return out;
}

// In the firmware: started when an instrument's Csound does not start.
const char *const kFactoryInstr = "Code/instr/a_granularlooper.instr";

std::string JackUnit(const JackSettings &aS) {
    return "jack@" + std::to_string(std::get<0>(aS)) + "-" + std::to_string(std::get<1>(aS)) + "-" +
           std::to_string(std::get<2>(aS)) + ".service";
}

// The instrument's -b or -B (its nebconfig), in frames.
std::optional<long long> CsoundBuffer(const ConfigBlock &aConfig, const char *aKey) {
    auto it = aConfig.find(aKey);
    if (it == aConfig.end() || it->second.empty()) return std::nullopt;
    return ParseInt(it->second.at(0));
}

}  // namespace

bool NebulaeHost::WriteSystemFile(const std::string &aPath, const std::string &aText, std::string &aError) {
    std::string err;
    if (textfile::WriteAtomic(aPath, aText, err)) return true;
    aError = "cannot write " + aPath + ": " + err;
    return false;
}

Nebulae::Nebulae(NebulaeHost &aHost) : mHost(aHost) {
    NLOG(mLog, INFO, "Nebulae Initializing");
    mInstrCfg = mHost.BootInstrPath();
    std::error_code ec;
    if (fs::is_regular_file(mInstrCfg, ec) && fs::file_size(mInstrCfg, ec) > 0) {
        NLOG(mLog, INFO, "Reading bootinstr.txt");
        for (std::string line : textfile::Lines(mInstrCfg).value_or(std::vector<std::string>())) {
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
    nebmixer::Disable();
    // An engine's progress bar (/neb/led/progress): the LEDs back to the UI.
    nebio::LedProgress(-1);
    if (mCHandle) mFirstRun = false;
    if (mCsoundRunning) {
        Cleanup();
    } else if (mCHandle && !(aBank == "supercollider" && ScHandler())) {
        CloseEngine();
    }
    mNewBank = aBank;
    mNewInstr = aInstr;
    NLOG(mLog, INFO, "Reloading %s from %s", mNewInstr.c_str(), mNewBank.c_str());
    WriteBootInstr();
    StartBank(mNewBank, mNewInstr);
}

void Nebulae::Start(const std::string &aInstr, const std::string &aInstrBank, const std::string &aPath) {
    // On the card it is Csound's: jackd goes first, as before. Live mode: JACK.
    mCsoundOnJack = TheConfigSettings().CsoundJack() || TheConfigSettings().Live().on;
    if (!mCsoundOnJack) LeaveJack();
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

    std::vector<std::string> options = mCsoundOnJack ? CsoundOnJack(aInstr, config) : CsoundOnCard();
    options.push_back("--realtime");
    options.push_back("-m0");
    options.push_back("-d");
    bool started = mHost.StartCsound(options, mOrcHandle.mCurOrc, mOrcHandle.mCurSco);
    if (!started && !mCsoundOnJack) {
        // A jackd that came up after LeaveJack() (startup.sh starts one
        // early) can hold the card.
        NLOG(mLog, WARNING, "Csound did not start %s: leaving JACK, once more", aInstr.c_str());
        LeaveJack();
        started = mHost.StartCsound(options, mOrcHandle.mCurOrc, mOrcHandle.mCurSco);
    }
    if (!started) {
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
    TakeReloadRequest();
    return true;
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
    TakeReloadRequest();
    return true;
}

void Nebulae::Cleanup() {
    NLOG(mLog, INFO, "Cleaning Up");
    mHost.StopCsound();
    mCsoundRunning = false;
}

void Nebulae::Stop() {
    nebmixer::Disable();
    if (mCsoundRunning)
        Cleanup();
    else if (mCHandle)
        CloseEngine();
    if (mUi) mUi->mControlhandler = nullptr;
    mCHandle.reset();
}

// The jack and sc lines let startup.sh start jackd and startup.scd scsynth early.
void Nebulae::WriteBootInstr(std::optional<JackSettings> aJack, std::optional<EngineBuffer> aSc) {
    std::string text = "bank," + mNewBank + "\n" + "instr," + mNewInstr + "\n";
    if (aJack)
        text += "jack," + std::to_string(std::get<0>(*aJack)) + "-" + std::to_string(std::get<1>(*aJack)) +
                "-" + std::to_string(std::get<2>(*aJack)) + "\n";
    if (aSc) text += "sc," + std::to_string(aSc->blockSize) + "-" + std::to_string(aSc->buffer) + "\n";
    if (textfile::Read(mInstrCfg) == text) return;
    std::string error;
    if (!mHost.WriteSystemFile(mInstrCfg, text, error))
        NLOG(mLog, ERROR, "Could not write config file: %s", error.c_str());
}

// The boot instrument stays (also when Start() falls back to the factory one).
void Nebulae::DropBootJack() {
    auto read = textfile::Read(mInstrCfg);
    if (!read) return;
    const std::string &text = *read;
    std::string kept, line;
    std::istringstream lines(text);
    while (std::getline(lines, line))
        if (line.compare(0, 5, "jack,") != 0) kept += line + "\n";
    if (kept == text) return;
    std::string error;
    if (!mHost.WriteSystemFile(mInstrCfg, kept, error))
        NLOG(mLog, ERROR, "Could not write config file: %s", error.c_str());
}

// (period, periods, rate); the rate snapped to one the card runs.
JackSettings Nebulae::JackSettingsFor(const std::string &aInstr, const NebConfig &aConfig) {
    auto read = [&](std::optional<int> (NebConfig::*aGet)(std::string *) const, int aDef) {
        std::string error;
        auto value = (aConfig.*aGet)(&error);
        if (value) return *value;
        NLOG(mLog, WARNING, "%s: %s, using %d", aInstr.c_str(), error.c_str(), aDef);
        return aDef;
    };
    int period = read(&NebConfig::BlockSize, kDefaultBlockSize);
    int periods = read(&NebConfig::NPeriods, kDefaultNperiods);
    int wished = read(&NebConfig::SampleRate, kDefaultSampleRate);
    std::vector<int> rates = mHost.CardRates();
    int rate = *std::min_element(rates.begin(), rates.end(), [&](int aA, int aB) {
        return std::make_pair(std::abs(aA - wished), -aA) < std::make_pair(std::abs(aB - wished), -aB);
    });
    if (rate != wished) {
        std::string list;
        for (int r : rates) list += (list.empty() ? "" : ", ") + std::to_string(r);
        NLOG(mLog, WARNING, "%s: -r %d is not possible on this card (%s): using %d", aInstr.c_str(), wished,
             list.c_str(), rate);
    }
    return {period, periods, rate};
}

// An own buffer (scsynth's, a program's) needs -Z a multiple of JACK's period
// and of -z, and without -Z a block (-z) at most JACK's period: else
// scsynth would be silent.
EngineBuffer Nebulae::EngineBufferFor(const std::string &aInstr, const NebConfig &aConfig, int aPeriod) {
    EngineBuffer out;
    std::string error;
    if (auto z = aConfig.EngineBlockSize(&error))
        out.blockSize = *z;
    else
        NLOG(mLog, WARNING, "%s: %s, using %d", aInstr.c_str(), error.c_str(), out.blockSize);
    if (auto buffer = aConfig.OwnBuffer(&error))
        out.buffer = *buffer;
    else
        NLOG(mLog, WARNING, "%s: %s, using none", aInstr.c_str(), error.c_str());
    if (out.buffer > aPeriod && (out.buffer % aPeriod || out.buffer % out.blockSize)) {
        NLOG(mLog, WARNING, "%s: -Z %d is not a multiple of JACK's period (%d) and -z (%d): no own buffer",
             aInstr.c_str(), out.buffer, aPeriod, out.blockSize);
        out.buffer = 0;
    }
    if (out.buffer > 0 && out.buffer <= aPeriod) {
        NLOG(mLog, WARNING, "%s: -Z %d is not larger than JACK's period (%d): no own buffer", aInstr.c_str(),
             out.buffer, aPeriod);
        out.buffer = 0;
    }
    if (out.buffer == 0 && out.blockSize > aPeriod) {
        NLOG(mLog, WARNING, "%s: -z %d is larger than JACK's period (%d) without -Z: -z %d", aInstr.c_str(),
             out.blockSize, aPeriod, aPeriod);
        out.blockSize = aPeriod;
    }
    return out;
}

// Pd's -callback mode cuts each JACK period to whole Pd blocks (64): at a
// smaller period it is silent. Without -callback, JACK's callback fills and
// empties a ring of -audiobuf ms (whole blocks, at least JACK's period) and
// wakes Pd's thread, which computes a block when one fits (s_audio_jack.c);
// Pd's own delay is the ring plus a block. Pd needs a ring of one block (less
// is silent); Nebulae gives it a period and a block: Pd's messages (a
// soundfiler read, a burst) run in its audio thread between blocks, and the
// extra block is their room. Measured: Resources/engine_build/puredata/test.
int Nebulae::PdAudioBufFor(const std::string &aInstr, const NebConfig &aConfig, const JackSettings &aJack) {
    constexpr int kPdBlock = 64;
    int period = std::get<0>(aJack);
    int rate = std::get<2>(aJack);
    std::string error;
    auto ms = aConfig.PdAudioBuf(&error);
    if (!ms) {
        NLOG(mLog, WARNING, "%s: %s, using none", aInstr.c_str(), error.c_str());
        ms = 0;
    }
    if (*ms == 0 && period % kPdBlock == 0) return 0;
    auto ringFrames = [&](int aMs) {
        return std::max(static_cast<int>(1LL * aMs * rate / 1000) / kPdBlock * kPdBlock, period);
    };
    int need = (period + 2 * kPdBlock - 1) / kPdBlock * kPdBlock;
    int out = std::max(*ms, 1);
    while (ringFrames(out) < need && out < 1000) ++out;
    if (*ms == 0)
        NLOG(mLog, WARNING, "%s: JACK's period (%d) is not a multiple of Pd's block (%d): -audiobuf %d",
             aInstr.c_str(), period, kPdBlock, out);
    else if (out != *ms)
        NLOG(mLog, WARNING, "%s: -audiobuf %d is too small for JACK's period (%d): -audiobuf %d", aInstr.c_str(),
             *ms, period, out);
    return out;
}

void Nebulae::LeaveJack() {
    mHost.QuitScsynth();
    mHost.LeaveJack();
}

// Csound opens the card itself (jackd is gone, Start()); no early jackd at
// the next boot either.
std::vector<std::string> Nebulae::CsoundOnCard() {
    DropBootJack();
    std::vector<std::string> options = mHost.CsoundAudioOptions();
    int extra = mHost.ExtraBufferFrames();
    options.push_back("-B" + std::to_string(CsoundBuffer(mConfigData, "-B").value_or(512) + extra));
    if (mConfigData.count("-b"))
        options.push_back("-b" + std::to_string(CsoundBuffer(mConfigData, "-b").value_or(0) + extra));
    return options;
}

// A running jackd stays, unless the instrument wants other JACK settings
// (blocksize, -n, -r, as an SC or Pd instrument). Csound's JACK module wants
// -b a multiple of JACK's period and -B a multiple of -b, at least two.
std::vector<std::string> Nebulae::CsoundOnJack(const std::string &aInstr, const NebConfig &aConfig) {
    mHost.QuitScsynth();
    JackSettings jack = JackSettingsFor(aInstr, aConfig);
    WriteBootInstr(jack);
    mHost.SetJackOptions(live::JackEnvironment(TheConfigSettings().Live()));
    mHost.StartJack(jack);
    mHost.WaitForJackToStart();

    long long period = std::get<0>(jack);
    int extra = mHost.ExtraBufferFrames();
    auto roundUp = [](long long aFrames, long long aStep) { return (aFrames + aStep - 1) / aStep * aStep; };
    long long small = CsoundBuffer(mConfigData, "-b").value_or(period) + extra;
    small = roundUp(std::max(small, period), period);
    long long big = CsoundBuffer(mConfigData, "-B").value_or(512) + extra;
    big = roundUp(std::max(big, 2 * small), small);
    NLOG(mLog, INFO, "Csound through JACK (%s): -b %lld -B %lld", JackUnit(jack).c_str(), small, big);

    std::vector<std::string> options = mHost.CsoundJackOptions();
    options.push_back("-B" + std::to_string(big));
    options.push_back("-b" + std::to_string(small));
    return options;
}

// The same steps for SC, Pd and programs; only StartBankEngine is the bank's own.
void Nebulae::StartEngine(const std::string &aBank, const std::string &aName) {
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
    JackSettings jack = JackSettingsFor(aName, config);
    std::optional<EngineBuffer> sc;
    if (aBank == "supercollider") sc = EngineBufferFor(aName, config, std::get<0>(jack));
    auto running = mHost.RunningJack();
    if (reuse && running && *running != jack) {
        NLOG(mLog, INFO, "%s wants %s: restarting scsynth", aName.c_str(), JackUnit(jack).c_str());
        CloseEngine();
        reuse = false;
    } else if (reuse && static_cast<SCControlHandler &>(*mCHandle).mServerOptions != *sc) {
        NLOG(mLog, INFO, "%s wants -z %d -Z %d: restarting scsynth", aName.c_str(), sc->blockSize, sc->buffer);
        CloseEngine();
        mHost.QuitScsynth();
        reuse = false;
    }
    // After close_engine(), which logs the instrument it stops.
    mCurrentInstr = aName;
    WriteBootInstr(jack, sc);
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
        int files = mOrcHandle.NumFiles();
        if (aBank == "supercollider")
            mCHandle = std::make_unique<SCControlHandler>(nullptr, files, &mConfigData, mNewInstr, aBank,
                                                          mHost.MakeHandlerEnv());
        else if (aBank == "puredata")
            mCHandle = std::make_unique<PDControlHandler>(nullptr, files, &mConfigData, mNewInstr, aBank,
                                                          OscPort(aBank, aName, config), mHost.MakeHandlerEnv());
        else
            mCHandle = std::make_unique<ProgControlHandler>(nullptr, files, &mConfigData, mNewInstr, aBank,
                                                            OscPort(aBank, aName, config), mHost.MakeHandlerEnv());
        mHost.HandlerCreated(*mCHandle);
    }
    auto &enc = static_cast<EncoderControlHandler &>(*mCHandle);
    if (sc) static_cast<SCControlHandler &>(enc).mServerOptions = *sc;
    enc.SetConfig(config, PagesPath(aBank, aName));
    enc.EnterNormalMode();
    if (!enc.mRefused.empty())
        NLOG(mLog, ERROR, "%s not started: its nebconfig block uses %s, reserved for Nebulae",
             InstrumentPath(aBank, aName).c_str(), Joined(enc.mRefused).c_str());
    StartBankEngine(aBank, aName, config, jack);
    enc.StartRawEncoders();

    KillBootled();
    if (!enc.mRefused.empty()) nebio::LedAnimation("error", "pulse");
    LoadUi();
    enc.SendAll();
    enc.UpdateAll();
    nebmixer::Init();
    nebmixer::Enable();
}

int Nebulae::OscPort(const std::string &aBank, const std::string &aName, const NebConfig &aConfig) {
    int def = aBank == "puredata" ? kPdPort : kProgPort;
    std::string error;
    auto port = aConfig.OscPort(def, &error);
    if (port) return *port;
    NLOG(mLog, ERROR, "%s: %s", aName.c_str(), error.c_str());
    return def;
}

void Nebulae::StartBankEngine(const std::string &aBank, const std::string &aName, const NebConfig &aConfig,
                              const JackSettings &aJack) {
    std::string path = InstrumentPath(aBank, aName);
    auto &enc = static_cast<EncoderControlHandler &>(*mCHandle);
    if (aBank == "supercollider") {
        mHost.StartSclang();
        static_cast<SCControlHandler &>(enc).LoadScSynth(path);
        return;
    }
    if (!enc.mRefused.empty()) return;
    std::vector<std::string> cmd;
    if (aBank == "puredata") {
        cmd = mHost.PdCommand(path, PdAudioBufFor(aName, aConfig, aJack));
    } else {
        auto program = aConfig.Run();
        if (!program) {
            NLOG(mLog, ERROR, "%s has no run entry: nothing started", path.c_str());
            return;
        }
        cmd = {*program, "--port", std::to_string(enc.mOscPort)};
        // -z/-Z only when the .prog has them: a program that does not know
        // them is started as before.
        if (aConfig.Value("-z") || aConfig.Value("-Z")) {
            EngineBuffer buffer = EngineBufferFor(aName, aConfig, std::get<0>(aJack));
            if (aConfig.Value("-z")) cmd.insert(cmd.end(), {"-z", std::to_string(buffer.blockSize)});
            if (buffer.buffer > 0) cmd.insert(cmd.end(), {"-Z", std::to_string(buffer.buffer)});
        }
        cmd.push_back(path);
        std::error_code ec;
        if (EndsWith(*program, ".sh")) {
            cmd.insert(cmd.begin(), "sh");
        } else if (EndsWith(*program, ".py")) {
            cmd.insert(cmd.begin(), "python3");
        } else if (fs::is_regular_file(*program, ec) &&
                   (fs::status(*program, ec).permissions() & fs::perms::owner_exec) == fs::perms::none) {
            fs::permissions(*program, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                          fs::perms::others_read | fs::perms::others_exec, ec);
        }
    }
    NLOG(mLog, INFO, "Starting %s", Joined(cmd).c_str());
    if (!mHost.StartProcess(cmd)) {
        NLOG(mLog, ERROR, "Could not start %s", cmd.front().c_str());
        return;
    }
    WaitForPort(enc.mOscPort, aName);
}

// Until Pd or the program listens on its OSC port: what is sent before is
// lost (UDP), what comes after waits in the socket until it is read.
void Nebulae::WaitForPort(int aPort, const std::string &aWhat, double aTimeout) {
    double start = TheClock().Time();
    while (TheClock().Time() - start < aTimeout) {
        if (!mHost.ProcessRunning()) {
            NLOG(mLog, ERROR, "%s exited during startup", aWhat.c_str());
            return;
        }
        if (mHost.UdpPortBusy(aPort)) {
            NLOG(mLog, INFO, "%s listening after %.2f s", aWhat.c_str(), TheClock().Time() - start);
            return;
        }
        TheClock().Sleep(0.02);
    }
    NLOG(mLog, WARNING, "%s not listening on port %d after %.1f s", aWhat.c_str(), aPort, aTimeout);
}

void Nebulae::CloseEngine() {
    mCHandle->CloseSockets();
    if (mHost.ProcessRunning()) {
        NLOG(mLog, INFO, "Stopping %s", mCurrentInstr.c_str());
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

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

void NebulaeHost::WriteSystemFile(const std::string &aPath, const std::string &aText) {
    std::string err;
    if (!textfile::WriteAtomic(aPath, aText, err)) throw PyError("OSError", "cannot write " + aPath + ": " + err);
}

Nebulae::Nebulae(NebulaeHost &aHost) : mHost(aHost) {
    try {
        NLOG(mLog, INFO, "Nebulae Initializing");
        mInstrCfg = mHost.BootInstrPath();
        std::error_code ec;
        if (fs::is_regular_file(mInstrCfg, ec) && fs::file_size(mInstrCfg, ec) > 0) {
            NLOG(mLog, INFO, "Reading bootinstr.txt");
            for (std::string line : textfile::Lines(mInstrCfg)) {
                line = Strip(line);
                size_t comma = line.find(',');
                if (comma == std::string::npos) continue;
                std::string key = line.substr(0, comma), value = line.substr(comma + 1);
                value = value.substr(0, value.find(','));
                if (key == "bank") newBank = value;
                if (key == "instr") newInstr = value;
            }
        }
        bool known = std::any_of(gInstrDirs.begin(), gInstrDirs.end(),
                                 [&](const auto &aKv) { return aKv.first == newBank; });
        if (!known || newInstr.empty() || !fs::is_regular_file(InstrumentPath(newBank, newInstr), ec)) {
            if (!newBank.empty())
                NLOG(mLog, INFO, "Boot instrument %s (%s) not found", newInstr.c_str(), newBank.c_str());
            std::tie(newBank, newInstr) = FirstInstrument();
        }
        currentInstr = newInstr;
        nebmixer::Disable();
    } catch (const std::exception &e) {
        NLOG(mLog, ERROR, "Error in __init__: %s", e.what());
    }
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
    nebio::led_progress(-1);
    if (mCHandle) mFirstRun = false;
    if (mCsoundRunning) {
        Cleanup();
    } else if (mCHandle && !(aBank == "supercollider" && ScHandler())) {
        CloseEngine();
    }
    newBank = aBank;
    newInstr = aInstr;
    NLOG(mLog, INFO, "Reloading %s from %s", newInstr.c_str(), newBank.c_str());
    WriteBootInstr();
    StartBank(newBank, newInstr);
}

void Nebulae::Start(const std::string &aInstr, const std::string &aInstrBank, const std::string &aPath) {
    try {
        // On the card it is Csound's: jackd goes first, as before.
        mCsoundOnJack = TheConfigSettings().CsoundJack();
        if (!mCsoundOnJack) LeaveJack();
        NLOG(mLog, INFO, "Nebulae Starting");
        bool reset_settings_flag = currentInstr != newInstr;
        currentInstr = aInstr;
        mHost.SpillBasicInfo();
        mHost.ReloadFiles();
        mHost.SetupConductor(mOrcHandle);
        NebConfig config = NebConfig::ReadFile(aPath);
        mHost.SwitchKernel(aInstr, config);
        mOrcHandle.GenerateOrc(aInstr, aInstrBank, config);
        mConfigData = mOrcHandle.GetConfigBlock();

        std::vector<std::string> options = mCsoundOnJack ? CsoundOnJack(aInstr, config) : CsoundOnCard();
        options.push_back("--realtime");
        options.push_back("-m0");
        options.push_back("-d");
        bool started = mHost.StartCsound(options, mOrcHandle.curOrc, mOrcHandle.curSco);
        if (!started && !mCsoundOnJack) {
            // A jackd that came up after LeaveJack() (startup.sh starts one
            // early) can hold the card.
            NLOG(mLog, WARNING, "Csound did not start %s: leaving JACK, once more", aInstr.c_str());
            LeaveJack();
            started = mHost.StartCsound(options, mOrcHandle.curOrc, mOrcHandle.curSco);
        }
        if (!started) {
            NLOG(mLog, ERROR, "Csound did not start %s", aInstr.c_str());
            // The old handler's channels point into the Csound that went.
            if (mUi) mUi->controlhandler = nullptr;
            mCHandle.reset();
            std::string factory = mHost.FirmwareDir() + kFactoryInstr;
            if (aPath != factory) {
                NLOG(mLog, WARNING, "Starting the factory granular looper instead");
                newBank = "instr";
                newInstr = "a_granularlooper";
                Start(newInstr, newBank, factory);
            } else {
                nebio::led_animation("error", "pulse");
            }
            return;
        }
        mCsoundRunning = true;
        mCHandle = std::make_unique<ControlHandler>(mHost.csound(), mOrcHandle.NumFiles(), &mConfigData,
                                                    newInstr, newBank, mHost.MakeHandlerEnv());
        LoadUi();
        nebmixer::Init();
        nebmixer::Enable();
        mCHandle->UpdateAll();
        if (reset_settings_flag) {
            NLOG(mLog, INFO, "Changing Instr File -- Resetting Secondary Settings");
            mCHandle->RestoreAltToDefault();
        }
    } catch (const std::exception &e) {
        NLOG(mLog, ERROR, "Error in start(): %s", e.what());
    }
}

bool Nebulae::Step() {
    if (!mCHandle || !mUi) return true;
    if (mProfile) mProfile->Tick();
    try {
        return mCsoundRunning ? Run() : RunEngine();
    } catch (const std::exception &e) {
        NLOG(mLog, ERROR, "Error in run(): %s", e.what());
        return true;
    }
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
    mUi->reloadFlag = false;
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
    if (mUi) mUi->controlhandler = nullptr;
    mCHandle.reset();
}

// The jack line lets startup.sh start jackd (and sclang scsynth) early.
void Nebulae::WriteBootInstr(std::optional<JackSettings> aJack) {
    try {
        std::string text = "bank," + newBank + "\n" + "instr," + newInstr + "\n";
        if (aJack)
            text += "jack," + std::to_string(std::get<0>(*aJack)) + "-" + std::to_string(std::get<1>(*aJack)) +
                    "-" + std::to_string(std::get<2>(*aJack)) + "\n";
        try {
            if (textfile::Read(mInstrCfg) == text) return;
        } catch (const PyError &) {
        }
        mHost.WriteSystemFile(mInstrCfg, text);
    } catch (const std::exception &e) {
        NLOG(mLog, ERROR, "Could not write config file: %s", e.what());
    }
}

// The boot instrument stays (also when Start() falls back to the factory one).
void Nebulae::DropBootJack() {
    std::string text;
    try {
        text = textfile::Read(mInstrCfg);
    } catch (const PyError &) {
        return;
    }
    std::string kept, line;
    std::istringstream lines(text);
    while (std::getline(lines, line))
        if (line.compare(0, 5, "jack,") != 0) kept += line + "\n";
    if (kept == text) return;
    try {
        mHost.WriteSystemFile(mInstrCfg, kept);
    } catch (const std::exception &e) {
        NLOG(mLog, ERROR, "Could not write config file: %s", e.what());
    }
}

// (period, periods, rate); the rate snapped to one the card runs.
JackSettings Nebulae::JackSettingsFor(const std::string &aInstr, const NebConfig &aConfig) {
    auto read = [&](int (NebConfig::*aGet)() const, int aDef) {
        try {
            return (aConfig.*aGet)();
        } catch (const PyError &e) {
            NLOG(mLog, WARNING, "%s: %s, using %d", aInstr.c_str(), e.what(), aDef);
            return aDef;
        }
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
    try {
        mHost.SpillBasicInfo();
        LaunchBootled();
        // Csound's instance is used up: start() makes a new one.
        if (mCsoundRunning) Cleanup();
        mHost.ReloadKeeping(aBank, aName);
        mHost.SetupConductor(mOrcHandle);
        mOrcHandle.RefreshFileHandler();
        NebConfig config({});
        try {
            config = NebConfig::ReadFile(InstrumentPath(aBank, aName));
        } catch (const PyError &e) {
            NLOG(mLog, WARNING, "No nebconfig from %s: %s", aName.c_str(), e.what());
        }

        // sclang and its scsynth stay from one patch to the next, unless
        // the JACK settings change.
        bool reuse = aBank == "supercollider" && ScHandler();
        mHost.SwitchKernel(aName, config);
        JackSettings jack = JackSettingsFor(aName, config);
        auto running = mHost.RunningJack();
        if (reuse && running && *running != jack) {
            NLOG(mLog, INFO, "%s wants %s: restarting scsynth", aName.c_str(), JackUnit(jack).c_str());
            CloseEngine();
            reuse = false;
        }
        // After close_engine(), which logs the instrument it stops.
        currentInstr = aName;
        WriteBootInstr(jack);
        if (aBank != "supercollider") mHost.QuitScsynth();
        mHost.StartJack(jack);
        mHost.WaitForJackToStart();

        if (!reuse) {
            if (mUi) mUi->controlhandler = nullptr;
            mCHandle.reset();
            mConfigData = config.AsConfigBlock();
            mConfigData["output_period"] = {NumText(config.OutputPeriod())};
            int files = mOrcHandle.NumFiles();
            if (aBank == "supercollider")
                mCHandle = std::make_unique<SCControlHandler>(nullptr, files, &mConfigData, newInstr, aBank,
                                                              mHost.MakeHandlerEnv());
            else if (aBank == "puredata")
                mCHandle = std::make_unique<PDControlHandler>(nullptr, files, &mConfigData, newInstr, aBank,
                                                              OscPort(aBank, aName, config), mHost.MakeHandlerEnv());
            else
                mCHandle = std::make_unique<ProgControlHandler>(nullptr, files, &mConfigData, newInstr, aBank,
                                                                OscPort(aBank, aName, config), mHost.MakeHandlerEnv());
            mHost.HandlerCreated(*mCHandle);
        }
        auto &enc = static_cast<EncoderControlHandler &>(*mCHandle);
        enc.SetConfig(config, PagesPath(aBank, aName));
        enc.EnterNormalMode();
        if (!enc.refused.empty())
            NLOG(mLog, ERROR, "%s not started: its nebconfig block uses %s, reserved for Nebulae",
                 InstrumentPath(aBank, aName).c_str(), Joined(enc.refused).c_str());
        StartBankEngine(aBank, aName, config);
        enc.StartRawEncoders();

        KillBootled();
        if (!enc.refused.empty()) nebio::led_animation("error", "pulse");
        LoadUi();
        enc.SendAll();
        enc.UpdateAll();
        nebmixer::Init();
        nebmixer::Enable();
    } catch (const std::exception &e) {
        NLOG(mLog, ERROR, "Error in start_engine(%s): %s", aBank.c_str(), e.what());
    }
}

int Nebulae::OscPort(const std::string &aBank, const std::string &aName, const NebConfig &aConfig) {
    int def = aBank == "puredata" ? kPdPort : kProgPort;
    try {
        return aConfig.OscPort(def);
    } catch (const PyError &e) {
        NLOG(mLog, ERROR, "%s: %s", aName.c_str(), e.what());
        return def;
    }
}

void Nebulae::StartBankEngine(const std::string &aBank, const std::string &aName, const NebConfig &aConfig) {
    std::string path = InstrumentPath(aBank, aName);
    auto &enc = static_cast<EncoderControlHandler &>(*mCHandle);
    if (aBank == "supercollider") {
        mHost.StartSclang();
        static_cast<SCControlHandler &>(enc).LoadScSynth(path);
        return;
    }
    if (!enc.refused.empty()) return;
    std::vector<std::string> cmd;
    if (aBank == "puredata") {
        cmd = mHost.PdCommand(path);
    } else {
        auto program = aConfig.Run();
        if (!program) {
            NLOG(mLog, ERROR, "%s has no run entry: nothing started", path.c_str());
            return;
        }
        cmd = {*program, "--port", std::to_string(enc.oscPort), path};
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
    WaitForPort(enc.oscPort, aName);
}

// Until Pd or the program listens on its OSC port: what is sent before is
// lost (UDP), what comes after waits in the socket until it is read.
void Nebulae::WaitForPort(int aPort, const std::string &aWhat, double aTimeout) {
    double start = TheClock().time();
    while (TheClock().time() - start < aTimeout) {
        if (!mHost.ProcessRunning()) {
            NLOG(mLog, ERROR, "%s exited during startup", aWhat.c_str());
            return;
        }
        if (mHost.UdpPortBusy(aPort)) {
            NLOG(mLog, INFO, "%s listening after %.2f s", aWhat.c_str(), TheClock().time() - start);
            return;
        }
        TheClock().sleep(0.02);
    }
    NLOG(mLog, WARNING, "%s not listening on port %d after %.1f s", aWhat.c_str(), aPort, aTimeout);
}

void Nebulae::CloseEngine() {
    try {
        mCHandle->CloseSockets();
        if (mHost.ProcessRunning()) {
            NLOG(mLog, INFO, "Stopping %s", currentInstr.c_str());
            mHost.StopProcess();
        }
    } catch (const std::exception &e) {
        NLOG(mLog, ERROR, "Error in close_engine(): %s", e.what());
    }
}

std::string Nebulae::PagesPath(const std::string &aBank, const std::string &aName) {
    return InstrumentDir(aBank) + aName + kPagesExt;
}

void Nebulae::LoadUi() {
    try {
        mHost.KillBootLedProgram();
        if (!mUi) {
            TheConfigSettings().ApplyAtStart();
            mUi = std::make_unique<UserInterface>(mCHandle.get());
        } else {
            mUi->controlhandler = mCHandle.get();
            mUi->ClearAllLeDs();
        }
        mCHandle->SetInstrSelBank(newBank);
        mUi->SetCurrentInstr(newInstr);
    } catch (const std::exception &e) {
        NLOG(mLog, ERROR, "Error in loadUI(): %s", e.what());
    }
}

void Nebulae::LaunchBootled() {
    NLOG(mLog, INFO, "Starting loading LED animation");
    nebio::led_animation("loading", "rainbow");
}

void Nebulae::KillBootled() {
    NLOG(mLog, INFO, "Stopping loading LED animation");
    nebio::led_animation_stop();
}

}  // namespace neb

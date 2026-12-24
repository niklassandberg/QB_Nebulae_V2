#include "nebulae.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>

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

bool endsWith(const std::string &s, const std::string &end) {
    return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}

std::string joined(const std::vector<std::string> &words) {
    std::string out;
    for (auto &w : words) out += (out.empty() ? "" : " ") + w;
    return out;
}

// In the firmware: started when an instrument's Csound does not start.
const char *const FACTORY_INSTR = "Code/instr/a_granularlooper.instr";

std::string jackUnit(const JackSettings &s) {
    return "jack@" + std::to_string(std::get<0>(s)) + "-" + std::to_string(std::get<1>(s)) + "-" +
           std::to_string(std::get<2>(s)) + ".service";
}

}  // namespace

void NebulaeHost::writeSystemFile(const std::string &path, const std::string &text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) throw PyError("OSError", "cannot write " + path);
    f << text;
}

Nebulae::Nebulae(NebulaeHost &host_) : host(host_) {
    try {
        NLOG(log_, INFO, "Nebulae Initializing");
        instr_cfg = host.bootInstrPath();
        std::error_code ec;
        if (fs::is_regular_file(instr_cfg, ec) && fs::file_size(instr_cfg, ec) > 0) {
            NLOG(log_, INFO, "Reading bootinstr.txt");
            for (std::string line : textfile::lines(instr_cfg)) {
                line = strip(line);
                size_t comma = line.find(',');
                if (comma == std::string::npos) continue;
                std::string key = line.substr(0, comma), value = line.substr(comma + 1);
                value = value.substr(0, value.find(','));
                if (key == "bank") new_bank = value;
                if (key == "instr") new_instr = value;
            }
        }
        bool known = std::any_of(INSTR_DIRS.begin(), INSTR_DIRS.end(),
                                 [&](const auto &kv) { return kv.first == new_bank; });
        if (!known || new_instr.empty() || !fs::is_regular_file(instrumentPath(new_bank, new_instr), ec)) {
            if (!new_bank.empty())
                NLOG(log_, INFO, "Boot instrument %s (%s) not found", new_instr.c_str(), new_bank.c_str());
            std::tie(new_bank, new_instr) = firstInstrument();
        }
        currentInstr = new_instr;
        nebmixer::disable();
    } catch (const std::exception &e) {
        NLOG(log_, ERROR, "Error in __init__: %s", e.what());
    }
}

Nebulae::~Nebulae() { stop(); }

std::pair<std::string, std::string> Nebulae::firstInstrument() {
    for (const char *bank : {"instr", "supercollider", "puredata", "programs"}) {
        std::string ext = instrumentPath(bank, "").substr(instrumentDir(bank).size());
        std::vector<std::string> names;
        std::error_code ec;
        for (auto &entry : fs::directory_iterator(instrumentDir(bank), ec)) {
            std::string f = entry.path().filename().string();
            if (endsWith(f, ext) && f[0] != '.') names.push_back(f.substr(0, f.size() - ext.size()));
        }
        std::sort(names.begin(), names.end());
        if (!names.empty()) {
            NLOG(log_, INFO, "Starting %s (%s)", names[0].c_str(), bank);
            return {bank, names[0]};
        }
    }
    std::string folder = instrumentDir("instr");
    NLOG(log_, INFO, "No instrument at all: adding the granular looper");
    std::error_code ec;
    fs::create_directories(folder, ec);
    fs::copy_file(host.firmwareDir() + FACTORY_INSTR, folder + "a_granularlooper.instr",
                  fs::copy_options::overwrite_existing, ec);
    return {"instr", "a_granularlooper"};
}

bool Nebulae::isEngineBank(const std::string &bank) const {
    return bank == "supercollider" || bank == "puredata" || bank == "programs";
}

bool Nebulae::scHandler() const { return dynamic_cast<SCControlHandler *>(c_handle.get()) != nullptr; }

void Nebulae::startBank(const std::string &bank, const std::string &instr) {
    profile = std::make_unique<LoopProfile>(log_);
    if (isEngineBank(bank)) {
        start_engine(bank, instr);
        return;
    }
    start(instr, bank, instrumentPath("instr", instr));
    // run(): the secondary settings of the instrument chosen in the selector.
    if (!first_run && c_handle) c_handle->restoreAltToDefault();
}

void Nebulae::load(const std::string &bank, const std::string &instr) {
    nebmixer::disable();
    // An engine's progress bar (/neb/led/progress): the LEDs back to the UI.
    nebio::led_progress(-1);
    if (c_handle) first_run = false;
    if (csound_running) {
        cleanup();
    } else if (c_handle && !(bank == "supercollider" && scHandler())) {
        close_engine();
    }
    new_bank = bank;
    new_instr = instr;
    NLOG(log_, INFO, "Reloading %s from %s", new_instr.c_str(), new_bank.c_str());
    writeBootInstr();
    startBank(new_bank, new_instr);
}

void Nebulae::start(const std::string &instr, const std::string &instr_bank, const std::string &path) {
    try {
        leave_jack();
        NLOG(log_, INFO, "Nebulae Starting");
        bool reset_settings_flag = currentInstr != new_instr;
        currentInstr = instr;
        host.spillBasicInfo();
        host.reloadFiles();
        host.setupConductor(orc_handle);
        NebConfig config = NebConfig::readFile(path);
        host.kernelSwitch(instr, config);
        orc_handle.generate_orc(instr, instr_bank, config);
        configData = orc_handle.getConfigDict();

        std::vector<std::string> options = host.csoundAudioOptions();
        int extra = host.extraBufferFrames();
        long long big = configData.count("-B") ? pyInt(configData.at("-B").at(0)).value_or(512) : 512;
        options.push_back("-B" + std::to_string(big + extra));
        if (configData.count("-b")) {
            long long small = pyInt(configData.at("-b").at(0)).value_or(0);
            options.push_back("-b" + std::to_string(small + extra));
        }
        options.push_back("--realtime");
        options.push_back("-m0");
        options.push_back("-d");
        bool started = host.startCsound(options, orc_handle.curOrc, orc_handle.curSco);
        if (!started) {
            // A jackd that came up after leave_jack() (startup.sh starts one
            // early) can hold the card.
            NLOG(log_, WARNING, "Csound did not start %s: leaving JACK, once more", instr.c_str());
            leave_jack();
            started = host.startCsound(options, orc_handle.curOrc, orc_handle.curSco);
        }
        if (!started) {
            NLOG(log_, ERROR, "Csound did not start %s", instr.c_str());
            // The old handler's channels point into the Csound that went.
            if (ui) ui->controlhandler = nullptr;
            c_handle.reset();
            std::string factory = host.firmwareDir() + FACTORY_INSTR;
            if (path != factory) {
                NLOG(log_, WARNING, "Starting the factory granular looper instead");
                new_bank = "instr";
                new_instr = "a_granularlooper";
                start(new_instr, new_bank, factory);
            } else {
                nebio::led_animation("error", "pulse");
            }
            return;
        }
        csound_running = true;
        c_handle = std::make_unique<ControlHandler>(host.csound(), orc_handle.numFiles(), &configData,
                                                    new_instr, new_bank, host.handlerEnv());
        loadUI();
        nebmixer::init();
        nebmixer::enable();
        c_handle->updateAll();
        if (reset_settings_flag) {
            NLOG(log_, INFO, "Changing Instr File -- Resetting Secondary Settings");
            c_handle->restoreAltToDefault();
        }
    } catch (const std::exception &e) {
        NLOG(log_, ERROR, "Error in start(): %s", e.what());
    }
}

bool Nebulae::step() {
    if (!c_handle || !ui) return true;
    if (profile) profile->tick();
    try {
        return csound_running ? run() : run_engine();
    } catch (const std::exception &e) {
        NLOG(log_, ERROR, "Error in run(): %s", e.what());
        return true;
    }
}

bool Nebulae::run() {
    if (!host.csoundPlaying()) {
        NLOG(log_, INFO, "Run Loop Ending.");
        cleanup();
        NLOG(log_, INFO, "Goodbye!");
        return false;
    }
    ui->update();
    c_handle->updateAll();
    if (ui->getReloadRequest()) {
        NLOG(log_, INFO, "Received Reload Request from UI");
        std::string instr = ui->getNewInstr();
        std::string bank = c_handle->getInstrSelBank();
        ui->reload_flag = false;
        load(bank, instr);
    }
    return true;
}

bool Nebulae::run_engine() {
    c_handle->updateAll();
    ui->update();
    if (ui->getReloadRequest()) {
        NLOG(log_, INFO, "Received Reload Request from UI");
        std::string instr = ui->getNewInstr();
        std::string bank = c_handle->getInstrSelBank();
        ui->reload_flag = false;
        load(bank, instr);
    }
    return true;
}

void Nebulae::cleanup() {
    NLOG(log_, INFO, "Cleaning Up");
    host.stopCsound();
    csound_running = false;
}

void Nebulae::stop() {
    nebmixer::disable();
    if (csound_running)
        cleanup();
    else if (c_handle)
        close_engine();
    if (ui) ui->controlhandler = nullptr;
    c_handle.reset();
}

// The jack line lets startup.sh start jackd (and sclang scsynth) early.
void Nebulae::writeBootInstr(std::optional<JackSettings> jack) {
    try {
        std::string text = "bank," + new_bank + "\n" + "instr," + new_instr + "\n";
        if (jack)
            text += "jack," + std::to_string(std::get<0>(*jack)) + "-" + std::to_string(std::get<1>(*jack)) +
                    "-" + std::to_string(std::get<2>(*jack)) + "\n";
        try {
            if (textfile::read(instr_cfg) == text) return;
        } catch (const PyError &) {
        }
        host.writeSystemFile(instr_cfg, text);
    } catch (const std::exception &e) {
        NLOG(log_, ERROR, "Could not write config file: %s", e.what());
    }
}

// (period, periods, rate); the rate snapped to one the card runs.
JackSettings Nebulae::jackSettings(const std::string &instr, const NebConfig &config) {
    auto read = [&](int (NebConfig::*get)() const, int def) {
        try {
            return (config.*get)();
        } catch (const PyError &e) {
            NLOG(log_, WARNING, "%s: %s, using %d", instr.c_str(), e.what(), def);
            return def;
        }
    };
    int period = read(&NebConfig::blockSize, DEFAULT_BLOCK_SIZE);
    int periods = read(&NebConfig::nPeriods, DEFAULT_NPERIODS);
    int wished = read(&NebConfig::sampleRate, DEFAULT_SAMPLE_RATE);
    std::vector<int> rates = host.cardRates();
    int rate = *std::min_element(rates.begin(), rates.end(), [&](int a, int b) {
        return std::make_pair(std::abs(a - wished), -a) < std::make_pair(std::abs(b - wished), -b);
    });
    if (rate != wished) {
        std::string list;
        for (int r : rates) list += (list.empty() ? "" : ", ") + std::to_string(r);
        NLOG(log_, WARNING, "%s: -r %d is not possible on this card (%s): using %d", instr.c_str(), wished,
             list.c_str(), rate);
    }
    return {period, periods, rate};
}

void Nebulae::leave_jack() {
    host.quitScsynth();
    host.leaveJack();
}

// The same steps for SC, Pd and programs; only start_bank_engine is the bank's own.
void Nebulae::start_engine(const std::string &bank, const std::string &name) {
    try {
        host.spillBasicInfo();
        launch_bootled();
        // Csound's instance is used up: start() makes a new one.
        if (csound_running) cleanup();
        host.reloadKeeping(bank, name);
        host.setupConductor(orc_handle);
        orc_handle.refreshFileHandler();
        NebConfig config({});
        try {
            config = NebConfig::readFile(instrumentPath(bank, name));
        } catch (const PyError &e) {
            NLOG(log_, WARNING, "No nebconfig from %s: %s", name.c_str(), e.what());
        }

        // sclang and its scsynth stay from one patch to the next, unless
        // the JACK settings change.
        bool reuse = bank == "supercollider" && scHandler();
        host.kernelSwitch(name, config);
        JackSettings jack = jackSettings(name, config);
        auto running = host.runningJack();
        if (reuse && running && *running != jack) {
            NLOG(log_, INFO, "%s wants %s: restarting scsynth", name.c_str(), jackUnit(jack).c_str());
            close_engine();
            reuse = false;
        }
        // After close_engine(), which logs the instrument it stops.
        currentInstr = name;
        writeBootInstr(jack);
        if (bank != "supercollider") host.quitScsynth();
        host.startJack(jack);
        host.waitForJackToStart();

        if (!reuse) {
            if (ui) ui->controlhandler = nullptr;
            c_handle.reset();
            configData = config.asDict();
            configData["output_period"] = {pyRepr(config.outputPeriod())};
            int files = orc_handle.numFiles();
            if (bank == "supercollider")
                c_handle = std::make_unique<SCControlHandler>(nullptr, files, &configData, new_instr, bank,
                                                              host.handlerEnv());
            else if (bank == "puredata")
                c_handle = std::make_unique<PDControlHandler>(nullptr, files, &configData, new_instr, bank,
                                                              oscPort(bank, name, config), host.handlerEnv());
            else
                c_handle = std::make_unique<ProgControlHandler>(nullptr, files, &configData, new_instr, bank,
                                                                oscPort(bank, name, config), host.handlerEnv());
            host.handlerCreated(*c_handle);
        }
        auto &enc = static_cast<EncoderControlHandler &>(*c_handle);
        enc.setConfig(config, pagesPath(bank, name));
        enc.enterNormalMode();
        if (!enc.refused.empty())
            NLOG(log_, ERROR, "%s not started: its nebconfig block uses %s, reserved for Nebulae",
                 instrumentPath(bank, name).c_str(), joined(enc.refused).c_str());
        start_bank_engine(bank, name, config);
        enc.startRawEncoders();

        kill_bootled();
        if (!enc.refused.empty()) nebio::led_animation("error", "pulse");
        loadUI();
        enc.sendAll();
        enc.updateAll();
        nebmixer::init();
        nebmixer::enable();
    } catch (const std::exception &e) {
        NLOG(log_, ERROR, "Error in start_engine(%s): %s", bank.c_str(), e.what());
    }
}

int Nebulae::oscPort(const std::string &bank, const std::string &name, const NebConfig &config) {
    int def = bank == "puredata" ? PD_PORT : PROG_PORT;
    try {
        return config.oscPort(def);
    } catch (const PyError &e) {
        NLOG(log_, ERROR, "%s: %s", name.c_str(), e.what());
        return def;
    }
}

void Nebulae::start_bank_engine(const std::string &bank, const std::string &name, const NebConfig &config) {
    std::string path = instrumentPath(bank, name);
    auto &enc = static_cast<EncoderControlHandler &>(*c_handle);
    if (bank == "supercollider") {
        host.startSclang();
        static_cast<SCControlHandler &>(enc).loadScSynth(path);
        return;
    }
    if (!enc.refused.empty()) return;
    std::vector<std::string> cmd;
    if (bank == "puredata") {
        cmd = host.pdCommand(path);
    } else {
        auto program = config.run();
        if (!program) {
            NLOG(log_, ERROR, "%s has no run entry: nothing started", path.c_str());
            return;
        }
        cmd = {*program, "--port", std::to_string(enc.oscPort), path};
        std::error_code ec;
        if (endsWith(*program, ".sh")) {
            cmd.insert(cmd.begin(), "sh");
        } else if (endsWith(*program, ".py")) {
            cmd.insert(cmd.begin(), "python3");
        } else if (fs::is_regular_file(*program, ec) &&
                   (fs::status(*program, ec).permissions() & fs::perms::owner_exec) == fs::perms::none) {
            fs::permissions(*program, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                          fs::perms::others_read | fs::perms::others_exec, ec);
        }
    }
    NLOG(log_, INFO, "Starting %s", joined(cmd).c_str());
    if (!host.startProcess(cmd)) {
        NLOG(log_, ERROR, "Could not start %s", cmd.front().c_str());
        return;
    }
    wait_for_port(enc.oscPort, name);
}

// Until Pd or the program listens on its OSC port: what is sent before is
// lost (UDP), what comes after waits in the socket until it is read.
void Nebulae::wait_for_port(int port, const std::string &what, double timeout) {
    double start = clock().time();
    while (clock().time() - start < timeout) {
        if (!host.processRunning()) {
            NLOG(log_, ERROR, "%s exited during startup", what.c_str());
            return;
        }
        if (host.udpPortBusy(port)) {
            NLOG(log_, INFO, "%s listening after %.2f s", what.c_str(), clock().time() - start);
            return;
        }
        clock().sleep(0.02);
    }
    NLOG(log_, WARNING, "%s not listening on port %d after %.1f s", what.c_str(), port, timeout);
}

void Nebulae::close_engine() {
    try {
        c_handle->closeSockets();
        if (host.processRunning()) {
            NLOG(log_, INFO, "Stopping %s", currentInstr.c_str());
            host.stopProcess();
        }
    } catch (const std::exception &e) {
        NLOG(log_, ERROR, "Error in close_engine(): %s", e.what());
    }
}

std::string Nebulae::pagesPath(const std::string &bank, const std::string &name) {
    return instrumentDir(bank) + name + PAGES_EXT;
}

void Nebulae::loadUI() {
    try {
        host.killBootLedProgram();
        if (!ui) {
            configSettings().applyAtStart();
            ui = std::make_unique<UserInterface>(c_handle.get());
        } else {
            ui->controlhandler = c_handle.get();
            ui->clearAllLEDs();
        }
        c_handle->setInstrSelBank(new_bank);
        ui->setCurrentInstr(new_instr);
    } catch (const std::exception &e) {
        NLOG(log_, ERROR, "Error in loadUI(): %s", e.what());
    }
}

void Nebulae::launch_bootled() {
    NLOG(log_, INFO, "Starting loading LED animation");
    nebio::led_animation("loading", "rainbow");
}

void Nebulae::kill_bootled() {
    NLOG(log_, INFO, "Stopping loading LED animation");
    nebio::led_animation_stop();
}

}  // namespace neb

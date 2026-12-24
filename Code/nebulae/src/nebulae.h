// nebulae.py: the main program. Starts the instrument of a bank (Csound in
// this process, SuperCollider, Pd or a program in their own), runs the
// handler and the UI, and starts the next one the instr selector chooses.
// What only the machine knows (the Pi's JACK, ALSA, systemd and stick, or the
// simulator's panel and folders) is a NebulaeHost.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "classlogger.h"
#include "conductor.h"
#include "controlhandler.h"
#include "loopprofile.h"
#include "nebconfig.h"
#include "ui.h"

namespace neb {

// (period, periods, rate) of jackd.
using JackSettings = std::tuple<int, int, int>;

class NebulaeHost {
public:
    virtual ~NebulaeHost() = default;

    // Csound in this process: the options are nebulae.py's without the audio
    // device, csoundAudioOptions() adds those.
    virtual std::vector<std::string> csoundAudioOptions() = 0;
    // Frames added to the instrument's -b and -B, for a sound card slower than the Pi's.
    virtual int extraBufferFrames() { return 0; }
    virtual bool startCsound(const std::vector<std::string> &options, const std::string &orc,
                             const std::string &sco) = 0;
    virtual Csound *csound() = 0;
    // The performance thread runs (pt.status() == 0).
    virtual bool csoundPlaying() = 0;
    virtual void stopCsound() = 0;

    // Pd or a program in a process of its own.
    virtual std::vector<std::string> pdCommand(const std::string &patch) = 0;
    virtual bool startProcess(const std::vector<std::string> &command) = 0;
    virtual bool processRunning() = 0;
    // terminate(), after 4 s kill().
    virtual void stopProcess() = 0;
    // Some process listens on this UDP port.
    virtual bool udpPortBusy(int port) = 0;

    // Before an SC instrument: the Pi's sclang is a service.
    virtual void startSclang() {}
    // A scsynth on a jackd that goes would never come back.
    virtual void quitScsynth() {}
    // The new handler, before it starts its engine.
    virtual void handlerCreated(ControlHandler &) {}

    // JACK of the SC and Pd banks; the Pi's only.
    virtual std::vector<int> cardRates() { return {DEFAULT_SAMPLE_RATE}; }
    virtual std::optional<JackSettings> runningJack() { return std::nullopt; }
    virtual void startJack(const JackSettings &) {}
    virtual void waitForJackToStart() {}
    // Csound opens the card itself.
    virtual void leaveJack() {}

    // logger.py: system data, CPU temperature and memory into the Pi's logs.
    virtual void spillBasicInfo() {}
    // The Pi's stick (fileloader.py) and kernel switch.
    virtual void reloadFiles() {}
    virtual void reloadKeeping(const std::string &, const std::string &) {}
    virtual void kernelSwitch(const std::string &, const NebConfig &) {}
    virtual void killBootLedProgram() {}

    virtual std::string bootInstrPath() = 0;
    // The repository: Code/instr/a_granularlooper.instr when there is no instrument.
    virtual std::string firmwareDir() { return "/home/alarm/QB_Nebulae_V2/"; }
    // The Pi remounts its file system writable around it.
    virtual void writeSystemFile(const std::string &path, const std::string &text);
    // Before each start: where the audio files are.
    virtual void setupConductor(Conductor &) {}
    virtual HandlerEnv handlerEnv() { return HandlerEnv(); }
};

class Nebulae {
public:
    explicit Nebulae(NebulaeHost &host);
    ~Nebulae();

    // start_and_run() without the loop: the bank's start.
    void startBank(const std::string &bank, const std::string &instr);
    // One pass of run() / run_engine(), the reload included; false: Csound
    // ended without a reload, the program ends.
    bool step();
    // A reload: the running engine goes (sclang stays for an SC
    // instrument), the boot instrument is written, the new one starts.
    void load(const std::string &bank, const std::string &instr);
    // The engine exits; load() starts one again.
    void stop();

    ControlHandler *handler() { return c_handle.get(); }
    UserInterface *userInterface() { return ui.get(); }

    std::string new_bank, new_instr, currentInstr;

private:
    std::pair<std::string, std::string> firstInstrument();
    void start(const std::string &instr, const std::string &instr_bank, const std::string &path);
    void start_engine(const std::string &bank, const std::string &name);
    bool run();
    bool run_engine();
    void cleanup();
    void writeBootInstr(std::optional<JackSettings> jack = std::nullopt);
    JackSettings jackSettings(const std::string &instr, const NebConfig &config);
    void leave_jack();
    void start_bank_engine(const std::string &bank, const std::string &name, const NebConfig &config);
    void wait_for_port(int port, const std::string &what, double timeout = 5.0);
    int oscPort(const std::string &bank, const std::string &name, const NebConfig &config);
    void close_engine();
    std::string pagesPath(const std::string &bank, const std::string &name);
    void loadUI();
    void launch_bootled();
    void kill_bootled();
    bool isEngineBank(const std::string &bank) const;
    bool scHandler() const;

    NebulaeHost &host;
    Conductor orc_handle;
    // The handler keeps the block it was made with.
    ConfigBlock configData;
    std::unique_ptr<ControlHandler> c_handle;
    std::unique_ptr<UserInterface> ui;
    std::unique_ptr<LoopProfile> profile;
    std::string instr_cfg;
    bool first_run = true;
    bool csound_running = false;
    Logger log_{"Nebulae"};
};

}  // namespace neb

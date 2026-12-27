// The main program. Starts the instrument of a bank (Csound in
// this process, SuperCollider, Pd or a program in their own), runs the
// handler and the UI, and starts the next one the instr selector chooses.
// What only the machine knows (the Pi's JACK, ALSA, systemd and stick, or the
// instrument tester's panel and folders) is a NebulaeHost.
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

    // Csound in this process: its options without the audio
    // device, CsoundAudioOptions() adds those.
    virtual std::vector<std::string> CsoundAudioOptions() = 0;
    // The same through JACK (config csound_jack); a host without JACK keeps its own.
    virtual std::vector<std::string> CsoundJackOptions() { return CsoundAudioOptions(); }
    // Frames added to the instrument's -b and -B, for a sound card slower than the Pi's.
    virtual int ExtraBufferFrames() { return 0; }
    virtual bool StartCsound(const std::vector<std::string> &aOptions, const std::string &aOrc,
                             const std::string &aSco) = 0;
    virtual Csound *GetCsound() = 0;
    // The performance thread runs (pt.status() == 0).
    virtual bool CsoundPlaying() = 0;
    virtual void StopCsound() = 0;

    // Pd or a program in a process of its own.
    // aAudioBufMs: Pd's own buffer (-audiobuf); 0: Pd computes in JACK's callback.
    virtual std::vector<std::string> PdCommand(const std::string &aPatch, int aAudioBufMs) = 0;
    virtual bool StartProcess(const std::vector<std::string> &aCommand) = 0;
    virtual bool ProcessRunning() = 0;
    // terminate(), after 4 s kill().
    virtual void StopProcess() = 0;
    // Some process listens on this UDP port.
    virtual bool UdpPortBusy(int aPort) = 0;

    // Before an SC instrument: the Pi's sclang is a service.
    virtual void StartSclang() {}
    // A scsynth on a jackd that goes would never come back.
    virtual void QuitScsynth() {}
    // The new handler, before it starts its engine.
    virtual void HandlerCreated(ControlHandler &) {}

    // JACK of the SC and Pd banks; the Pi's only.
    virtual std::vector<int> CardRates() { return {kDefaultSampleRate}; }
    virtual std::optional<JackSettings> RunningJack() { return std::nullopt; }
    virtual void StartJack(const JackSettings &) {}
    // jackd's options beyond period-periods-rate (live::JackEnvironment, empty:
    // the unit's own); a change restarts a running jackd at the next StartJack.
    virtual void SetJackOptions(const std::string &) {}
    virtual void WaitForJackToStart() {}
    // JACK stops: Csound opens the card itself (csound_jack off).
    virtual void LeaveJack() {}

    // System data, CPU temperature and memory into the Pi's logs.
    virtual void SpillBasicInfo() {}
    // The Pi's stick (fileloader) and kernel switch.
    virtual void ReloadFiles() {}
    virtual void ReloadKeeping(const std::string &, const std::string &) {}
    virtual void SwitchKernel(const std::string &, const NebConfig &) {}
    virtual void KillBootLedProgram() {}

    virtual std::string BootInstrPath() = 0;
    // The repository: Code/instr/a_granularlooper.instr when there is no instrument.
    virtual std::string FirmwareDir() { return "/home/alarm/QB_Nebulae_V2/"; }
    // The Pi remounts its file system writable around it.
    // False and aError when it could not be written.
    virtual bool WriteSystemFile(const std::string &aPath, const std::string &aText, std::string &aError);
    // Before each start: where the audio files are.
    virtual void SetupConductor(Conductor &) {}
    virtual HandlerEnv MakeHandlerEnv() { return HandlerEnv(); }
};

class Nebulae {
public:
    explicit Nebulae(NebulaeHost &aHost);
    ~Nebulae();

    // start_and_run() without the loop: the bank's start.
    void StartBank(const std::string &aBank, const std::string &aInstr);
    // One pass of Run() / RunEngine(), the reload included; false: Csound
    // ended without a reload, the program ends.
    bool Step();
    // A reload: the running engine goes (sclang stays for an SC
    // instrument), the boot instrument is written, the new one starts.
    void Load(const std::string &aBank, const std::string &aInstr);
    // The engine exits; load() starts one again.
    void Stop();

    ControlHandler *Handler() { return mCHandle.get(); }
    UserInterface *GetUserInterface() { return mUi.get(); }

    std::string mNewBank, mNewInstr, mCurrentInstr;

private:
    std::pair<std::string, std::string> FirstInstrument();
    void Start(const std::string &aInstr, const std::string &aInstrBank, const std::string &aPath);
    void StartEngine(const std::string &aBank, const std::string &aName);
    bool Run();
    bool RunEngine();
    void TakeReloadRequest();  // a new instrument chosen in the instr selector
    void Cleanup();
    void WriteBootInstr(std::optional<JackSettings> aJack = std::nullopt,
                        std::optional<EngineBuffer> aSc = std::nullopt);
    // -z and -Z (scsynth, a program), checked against JACK's period.
    EngineBuffer EngineBufferFor(const std::string &aInstr, const NebConfig &aConfig, int aPeriod);
    // -audiobuf in ms, checked against JACK's period; 0: -callback.
    int PdAudioBufFor(const std::string &aInstr, const NebConfig &aConfig, const JackSettings &aJack);
    // Removes bootinstr.txt's jack line (startup.sh's early jackd).
    void DropBootJack();
    JackSettings JackSettingsFor(const std::string &aInstr, const NebConfig &aConfig);
    void LeaveJack();
    // Csound's audio options with -b and -B: on the card or through JACK
    // (config csound_jack, read at each start).
    std::vector<std::string> CsoundOnCard();
    std::vector<std::string> CsoundOnJack(const std::string &aInstr, const NebConfig &aConfig);
    bool mCsoundOnJack = false;
    void StartBankEngine(const std::string &aBank, const std::string &aName, const NebConfig &aConfig,
                         const JackSettings &aJack);
    void WaitForPort(int aPort, const std::string &aWhat, double aTimeout = 5.0);
    int OscPort(const std::string &aBank, const std::string &aName, const NebConfig &aConfig);
    void CloseEngine();
    std::string PagesPath(const std::string &aBank, const std::string &aName);
    void LoadUi();
    void LaunchBootled();
    void KillBootled();
    bool IsEngineBank(const std::string &aBank) const;
    bool ScHandler() const;

    NebulaeHost &mHost;
    Conductor mOrcHandle;
    // The handler keeps the block it was made with.
    ConfigBlock mConfigData;
    std::unique_ptr<ControlHandler> mCHandle;
    std::unique_ptr<UserInterface> mUi;
    std::unique_ptr<LoopProfile> mProfile;
    std::string mInstrCfg;
    bool mFirstRun = true;
    bool mCsoundRunning = false;
    Logger mLog{"Nebulae"};
};

}  // namespace neb

// What only the machine knows (the Pi's JACK, ALSA, systemd and stick, or the
// instrument tester's panel and folders), for the main program and its engines.
#pragma once

#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "config/nebconfig.h"
#include "controls/controlhandler.h"
#include "enginemix/enginemix.h"

namespace neb {

class Conductor;

// (period, periods, rate) of jackd.
using JackSettings = std::tuple<int, int, int>;

// How an instrument's engine plays: straight on the card, or through JACK.
enum class AudioApi { Alsa, Jack };

// The machine's audio as the engines need it: each writes it in its own
// flags (Csound -iadc/-odac/-+rtaudio, Pd -alsa/-jack, scsynth -H).
struct AudioDevice {
    // "alsa", "jack", or a host's own audio (the tester's "winmm"; empty: the
    // system's default).
    std::string api;
    // ALSA: the card ("hw:0,0"); empty: the default.
    std::string card;
    // JACK: the card's ports, without their number ("system:capture_").
    std::string capture, playback;
    // Frames added to an engine's buffer, for a card slower than the Pi's.
    int extraFrames = 0;
};

class NebulaeHost {
public:
    virtual ~NebulaeHost() = default;

    // The audio of this machine for aApi (a host without JACK gives its own).
    virtual AudioDevice Audio(AudioApi aApi) = 0;
    // Csound in this process, with its options (the engine's).
    virtual bool StartCsound(const std::vector<std::string> &aOptions, const std::string &aOrc,
                             const std::string &aSco) = 0;
    virtual Csound *GetCsound() = 0;
    // The performance thread runs (pt.status() == 0).
    virtual bool CsoundPlaying() = 0;
    virtual void StopCsound() = 0;
    // Live mode: the instance stays for the next instrument, silent and empty
    // (CsoundLib::SoftReset); the next one compiles into it. False: not
    // possible here, StopCsound() and StartCsound() instead.
    virtual bool SoftResetCsound(const std::vector<std::string> &, int, int) { return false; }
    virtual bool CompileCsound(const std::string &, const std::string &) { return false; }
    // The started instrument's init is done (CsoundLib::Ready); true where
    // nothing reports it.
    virtual bool CsoundReady() { return true; }

    // Pd or a program in a process of its own.
    // aAudioFlags: the engine's (-jack -audiobuf 3, -alsa ...).
    virtual std::vector<std::string> PdCommand(const std::string &aPatch,
                                               const std::vector<std::string> &aAudioFlags) = 0;
    virtual bool StartProcess(const std::vector<std::string> &aCommand) = 0;
    virtual bool ProcessRunning() = 0;
    // terminate(), after 4 s kill().
    virtual void StopProcess() = 0;
    // Pd asked to exit, so it leaves JACK cleanly; then as StopProcess().
    virtual void StopPd() { StopProcess(); }
    // Some process listens on this UDP port.
    virtual bool UdpPortBusy(int aPort) = 0;

    // Before an SC instrument: the Pi's sclang is a service.
    virtual void StartSclang() {}
    // A scsynth on a jackd that goes would never come back.
    virtual void QuitScsynth() {}
    // scsynth's own buffer (-Z) without a restart (/cmd nebOwnBuffer); false:
    // not done (an scsynth without it, or it refused): restart it instead.
    virtual bool SetScsynthBuffer(int) { return false; }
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
    // JACK stops: the engine opens the card itself (AudioApi::Alsa).
    virtual void LeaveJack() {}
    // The engines' mix on JACK (enginemix.h); nullptr: none.
    virtual EngineMix *Mix() { return nullptr; }

    // System data, CPU temperature and memory into the Pi's logs.
    virtual void SpillBasicInfo() {}
    // The Pi's stick (fileloader) and kernel switch.
    virtual void ReloadFiles() {}
    virtual void ReloadKeeping(const std::string &, const std::string &) {}
    virtual void SwitchKernel(const std::string &, const NebConfig &) {}
    virtual void KillBootLedProgram() {}
    // After an engine of aBank started (an engine that cannot set its own
    // threads' priority gets it here, once).
    virtual void EngineStarted(const std::string &) {}

    virtual std::string BootInstrPath() = 0;
    // The repository: Code/instr/a_granularlooper.instr when there is no instrument.
    virtual std::string FirmwareDir() { return "/home/alarm/QB_Nebulae_V2/"; }
    // The Pi remounts its file system writable around it.
    // False and aError when it could not be written.
    virtual bool WriteSystemFile(const std::string &aPath, const std::string &aText,
                                 std::string &aError);
    // Before each start: where the audio files are.
    virtual void SetupConductor(Conductor &) {}
    virtual HandlerEnv MakeHandlerEnv() { return HandlerEnv(); }
};

}  // namespace neb

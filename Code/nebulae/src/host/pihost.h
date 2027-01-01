// The Pi's answers to what the main program (nebulae.cpp) asks the machine:
// Csound on the card through ALSA or through JACK, JACK units of systemd for
// the other engines, sclang
// as a service, the stick, the kernel switch, the logs. The Pi only.
#pragma once

#include <sys/types.h>

#include <memory>

#include "enginemix/jackenginemix.h"
#include "engines/computepriority.h"
#include "engines/csoundlib.h"
#include "host/fileloader.h"
#include "nebulae.h"
#include "util/classlogger.h"
#include "util/logger.h"
#include "util/wavewriter.h"

namespace neb {

// The WAV writer's stick: the FileLoader's.
class FileLoaderStick : public UsbStick {
public:
    void Mount() override { mLoader.Mount(); }
    void Umount() override { mLoader.Umount(); }
    bool IsUsbMounted() override { return mLoader.IsUsbMounted(); }

private:
    FileLoader mLoader;
};

class PiHost : public NebulaeHost {
public:
    PiHost();

    AudioDevice Audio(AudioApi aApi) override;
    bool StartCsound(const std::vector<std::string> &aOptions, const std::string &aOrc,
                     const std::string &aSco) override;
    Csound *GetCsound() override { return &mCsound; }
    bool CsoundPlaying() override { return mCsound.Performing(); }
    void StopCsound() override { mCsound.Stop(); }
    bool SoftResetCsound(const std::vector<std::string> &aInstruments, int aFirstKept, int aKept) override {
        return mCsound.SoftReset(aInstruments, aFirstKept, aKept);
    }
    bool CompileCsound(const std::string &aOrc, const std::string &aSco) override {
        return mCsound.Compile(aOrc, aSco);
    }
    bool CsoundReady() override { return mCsound.Ready(); }

    std::vector<std::string> PdCommand(const std::string &aPatch,
                                       const std::vector<std::string> &aAudioFlags) override;
    bool StartProcess(const std::vector<std::string> &aCommand) override;
    bool ProcessRunning() override;
    void StopProcess() override;
    void StopPd() override;
    bool UdpPortBusy(int aPort) override;

    void QuitScsynth() override;
    bool SetScsynthBuffer(int aFrames) override;

    std::vector<int> CardRates() override;
    std::optional<JackSettings> RunningJack() override;
    void SetJackOptions(const std::string &aEnv) override;
    void StartJack(const JackSettings &aSettings) override;
    void WaitForJackToStart() override;
    void LeaveJack() override;
    EngineMix *Mix() override { return &mMix; }

    void SpillBasicInfo() override { mLogger.SpillBasicInfo(); }
    void ReloadFiles() override;
    void ReloadKeeping(const std::string &aBank, const std::string &aName) override;
    void SwitchKernel(const std::string &aInstr, const NebConfig &aConfig) override;
    void KillBootLedProgram() override;
    void EngineStarted(const std::string &aBank) override;

    std::string BootInstrPath() override { return "/home/alarm/QB_Nebulae_V2/Code/config/bootinstr.txt"; }
    bool WriteSystemFile(const std::string &aPath, const std::string &aText, std::string &aError) override;
    // The record buffer's WAV writer.
    HandlerEnv MakeHandlerEnv() override;

private:
    void SetRealtime();
    void StopJack();
    void WaitForJackToDie();

    CsoundLib mCsound;
    JackEngineMix mMix;
    FileLoaderStick mStick;
    std::unique_ptr<WaveWriter> mWriter;
    NebLogger mLogger;
    pid_t mEngine = -1;
    bool mCsoundOnJack = false;
    // SetJackOptions wrote other options than the running jackd has.
    bool mJackOptionsChanged = false;
    Logger mLog{"Nebulae"};
};

}  // namespace neb

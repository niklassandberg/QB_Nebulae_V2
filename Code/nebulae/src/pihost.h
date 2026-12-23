// The Pi's answers to what the main program (nebulae.cpp) asks the machine:
// Csound on the card through ALSA, JACK units of systemd for SC and Pd, sclang
// as a service, the stick, the kernel switch, the logs. The Pi only.
#pragma once

#include <sys/types.h>

#include <memory>

#include "classlogger.h"
#include "csoundlib.h"
#include "fileloader.h"
#include "logger.h"
#include "nebulae.h"
#include "wavewriter.h"

namespace neb {

// wavewriter.py's stick: fileloader.FileLoader.
class FileLoaderStick : public UsbStick {
public:
    void mount() override { loader_.mount(); }
    void umount() override { loader_.umount(); }
    bool isUSBMounted() override { return loader_.isUSBMounted(); }

private:
    FileLoader loader_;
};

class PiHost : public NebulaeHost {
public:
    PiHost();

    std::vector<std::string> csoundAudioOptions() override;
    bool startCsound(const std::vector<std::string> &options, const std::string &orc,
                     const std::string &sco) override;
    Csound *csound() override { return &csound_; }
    bool csoundPlaying() override { return csound_.performing(); }
    void stopCsound() override { csound_.stop(); }

    std::vector<std::string> pdCommand(const std::string &patch) override;
    bool startProcess(const std::vector<std::string> &command) override;
    bool processRunning() override;
    void stopProcess() override;
    bool udpPortBusy(int port) override;

    void quitScsynth() override;

    std::vector<int> cardRates() override;
    std::optional<JackSettings> runningJack() override;
    void startJack(const JackSettings &settings) override;
    void waitForJackToStart() override;
    void leaveJack() override;

    void spillBasicInfo() override { logger_.spill_basic_info(); }
    void reloadFiles() override;
    void reloadKeeping(const std::string &bank, const std::string &name) override;
    void kernelSwitch(const std::string &instr, const NebConfig &config) override;
    void killBootLedProgram() override;

    std::string bootInstrPath() override { return "/home/alarm/QB_Nebulae_V2/Code/config/bootinstr.txt"; }
    void writeSystemFile(const std::string &path, const std::string &text) override;
    // The record buffer's WAV writer, as controlhandler.py makes its own.
    HandlerEnv handlerEnv() override;

private:
    void setRealtime();
    void stopJack();
    void waitForJackToDie();

    CsoundLib csound_;
    FileLoaderStick stick_;
    std::unique_ptr<WaveWriter> writer_;
    NebLogger logger_;
    pid_t engine_ = -1;
    Logger log_{"Nebulae"};
};

}  // namespace neb

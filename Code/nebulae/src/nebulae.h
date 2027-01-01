// The main program. Starts the instrument of a bank (Csound in
// this process, SuperCollider, Pd or a program in their own), runs the
// handler and the UI, and starts the next one the instr selector chooses.
// What only the machine knows is a NebulaeHost (nebulaehost.h); the banks'
// engines are Engines (engine.h), the same steps for all (StartEngine).
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "config/bootinstr.h"
#include "config/nebconfig.h"
#include "controls/controlhandler.h"
#include "enginemix/enginefader.h"
#include "engines/conductor.h"
#include "engines/engineoptions.h"
#include "engines/engineset.h"
#include "host/nebulaehost.h"
#include "ui/loopprofile.h"
#include "ui/ui.h"
#include "util/classlogger.h"

namespace neb {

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
    // bootinstr.txt for the chosen instrument as it plays with the settings
    // now, before a restart (UserInterface::mBeforeRestart): a setting that
    // needs one (live mode, run_as_jack) then starts the boot's early engines
    // on the same audio, in both directions.
    void WriteBootInstr();

    ControlHandler *Handler() { return mCHandle.get(); }
    UserInterface *GetUserInterface() { return mUi.get(); }

    std::string mNewBank, mNewInstr, mCurrentInstr;

private:
    // How an instrument plays with the settings now; the start and
    // bootinstr.txt both take it from AudioFor().
    struct Audio {
        AudioApi api;
        AudioDevice device;
        JackSettings jack;
        std::optional<EngineBuffer> sc;  // the SC bank's server options
    };
    // Through JACK in live mode, by the setting and for an engine without
    // ALSA, else on the card; aConfig after live::Apply.
    Audio AudioFor(const std::string &aBank, const std::string &aName, const Engine &aEngine,
                   const NebConfig &aConfig);
    void WriteBootInstr(const std::string &aBank, const std::string &aInstr, const Audio &aAudio);
    std::pair<std::string, std::string> FirstInstrument();
    // aPath: the instrument's file, empty: the bank's (InstrumentPath).
    void StartEngine(const std::string &aBank, const std::string &aName, const std::string &aPath = "");
    void TakeReloadRequest();  // a new instrument chosen in the instr selector
    // The fade in at the engine's first sound, which the mix detects.
    void WaitForSound(MixSlot aSlot, const std::string &aWhat);
    void TakeSoundStart();
    // The running instrument goes: aStop, its engine too (else Release()).
    void CloseEngine(bool aStop = false);
    std::string PagesPath(const std::string &aBank, const std::string &aName);
    void LoadUi();
    void LaunchBootled();
    void KillBootled();
    bool ScHandler() const;
    // The running engine's input of the engines' mix.
    MixSlot RunningSlot() const;

    NebulaeHost &mHost;
    Logger mLog{"Nebulae"};
    BootInstr mBootInstr;
    EngineOptions mOptions;
    Conductor mOrcHandle;
    EngineSet mEngines;
    EngineFader mFader;
    // The instrument chosen (a fallback that runs instead is not): what
    // WriteBootInstr() writes.
    std::string mChosenBank, mChosenInstr;
    // The engine of the running handler; nullptr: none. mApi: how it plays.
    Engine *mEngine = nullptr;
    AudioApi mApi = AudioApi::Jack;
    // The handler keeps the block it was made with.
    ConfigBlock mConfigData;
    std::unique_ptr<ControlHandler> mCHandle;
    std::unique_ptr<UserInterface> mUi;
    std::unique_ptr<LoopProfile> mProfile;
    // Until the engine sounds or live_fadein_timeout passed: no fade in yet.
    bool mSoundStartPending = false;
    double mSoundStartBegin = 0.0, mSoundStartDeadline = 0.0;
    MixSlot mSoundStartSlot = MixSlot::kCsound;
    std::string mSoundStartWhat;
};

}  // namespace neb

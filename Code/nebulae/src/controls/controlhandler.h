// All ControlChannels of an instrument, the modes (normal,
// secondary controls, instr selector) and the Csound bank's main-loop pass.
#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "config/settings.h"
#include "controls/buttoncombos.h"
#include "controls/control.h"
#include "controls/inputs.h"
#include "host/nebio_api.h"
#include "util/classlogger.h"
#include "util/wavewriter.h"

namespace neb {

// The modes of the controls: the Csound instrument's, an engine's (SC, Pd, a
// program), the secondary controls, the instr selector.
enum class ControlMode { Normal, Secondary, InstrSelector, SuperCollider, PureData, Programs };
// As in the log lines and the tests' traces: "normal", "secondary controls", ...
const char *ModeName(ControlMode aMode);
inline bool IsEngineMode(ControlMode aMode) {
    return aMode == ControlMode::SuperCollider || aMode == ControlMode::PureData || aMode == ControlMode::Programs;
}

extern const std::vector<std::string> kDigitalControls;

constexpr int kFreezeGatePin = 4;
constexpr int kResetGatePin = 25;
constexpr int kNextGatePin = 23;
constexpr int kRecordGatePin = 24;
constexpr double kInputLevel0Db = 23;
constexpr double kInputLevelMax = 32;

// What production takes as it is and the tests replace.
struct HandlerEnv {
    std::string settingsDir = "/home/alarm/QB_Nebulae_V2/Code/config/";
    WaveWriter *writer = nullptr;  // the record buffer's WAV writer
    // Runs the WAV writing; empty: a thread of its own.
    std::function<void(const std::function<void()> &)> runWorker;
};

class ControlHandler {
public:
    // configData: the nebconfig block (key -> list of str), nullptr: none.
    ControlHandler(Csound *aCsound, int aNumberFiles, const ConfigBlock *aConfigData,
                   std::string aInstr = "a_granularlooper", std::string aBank = "instr", HandlerEnv aEnv = HandlerEnv());
    virtual ~ControlHandler();
    ControlHandler(const ControlHandler &) = delete;
    ControlHandler &operator=(const ControlHandler &) = delete;

    // A handler made before its Csound runs: every channel into this one.
    virtual void AttachCsound(Csound *aCsound);
    virtual bool IsRaw(std::string_view) { return false; }
    int InputClipCount();

    void SetValue(std::string_view aName, double aValue) { Channel(aName).SetValue(aValue); }
    void SetAltValue(std::string_view aName, double aValue) { AltChannel(aName).SetValue(aValue); }
    double GetValue(std::string_view aName) { return Channel(aName).GetValue(); }
    double GetAltValue(std::string_view aName) { return AltChannel(aName).GetValue(); }
    double GetLedValue(std::string_view aName) { return Channel(aName).GetLedValue(); }
    double GetAltLedValue(std::string_view aName) { return AltChannel(aName).GetLedValue(); }
    std::optional<double> GetStaticVal(std::string_view aName) { return Channel(aName).GetStaticVal(); }
    std::optional<double> GetAltStaticVal(std::string_view aName) { return AltChannel(aName).GetStaticVal(); }
    double GetInstrValue(std::string_view aName) { return InstrChannel(aName).GetValue(); }
    void UpdateChannel(std::string_view aName) { Channel(aName).Update(); }
    void UpdateAltChannel(std::string_view aName) { AltChannel(aName).Update(); }

    long long GetInstrSelIdx() const { return mInstrSelIdx; }
    std::string GetInstrSelBank() const { return mInstrSelBank; }
    long long GetInstrSelOffset() const { return mInstrSelOffset; }
    void SetInstrSelIdx(long long aIdx) { mInstrSelIdx = aIdx; }
    void SetInstrSelBank(const std::string &aBank) { mInstrSelBank = aBank; }
    void SetInstrSelOffset(long long aOffset) { mInstrSelOffset = aOffset; }
    void SetInstrSelNumFiles(long long aNumfiles) { mInstrSelNumfiles = aNumfiles; }
    void SetCurrentInstr(const std::string &aName) { mCurrentInstr = aName; }
    ControlMode Mode() const { return mControlMode; }

    virtual void CloseSockets() {}
    virtual void EnterNormalMode();
    // The mode of an engine outside Csound (puredata, supercollider,
    // programs): Csound muted, the secondary controls back, values saved.
    virtual void EnterEngineMode(ControlMode aMode);
    // Everything of the instrument, at every mode change and before a
    // restart: subclasses add theirs (pages, the engine's own values).
    virtual void SaveInstrument();
    virtual void EnterSecondaryMode();
    virtual void EnterInstrSelMode();
    void ResistNormalSettings();
    void ResistSecondarySettings();
    void RestoreAltToDefault();
    // The codec's input level in ticks, 0-32 (23 = 0 dB), saved with the
    // instrument (input_level); the mixer gets it in updateAll.
    void SetInputLevel(double aTicks);
    void ApplyInputLevel();
    // The layers of the button combinations (buttoncombos.h): source alone is
    // the secondary controls, then Nebulae's combination (config button_combo),
    // the instr selector's (selector_combo: opens it at once), the file edits
    // (file held + reset, source or freeze), an instrument's from
    // kLayerInstrument on.
    static constexpr int kLayerSecondary = 0, kLayerNebulae = 1, kLayerSelector = 2, kLayerInstrument = 100;
    static constexpr int kLayerFileReset = 3, kLayerFileSource = 4, kLayerFileFreeze = 5;
    static bool IsFileEdit(int aLayer) { return aLayer >= kLayerFileReset && aLayer <= kLayerFileFreeze; }
    int ComboLayer() const { return mComboStack.ActiveLayer(); }
    bool ComboHeld() const { return ComboLayer() == kLayerNebulae; }
    // Each pass, before the channels: the stack from the buttons, its buttons
    // hidden from their normal job, first buttons' presses given back.
    void UpdateButtonCombo();
    bool GetEndOfLoopState() const { return mEolState; }
    void HandleEndOfLoop();
    void HandleRecordStatus();
    bool GetEditFunctionFlag(std::string_view aName) const;
    void ClearEditFunctionFlag(std::string_view aName);
    void SetEditFunctionFlag(std::string_view aName);
    void CountUpdateAll();  // logged every 10 s at log level STATS
    // The secondary controls: open when source alone has been held 175 ms.
    void UpdateSecondary();
    void UpdateSourceState();
    void UpdateInstrSelector();
    virtual void UpdateAll();
    void PrintAllControls();
    void PrintAllControlsVerbose();
    void WriteBufferToAudioFile();

    // An unknown name: NEB_ASSERT.
    ControlChannel &Channel(std::string_view aName);
    ControlChannel &AltChannel(std::string_view aName);
    ControlChannel &InstrChannel(std::string_view aName);

    std::vector<ControlChannel *> mChannels, mAltchannels, mInstrSelControls;
    // std::less<>: a name given as text is found without a std::string made of it.
    std::map<std::string, ControlChannel *, std::less<>> mChannelByName, mAltChannelByName, mInstrChannelByName;
    std::map<std::string, std::vector<std::string>> mDefaultConfig;
    std::map<std::string, bool, std::less<>> mEditFunctionFlag;

    ControlMode mControlMode = ControlMode::Normal, mPrevControlMode = ControlMode::Normal;
    std::string mCurrentInstr, mCurrentBank;
    long long mNow;  // ms, set by CountUpdateAll()
    long long mUpdateAllCount = 0, mUpdateAllLogCount = 0, mUpdateAllLogTime;
    double mInTicks = kInputLevel0Db;
    std::optional<double> mAppliedInTicks;
    double mStaticFileIdx = 0;
    bool mPrepModeChange = false;
    long long mPrepModeChangeTime;
    long long mInstrSelIdx = 0, mInstrSelOffset = 0, mInstrSelNumfiles = 5;
    std::string mInstrSelBank = "instr";
    bool mEolState = false;
    CommChannel &EolComm() { return *mEolComm; }
    CommChannel &SizeStatusComm() { return *mSizeStatusComm; }
    std::atomic<bool> mWritingBuffer{false}, mBufferFailure{false};

protected:
    void PopulateDefaultConfig();
    ControlChannel *Own(std::unique_ptr<ControlChannel> aChn);
    void StartWriteThread();

    Logger mLog{"ControlHandler"};
    Csound *mCsound;
    int mNumFiles;
    const ConfigBlock *mConfigData;
    HandlerEnv mEnv;
    ShiftRegister mShiftReg;
    SettingManager mSettings;
    std::vector<std::unique_ptr<ControlChannel>> mOwned;
    // An instrument's own combinations (EncoderControlHandler: its hold: layers).
    virtual void AddInstrumentCombos(combos::Table &) {}
    // The table is built again at the next pass (a new instrument, a new setting).
    void CombosChanged() { mComboGeneration = ~0u; }
    void BuildCombos(const std::string &aNebulaeCombo, const std::string &aSelectorCombo);
    double *mSourceState = nullptr;  // Csound's "source_state"
    combos::Table mComboTable;
    combos::Stack mComboStack{mComboTable};
    unsigned mComboGeneration = ~0u;
    // file+reset chooses the CV targets (an instrument with encoder pages)
    // instead of being a file edit.
    bool mFileResetCvAssign = false;
    std::unique_ptr<CommChannel> mEolComm, mSizeStatusComm, mRecordStatusComm, mBufferSizeComm;
    std::thread mWriteThread;
    std::atomic<bool> mWriteRunning{false};
};

}  // namespace neb

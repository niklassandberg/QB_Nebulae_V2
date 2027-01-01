// Base for the SuperCollider, Pd and programs
// banks: the same nebconfig block and behaviour for all, the engine reached
// through its OSC targets by name (Engine::Targets, nebio).
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "config/nebconfig.h"
#include "controls/controlhandler.h"
#include "controls/encoderpages.h"
#include "host/nebio.h"

namespace neb {

extern const std::vector<std::string> kEncoders;            // speed, pitch
extern const std::vector<std::string> kCvAssignButtons;   // file, reset
int HoldPin(const std::string &aButton);                    // kHoldPins; NEB_ASSERT: unknown button

class EncoderControlHandler : public ControlHandler {
public:
    EncoderControlHandler(Csound *aCsound, int aNumberFiles, const ConfigBlock *aConfigData,
                          std::string aInstr = "a_granularlooper", std::string aBank = "instr",
                          int aOscPort = 0, HandlerEnv aEnv = HandlerEnv());

    virtual void SetConfig(const NebConfig &aConfig, const std::string &aPagesPath);
    // The encoders' kinds, the send: lines, the pages and what is refused.
    void SetRoutes(const NebConfig &aConfig, const std::string &aPagesPath);
    void SetButtonConfig(const NebConfig &aConfig);
    void SetPages(const NebConfig &aConfig, const std::string &aPagesPath);
    // Saved and sent: the encoder pages, and the hold layers as "<layer>:<encoder>".
    const EncoderMap &AllPages() const { return mAllPages; }
    void SaveInstrument() override;
    void SavePages();
    // What the encoder turns now: the held button's layer, else its pages (nullptr: none).
    EncoderPages *GetEncoderPages(const std::string &aEncoder) const;
    void PageStep(const std::string &aEncoder, double aSteps);
    void PageJump(const std::string &aEncoder, double aSteps);
    void NextPage(const std::string &aEncoder);
    EncoderPages &TouchedPages(const std::string &aEncoder);
    void SetCvOn(const std::string &aEncoder, bool aOn);
    bool CvAssignActive() const { return mCvAssign; }
    void UpdateCvAssign();
    void UpdateHoldLayer();
    void LogHold(const std::string &aLayer);
    bool SendsControl(const std::string &aName) const;
    double EncoderCv(const std::string &aEncoder);  // hybrid = encoder + CV
    void SendPages(bool aFull = false);
    virtual void SendControl(const std::string &aName, double aValue) {
        mSentValues.clear();
        SendBound(aName, aValue, true);
    }
    // The engine's OSC targets (Engine::Targets), before SetConfig: the
    // addresses resolve with them. The first takes Nebulae's own messages and
    // the raw encoders.
    void SetTargets(std::vector<nebio::TargetSpec> aTargets) { mTargets = std::move(aTargets); }
    const std::string &MainTarget() const;
    // How a value reaches the engine: aPath is what EnginePath() gave.
    virtual void SendPath(const std::string &aPath, double aValue);
    // The addresses that would reach a target's own messages.
    virtual std::set<std::string> ReservedPaths() const;
    // An address of the block ("<target>:<name>") as SendPath() takes it, once
    // at load; nullopt: not one of this engine's targets (the instrument is
    // refused).
    virtual std::optional<std::string> EnginePath(const std::string &aAddress) const;
    // Nebulae's own message to the engine: "<own prefix>/<name> <value>".
    void SendEngine(const std::string &aName, int aValue = 0) {
        nebio::TargetSendOwnInt(MainTarget(), aName, aValue);
    }
    virtual ControlMode EngineMode() const = 0;
    // Every value of a route goes through here: never to a reserved path.
    void RoutePath(const std::string &aPath, double aValue);
    // The bound controls of these channels (a raw encoder is the engine's
    // own), then the pages; only what changed.
    void SendControls(const std::vector<ControlChannel *> &aChans);
    // All channels and alt channels, updated and sent: secondary controls,
    // and once when the engine is ready.
    virtual void SendAll();
    // Nebulae starts the handler once the engine listens: everything goes
    // on the first pass, then only changes.
    void UpdateAll() override;
    void EnterInstrSelMode() override;
    void EnterSecondaryMode() override;
    void EnterNormalMode() override;
    void EnterEngineMode(ControlMode aMode) override;
    void CloseSockets() override;
    std::vector<ControlChannel *> RawChannels() const;
    bool IsRaw(std::string_view aName) override;
    // Also routes the clicks of both encoders (raw or hybrid) to the engine.
    void SetRawActive(bool aState);
    // Once the engine listens. Its LED colours come on nebio's port 3011.
    virtual void StartRawEncoders();
    // A control without a send: line goes to "/<name>" as it is, only where
    // DefaultSends() (Pd, for older patches). Encoder pages and raw encoders
    // are never sent as a control (sendsControl, SendControls).
    void SetBindings(const std::vector<SendBinding> &aBindings);
    virtual bool DefaultSends() const { return true; }
    void SetSpeedLeds(const NebConfig &aConfig);
    // What the speed LEDs show as a playback speed (speedleds), none: dark.
    std::optional<double> PlaybackSpeed();
    // A bound control: each of its send: paths, scaled; only what changed unless full.
    void SendBound(const std::string &aName, double aValue, bool aFull = false);

    struct Target {
        std::string path;
        double lo, hi;
        std::string curve;
    };
    int mOscPort;
    std::vector<nebio::TargetSpec> mTargets;
    std::map<std::string, std::vector<Target>> mBindings;  // control -> its send: lines, engine paths
    std::map<std::string, double> mOscSent;
    // Each control's value when its send: lines were last sent: an unchanged
    // control skips the lookups, the scaling and osc_sent. Cleared with
    // oscSent and whenever what a control sends can change (ForgetSent()).
    std::unordered_map<const ControlChannel *, double> mSentValues;
    void ForgetSent() {
        mOscSent.clear();
        mSentValues.clear();
    }
    std::optional<std::string> mSpeedLeds;
    std::set<std::string> mReserved;
    // The addresses that are not this engine's or reach a reserved path: not loaded.
    std::vector<std::string> mRefused;

    // encoders[name][source]: a paged encoder keeps its hybrid channel for the CV.
    std::map<std::string, std::map<std::string, ControlChannel *>> mEncoders;
    bool mRawReady = false;
    // The button combination has the encoders (UpdateAll).
    bool mComboEncoders = false;
    EncoderMap mPages;                                    // encoder -> its pages, in block order
    EncoderMap mAllPages;  // pages, then every hold layer's, built by SetPages()
    std::vector<std::pair<std::string, EncoderMap>> mHolds;  // layer -> {encoder: pages}
    std::optional<std::string> mHoldActive;  // the layer the encoders show
    std::unique_ptr<PageState> mPageState;
    std::map<std::string, double> mPageSent;
    bool mCvAssign = false;

protected:
    void AddInstrumentCombos(combos::Table &aTable) override;
    EncoderPages *MakePages(const std::string &aEncoder, const PageList &aSpecs, std::optional<std::string> aCvTarget,
                            std::optional<Colour> aHold);
    const EncoderMap *HoldLayer(const std::string &aLayer) const;

private:
    std::vector<std::unique_ptr<Page>> mOwnedPages;
    std::vector<std::unique_ptr<ControlChannel>> mRawOwned;
    std::vector<std::unique_ptr<EncoderPages>> mOwnedEncoderPages;
};

}  // namespace neb

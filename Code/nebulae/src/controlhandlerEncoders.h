// controlhandlerEncoders.py: base for the SuperCollider, Pd and programs
// banks: the same nebconfig block and behaviour for all, the engine reached by
// OSC on oscPort. SC overrides how a value reaches its engine.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "controlhandler.h"
#include "encoderpages.h"
#include "nebconfig.h"

namespace neb {

extern const std::vector<std::string> kEncoders;            // speed, pitch
extern const std::vector<std::string> kCvAssignButtons;   // file, reset
int HoldPin(const std::string &aButton);                    // kHoldPins; PyError KeyError

class EncoderControlHandler : public ControlHandler {
public:
    EncoderControlHandler(Csound *aCsound, int aNumberFiles, const ConfigBlock *aConfigData,
                          std::string aInstr = "a_granularlooper", std::string aBank = "instr",
                          int aOscPort = 0, HandlerEnv aEnv = HandlerEnv());

    virtual void SetConfig(const NebConfig &aConfig, const std::string &aPagesPath);
    void SetButtonConfig(const NebConfig &aConfig);
    void SetPages(const NebConfig &aConfig, const std::string &aPagesPath);
    // Saved and sent: the encoder pages, and the hold layers as "<layer>:<encoder>".
    const EncoderMap &AllPages() const { return allPages; }
    void SaveInstrument() override;
    void SavePages();
    // What the encoder turns now: the held button's layer, else its pages (nullptr: none).
    EncoderPages *GetEncoderPages(const std::string &aEncoder) const;
    void PageStep(const std::string &aEncoder, double aSteps);
    void PageJump(const std::string &aEncoder, double aSteps);
    void NextPage(const std::string &aEncoder);
    EncoderPages &TouchedPages(const std::string &aEncoder);
    void SetCvOn(const std::string &aEncoder, bool aOn);
    bool CvAssignActive() const { return cvAssign; }
    void UpdateCvAssign();
    void UpdateHoldLayer();
    void LogHold(const std::string &aLayer);
    bool SendsControl(const std::string &aName) const;
    double EncoderCv(const std::string &aEncoder);  // hybrid = encoder + CV
    void SendPages(bool aFull = false);
    virtual void SendControl(const std::string &aName, double aValue) {
        sentValues.clear();
        SendBound(aName, aValue, true);
    }
    // How a value reaches the bank's engine.
    virtual void SendPath(const std::string &aPath, double aValue);
    virtual void OpenEngine();
    virtual void CloseEngine();
    // Nebulae's own messages to the engine are "<prefix>/save", ...: a
    // program's name (OscPrefix); SC and Pd have their own.
    virtual std::string EnginePrefix() const { return OscPrefix(currentInstr); }
    virtual std::set<std::string> ReservedPaths() const { return neb::ReservedPaths(EnginePrefix()); }
    virtual std::string EngineMode() const = 0;
    // A nebio::ENGINE_TARGETS key.
    virtual std::string EngineTarget() const { return "osc"; }
    // Every value of a route goes through here: never to a reserved path.
    void RoutePath(const std::string &aPath, double aValue);
    // The bound controls of these channels (a raw encoder is the engine's
    // own), then the pages; only what changed.
    void SendControls(const std::vector<ControlChannel *> &aChans);
    // All channels and alt channels, updated and sent: secondary controls,
    // and once when the engine is ready.
    void SendAll();
    // nebulae.py starts the handler once the engine listens: everything goes
    // on the first pass, then only changes.
    void UpdateAll() override;
    void EnterInstrSelMode() override;
    void EnterSecondaryMode() override;
    void EnterNormalMode() override;
    void EnterEngineMode(const std::string &aMode) override;
    void CloseSockets() override;
    std::vector<ControlChannel *> RawChannels() const;
    bool IsRaw(std::string_view aName) override;
    // Also routes the clicks of both encoders (raw or hybrid) to the engine.
    void SetRawActive(bool aState);
    // Once the engine listens. Its LED colours come on nebio's port 3011.
    void StartRawEncoders();
    // A control without an osc: line goes to "/<name>" as it is. Encoder
    // pages and raw encoders are never sent as a control (sendsControl,
    // SendControls).
    void SetBindings(const std::vector<OscBinding> &aBindings);
    void SetSpeedLeds(const NebConfig &aConfig);
    // What the speed LEDs show as a playback speed (speedleds), none: dark.
    std::optional<double> PlaybackSpeed();
    // A bound control: each of its osc: paths, scaled; only what changed unless full.
    void SendBound(const std::string &aName, double aValue, bool aFull = false);

    struct Target {
        std::string path;
        double lo, hi;
        std::string curve;
    };
    int oscPort;
    std::map<std::string, std::vector<Target>> bindings;  // control -> its osc: lines
    // The controls without an osc: line, sent to "/<name>".
    std::vector<std::string> defaultNames;
    std::map<std::string, double> oscSent;
    // Each control's value when its osc: lines were last sent: an unchanged
    // control skips the lookups, the scaling and osc_sent. Cleared with
    // oscSent and whenever what a control sends can change (ForgetSent()).
    std::unordered_map<const ControlChannel *, double> sentValues;
    void ForgetSent() {
        oscSent.clear();
        sentValues.clear();
    }
    std::optional<std::string> speedLeds;
    std::set<std::string> reserved;
    // The reserved paths the instrument routes to: not loaded.
    std::vector<std::string> refused;

    // encoders[name][source]: a paged encoder keeps its hybrid channel for the CV.
    std::map<std::string, std::map<std::string, ControlChannel *>> encoders;
    bool rawReady = false;
    EncoderMap pages;                                    // encoder -> its pages, in block order
    EncoderMap allPages;  // pages, then every hold layer's, built by SetPages()
    std::vector<std::pair<std::string, EncoderMap>> holds;  // layer -> {encoder: pages}
    std::optional<std::string> holdActive;  // the layer the encoders show
    std::unique_ptr<PageState> pageState;
    std::map<std::string, double> pageSent;
    bool cvAssign = false;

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

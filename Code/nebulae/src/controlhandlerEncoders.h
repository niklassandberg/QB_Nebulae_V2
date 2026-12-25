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

extern const std::vector<std::string> ENCODERS;            // speed, pitch
extern const std::vector<std::string> CV_ASSIGN_BUTTONS;   // file, reset
extern const std::vector<std::string> HOLD_EDGE_MODES;     // a hold: the button reacts on release
int holdPin(const std::string &button);                    // HOLD_PINS; PyError KeyError

class EncoderControlHandler : public ControlHandler {
public:
    EncoderControlHandler(Csound *csound, int numberFiles, const ConfigBlock *configData,
                          std::string instr = "a_granularlooper", std::string bank = "instr",
                          int oscPort = 0, HandlerEnv env = HandlerEnv());

    virtual void setConfig(const NebConfig &config, const std::string &pages_path);
    void setButtonConfig(const NebConfig &config);
    void setPages(const NebConfig &config, const std::string &pages_path);
    // Saved and sent: the encoder pages, and the hold layers as "<layer>:<encoder>".
    EncoderMap allPages() const;
    std::set<std::string> holdFirstButtons() const;  // the buttons that start a layer
    std::set<std::string> holdButtons() const;
    // A second button's own press is held back; its gate still works.
    bool buttonBlocked(const std::string &name) const { return hold_blocked.count(name) > 0; }
    void saveInstrument() override;
    void savePages();
    // What the encoder turns now: the held button's layer, else its pages (nullptr: none).
    EncoderPages *encoderPages(const std::string &encoder) const;
    void pageStep(const std::string &encoder, double steps);
    void pageJump(const std::string &encoder, double steps);
    void nextPage(const std::string &encoder);
    EncoderPages &touchedPages(const std::string &encoder);
    void setCvOn(const std::string &encoder, bool on);
    bool cvAssignActive() const { return cv_assign; }
    void updateCvAssign();
    void updateHolds();
    void logHold(const std::string &layer);
    bool sendsControl(const std::string &name) const;
    double encoderCV(const std::string &encoder);  // hybrid = encoder + CV
    void sendPages(bool full = false);
    virtual void sendControl(const std::string &name, double value) {
        sentValues_.clear();
        sendBound(name, value, true);
    }
    // How a value reaches the bank's engine.
    virtual void sendPath(const std::string &path, double value);
    virtual void openEngine();
    virtual void closeEngine();
    // Nebulae's own messages to the engine are "<prefix>/save", ...: a
    // program's name (oscPrefix); SC and Pd have their own.
    virtual std::string enginePrefix() const { return oscPrefix(currentInstr); }
    virtual std::set<std::string> reservedPaths() const { return neb::reservedPaths(enginePrefix()); }
    virtual std::string engineMode() const = 0;
    // A nebio::ENGINE_TARGETS key.
    virtual std::string engineTarget() const { return "osc"; }
    // Every value of a route goes through here: never to a reserved path.
    void routePath(const std::string &path, double value);
    // The bound controls of these channels (a raw encoder is the engine's
    // own), then the pages; only what changed.
    void sendControls(const std::vector<ControlChannel *> &chans);
    // All channels and alt channels, updated and sent: secondary controls,
    // and once when the engine is ready.
    void sendAll();
    // nebulae.py starts the handler once the engine listens: everything goes
    // on the first pass, then only changes.
    void updateAll() override;
    void enterInstrSelMode() override;
    void enterSecondaryMode() override;
    void enterNormalMode() override;
    void enterEngineMode(const std::string &mode) override;
    void closeSockets() override;
    std::vector<ControlChannel *> rawChannels() const;
    bool isRaw(const std::string &name) override;
    // Also routes the clicks of both encoders (raw or hybrid) to the engine.
    void setRawActive(bool state);
    // Once the engine listens. Its LED colours come on nebio's port 3011.
    void startRawEncoders();
    // A control without an osc: line goes to "/<name>" as it is. Encoder
    // pages and raw encoders are never sent as a control (sendsControl,
    // sendControls).
    void setBindings(const std::vector<OscBinding> &bindings);
    void setSpeedLeds(const NebConfig &config);
    // What the speed LEDs show as a playback speed (speedleds), none: dark.
    std::optional<double> playbackSpeed();
    // A bound control: each of its osc: paths, scaled; only what changed unless full.
    void sendBound(const std::string &name, double value, bool full = false);

    struct Target {
        std::string path;
        double lo, hi;
        std::string curve;
    };
    int oscPort;
    std::map<std::string, std::vector<Target>> bindings;  // control -> its osc: lines
    // The controls without an osc: line, sent to "/<name>".
    std::vector<std::string> default_names;
    std::map<std::string, double> osc_sent;
    // Each control's value when its osc: lines were last sent: an unchanged
    // control skips the lookups, the scaling and osc_sent. Cleared with
    // osc_sent and whenever what a control sends can change (forgetSent()).
    std::unordered_map<const ControlChannel *, double> sentValues_;
    void forgetSent() {
        osc_sent.clear();
        sentValues_.clear();
    }
    std::optional<std::string> speed_leds;
    std::set<std::string> reserved;
    // The reserved paths the instrument routes to: not loaded.
    std::vector<std::string> refused;

    // encoders[name][source]: a paged encoder keeps its hybrid channel for the CV.
    std::map<std::string, std::map<std::string, ControlChannel *>> encoders;
    bool rawReady = false;
    EncoderMap pages;                                    // encoder -> its pages, in block order
    std::vector<std::pair<std::string, EncoderMap>> holds;  // layer -> {encoder: pages}
    std::map<std::string, long long> hold_since;         // button -> ms it went down, while down
    std::optional<std::string> hold_active;              // the layer the encoders show
    bool hold_used = false;                              // an encoder changed the layer: no press
    std::set<std::string> hold_blocked;                  // second buttons of a layer: no press until released
    std::unique_ptr<PageState> pageState;
    std::map<std::string, double> page_sent;
    bool cv_assign = false;

protected:
    EncoderPages *makePages(const std::string &encoder, const PageList &specs, std::optional<std::string> cv_target,
                            std::optional<Colour> hold);
    const EncoderMap *holdLayer(const std::string &layer) const;

private:
    std::vector<std::unique_ptr<Page>> ownedPages_;
    std::vector<std::unique_ptr<ControlChannel>> rawOwned_;
    std::vector<std::unique_ptr<EncoderPages>> ownedEncoderPages_;
};

}  // namespace neb

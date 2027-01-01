// targets.h - the engines' OSC targets by name. Nebulae adds a target when an
// engine starts (its name, port on 127.0.0.1 and form) and removes it when
// the engine goes; senders only name a target and a control, never an engine
// or a port. No liblo here: the socket is a Link (links.cpp), a fake in the
// tests.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace nebio {

enum class Form {
    // "<prefix>/<name> value"
    kPath,
    // "/c_set <bus> value", the name's bus from SetBus (scsynth); a name
    // without a bus is not sent.
    kBus,
};

// One open socket to a port. Closed when destroyed.
class Link {
public:
    virtual ~Link() = default;
    virtual void SendInt(const std::string &aPath, int aValue) = 0;
    virtual void SendFloat(const std::string &aPath, double aValue) = 0;
    virtual void SendIntFloat(const std::string &aPath, int aI, double aF) = 0;
    virtual void SendStrings(const std::string &aPath, const std::vector<std::string> &aArgs) = 0;
};

// nullptr: the port could not be opened.
using LinkFactory = std::function<std::unique_ptr<Link>(int aPort)>;

// What a target takes of a raw encoder: nothing, its steps and click, or only
// the click (hybrid encoders).
enum class EncoderMode { kOff, kRaw, kClick };
constexpr int kEncoders = 2;  // 0 pitch, 1 speed (EncoderId)

// Thread-safe: Nebulae's thread adds and removes, the input thread sends the
// raw encoders. A send to a target that is not there (never added, removed,
// or its engine gone) is dropped.
class Targets {
public:
    explicit Targets(LinkFactory aFactory) : mFactory(std::move(aFactory)) {}

    // Replaces a target of the same name (its socket closed first). aPrefix
    // for its controls, aOwnPrefix for its own messages and raw encoders
    // (Pd: "" and "/pd"). False: no name, a port outside 1..65535, or the
    // port could not be opened.
    bool Add(const std::string &aTarget, int aPort, Form aForm, const std::string &aPrefix,
             const std::string &aOwnPrefix);
    // A kBus target's bus for aName. False: no such target.
    bool SetBus(const std::string &aTarget, const std::string &aName, int aBus);
    // Its socket is closed at once, also while another thread sends to it.
    void Remove(const std::string &aTarget);
    void Clear();
    bool Has(const std::string &aTarget) const;

    // A control by name, in the target's form.
    void Send(const std::string &aTarget, const std::string &aName, double aValue);
    void SendInt(const std::string &aTarget, const std::string &aName, int aValue);
    // The engine's own message: "<own prefix>/<name>" (save, loadScFile).
    void SendOwnInt(const std::string &aTarget, const std::string &aName, int aValue);
    void SendOwnFloat(const std::string &aTarget, const std::string &aName, double aValue);
    void SendOwnStrings(const std::string &aTarget, const std::string &aName,
                        const std::vector<std::string> &aArgs);

    // What aTarget takes of encoder aId. False: no such target or encoder.
    bool SetEncoder(const std::string &aTarget, int aId, EncoderMode aMode);
    // The most any target takes of encoder aId: kRaw over kClick over kOff.
    EncoderMode Encoder(int aId) const;
    // Steps (aClick false) or a click of encoder aId to every target that
    // takes it: "<own prefix>/enc/<pitch|speed>[/click] value".
    void SendEncoder(int aId, bool aClick, int aValue);

private:
    struct Target {
        std::mutex mutex;
        std::unique_ptr<Link> link;
        Form form = Form::kPath;
        std::string prefix, ownPrefix;
        std::map<std::string, int> buses;
        EncoderMode encoders[kEncoders] = {EncoderMode::kOff, EncoderMode::kOff};
    };
    std::shared_ptr<Target> Find(const std::string &aTarget) const;
    // With the target's lock held and its link open.
    template <class F>
    void WithLink(const std::string &aTarget, F aSend);
    static void Close(Target &aTarget);

    LinkFactory mFactory;
    // Taken before a target's lock, never after.
    mutable std::mutex mMutex;
    std::map<std::string, std::shared_ptr<Target>> mTargets;
};

}  // namespace nebio

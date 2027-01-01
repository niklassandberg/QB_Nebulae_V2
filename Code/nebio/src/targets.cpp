#include "targets.h"

namespace nebio {

namespace {
const char *const kEncoderName[kEncoders] = {"pitch", "speed"};
}  // namespace

bool Targets::Add(const std::string &aTarget, int aPort, Form aForm, const std::string &aPrefix,
                  const std::string &aOwnPrefix) {
    if (aTarget.empty() || aPort < 1 || aPort > 65535) return false;
    Remove(aTarget);
    std::unique_ptr<Link> link = mFactory(aPort);
    if (!link) return false;
    auto target = std::make_shared<Target>();
    target->link = std::move(link);
    target->form = aForm;
    target->prefix = aPrefix;
    target->ownPrefix = aOwnPrefix;
    std::lock_guard<std::mutex> lock(mMutex);
    mTargets[aTarget] = std::move(target);
    return true;
}

bool Targets::SetBus(const std::string &aTarget, const std::string &aName, int aBus) {
    std::shared_ptr<Target> target = Find(aTarget);
    if (!target) return false;
    std::lock_guard<std::mutex> lock(target->mutex);
    target->buses[aName] = aBus;
    return true;
}

void Targets::Remove(const std::string &aTarget) {
    std::shared_ptr<Target> target;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        auto it = mTargets.find(aTarget);
        if (it == mTargets.end()) return;
        target = std::move(it->second);
        mTargets.erase(it);
    }
    Close(*target);
}

void Targets::Clear() {
    std::map<std::string, std::shared_ptr<Target>> all;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        all.swap(mTargets);
    }
    for (auto &[name, target] : all) Close(*target);
}

bool Targets::Has(const std::string &aTarget) const { return Find(aTarget) != nullptr; }

void Targets::Send(const std::string &aTarget, const std::string &aName, double aValue) {
    WithLink(aTarget, [&](Target &aT) {
        if (aT.form == Form::kPath) {
            aT.link->SendFloat(aT.prefix + "/" + aName, aValue);
            return;
        }
        auto bus = aT.buses.find(aName);
        if (bus != aT.buses.end()) aT.link->SendIntFloat("/c_set", bus->second, aValue);
    });
}

void Targets::SendInt(const std::string &aTarget, const std::string &aName, int aValue) {
    WithLink(aTarget, [&](Target &aT) {
        if (aT.form == Form::kPath) {
            aT.link->SendInt(aT.prefix + "/" + aName, aValue);
            return;
        }
        auto bus = aT.buses.find(aName);
        if (bus != aT.buses.end()) aT.link->SendIntFloat("/c_set", bus->second, aValue);
    });
}

void Targets::SendOwnInt(const std::string &aTarget, const std::string &aName, int aValue) {
    WithLink(aTarget, [&](Target &aT) { aT.link->SendInt(aT.ownPrefix + "/" + aName, aValue); });
}

void Targets::SendOwnFloat(const std::string &aTarget, const std::string &aName, double aValue) {
    WithLink(aTarget,
             [&](Target &aT) { aT.link->SendFloat(aT.ownPrefix + "/" + aName, aValue); });
}

void Targets::SendOwnStrings(const std::string &aTarget, const std::string &aName,
                             const std::vector<std::string> &aArgs) {
    WithLink(aTarget,
             [&](Target &aT) { aT.link->SendStrings(aT.ownPrefix + "/" + aName, aArgs); });
}

bool Targets::SetEncoder(const std::string &aTarget, int aId, EncoderMode aMode) {
    if (aId < 0 || aId >= kEncoders) return false;
    std::shared_ptr<Target> target = Find(aTarget);
    if (!target) return false;
    std::lock_guard<std::mutex> lock(target->mutex);
    target->encoders[aId] = aMode;
    return true;
}

EncoderMode Targets::Encoder(int aId) const {
    EncoderMode most = EncoderMode::kOff;
    if (aId < 0 || aId >= kEncoders) return most;
    std::lock_guard<std::mutex> lock(mMutex);
    for (auto &[name, target] : mTargets) {
        std::lock_guard<std::mutex> targetLock(target->mutex);
        EncoderMode mode = target->encoders[aId];
        if (mode == EncoderMode::kRaw) return mode;
        if (mode == EncoderMode::kClick) most = mode;
    }
    return most;
}

void Targets::SendEncoder(int aId, bool aClick, int aValue) {
    if (aId < 0 || aId >= kEncoders) return;
    std::string tail = std::string("/enc/") + kEncoderName[aId] + (aClick ? "/click" : "");
    std::lock_guard<std::mutex> lock(mMutex);
    for (auto &[name, target] : mTargets) {
        std::lock_guard<std::mutex> targetLock(target->mutex);
        EncoderMode mode = target->encoders[aId];
        bool takes = mode == EncoderMode::kRaw || (aClick && mode == EncoderMode::kClick);
        if (takes && target->link) target->link->SendInt(target->ownPrefix + tail, aValue);
    }
}

std::shared_ptr<Targets::Target> Targets::Find(const std::string &aTarget) const {
    std::lock_guard<std::mutex> lock(mMutex);
    auto it = mTargets.find(aTarget);
    return it == mTargets.end() ? nullptr : it->second;
}

template <class F>
void Targets::WithLink(const std::string &aTarget, F aSend) {
    std::shared_ptr<Target> target = Find(aTarget);
    if (!target) return;
    std::lock_guard<std::mutex> lock(target->mutex);
    if (target->link) aSend(*target);
}

// A sender that found the target before it was removed waits for the lock,
// then finds no link.
void Targets::Close(Target &aTarget) {
    std::lock_guard<std::mutex> lock(aTarget.mutex);
    aTarget.link.reset();
}

}  // namespace nebio

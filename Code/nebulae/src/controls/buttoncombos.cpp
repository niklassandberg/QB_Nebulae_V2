#include "controls/buttoncombos.h"

#include <algorithm>

namespace neb::combos {

void Table::Clear() {
    mLayers.clear();
    mStarts.clear();
    mActs.clear();
}

bool Table::Add(const Buttons &aButtons, int aLayer, bool aActs) {
    if (aButtons.empty() || aButtons.size() > kMaxButtons || Contains(aButtons)) return false;
    for (size_t i = 0; i < aButtons.size(); ++i) {
        if (aButtons[i] < 0 || aButtons[i] >= static_cast<int>(kPins)) return false;
        if (std::find(aButtons.begin(), aButtons.begin() + i, aButtons[i]) != aButtons.begin() + i) return false;
    }
    mLayers[aButtons] = aLayer;
    if (aActs) mActs.insert(aButtons);
    for (size_t n = 1; n < aButtons.size(); ++n) mStarts.insert(Buttons(aButtons.begin(), aButtons.begin() + n));
    return true;
}

int Table::LayerOf(const Buttons &aButtons) const {
    auto it = mLayers.find(aButtons);
    return it == mLayers.end() ? -1 : it->second;
}

void Stack::Update(const std::array<bool, kPins> &aDown, long long aNowMs) {
    // Releases first, so a button let go and another pressed in one pass
    // leave the path as it is now.
    for (size_t i = mPath.size(); i-- > 0;)
        if (!aDown[mPath[i].pin]) Release(i, aNowMs);
    Buttons pressed;
    for (int pin = 0; pin < static_cast<int>(kPins); ++pin) {
        if (!aDown[pin]) continue;
        bool held = std::any_of(mPath.begin(), mPath.end(), [pin](const Held &h) { return h.pin == pin; });
        if (!held) pressed.push_back(pin);
    }
    // Pressed in one pass: first the one that continues a combination (file
    // and reset together are file, reset), else in pin order.
    while (!pressed.empty()) {
        Buttons next;
        for (auto &h : mPath) next.push_back(h.pin);
        next.push_back(0);
        auto pick = std::find_if(pressed.begin(), pressed.end(), [&](int aPin) {
            next.back() = aPin;
            return mTable.Contains(next) || mTable.Starts(next);
        });
        if (pick == pressed.end()) pick = pressed.begin();
        Press(*pick, aNowMs);
        pressed.erase(pick);
    }
}

void Stack::Release(size_t aIndex, long long aNowMs) {
    const Held held = mPath[aIndex];
    if (held.state == State::Stack) {
        // Every level holding it ends; the buttons after it stay hidden until
        // they are up, and make no combination any more.
        while (!mLevels.empty() && mLevels.back() > aIndex) {
            size_t level = mLevels.back();
            auto pending = std::find(mPendingActs.begin(), mPendingActs.end(), level);
            if (pending != mPendingActs.end()) {
                mPendingActs.erase(pending);
                Buttons start;
                for (size_t k = 0; k < level; ++k) start.push_back(mPath[k].pin);
                mActions.push_back(mTable.LayerOf(start));
            }
            mLevels.pop_back();
        }
        for (size_t k = aIndex + 1; k < mPath.size(); ++k)
            if (mPath[k].state == State::Stack) mPath[k].state = State::Dead;
        if (aIndex == 0 ? !mFirstUsed && aNowMs - mFirstSince < mShortMs : !held.inCombination)
            mReplays.push_back(held.pin);
    }
    mPath.erase(mPath.begin() + static_cast<long>(aIndex));
}

void Stack::Press(int aPin, long long aNowMs) {
    // A button left from a released middle one makes no combination. A
    // passed-through one needs no check: the path is no start any more.
    bool dead = std::any_of(mPath.begin(), mPath.end(), [](const Held &h) { return h.state == State::Dead; });
    Buttons next;
    for (auto &h : mPath) next.push_back(h.pin);
    next.push_back(aPin);
    if (dead || (!mTable.Contains(next) && !mTable.Starts(next))) {
        // A second button used with the first (file + reset): no press of the first.
        if (!mPath.empty()) mFirstUsed = true;
        mPath.push_back({aPin, State::Pass});
        return;
    }
    if (mPath.empty()) {
        mFirstSince = aNowMs;
        mFirstUsed = false;
    } else {
        mFirstUsed = true;
    }
    mPath.push_back({aPin, State::Stack});
    if (mTable.Contains(next)) {
        // A longer combination found: the shorter ones do not act.
        mPendingActs.clear();
        mLevels.push_back(mPath.size());
        for (auto &h : mPath) h.inCombination = true;
        if (mTable.Acts(next)) {
            if (mTable.Starts(next))
                mPendingActs.push_back(mPath.size());
            else
                mActions.push_back(mTable.LayerOf(next));
        }
    }
}

Buttons Stack::Active() const {
    Buttons out;
    if (mLevels.empty()) return out;
    for (size_t k = 0; k < mLevels.back(); ++k) out.push_back(mPath[k].pin);
    return out;
}

int Stack::ActiveLayer() const { return mLevels.empty() ? -1 : mTable.LayerOf(Active()); }

bool Stack::HasLayer(int aLayer) const {
    Buttons start;
    size_t k = 0;
    for (size_t level : mLevels) {
        for (; k < level; ++k) start.push_back(mPath[k].pin);
        if (mTable.LayerOf(start) == aLayer) return true;
    }
    return false;
}

bool Stack::Hidden(int aPin) const {
    for (auto &h : mPath)
        if (h.pin == aPin) return h.state != State::Pass;
    return false;
}

std::vector<int> Stack::TakeActions() {
    std::vector<int> out;
    out.swap(mActions);
    return out;
}

bool Stack::InCombination(int aPin) const {
    for (size_t k = 0; k < mPath.size(); ++k)
        if (mPath[k].pin == aPin) return !mLevels.empty() && k < mLevels.back();
    return false;
}

std::vector<int> Stack::TakeReplays() {
    std::vector<int> out;
    out.swap(mReplays);
    return out;
}

void Stack::Reset() {
    mPath.clear();
    mLevels.clear();
    mPendingActs.clear();
    mActions.clear();
    mReplays.clear();
    mFirstUsed = false;
}

}  // namespace neb::combos

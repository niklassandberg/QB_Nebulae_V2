// Button combinations: Nebulae's own and the instruments' hold: layers, one
// mechanism. A combination is 1-5 buttons pressed in this order and held.
//
// The held buttons in press order are the path. Every start of the path that
// is a combination is a level, the highest level is active. A press that
// makes the path no combination and no start of one does its normal job, and
// the active level stays. A release ends every level that holds the button;
// a level whose buttons are all still held is active again. Releases never
// make a new combination.
//
// Buttons of a combination do not do their normal job while held, nor on
// their release. The first one gives its press back on release, when the
// press was short and nothing was used meanwhile (an encoder of the layer, a
// second button). A later one on the way to a longer combination gives it
// back when it is released before a combination with it was found.
#pragma once

#include <array>
#include <map>
#include <set>
#include <vector>

namespace neb::combos {

constexpr size_t kMaxButtons = 5;
// A first button held shorter gives its press back on release.
constexpr long long kShortPressMs = 500;
constexpr size_t kPins = 8;  // the shift register's bits

using Buttons = std::vector<int>;  // pins, in press order

// The combinations there are, each with its layer (an index the owner keeps).
class Table {
public:
    void Clear();
    // False: empty, more than kMaxButtons, a pin twice or out of range, or
    // there already.
    bool Add(const Buttons &aButtons, int aLayer);
    bool Contains(const Buttons &aButtons) const { return mLayers.count(aButtons) > 0; }
    // A start of a longer combination.
    bool Starts(const Buttons &aButtons) const { return mStarts.count(aButtons) > 0; }
    // -1 when it is no combination.
    int LayerOf(const Buttons &aButtons) const;

private:
    std::map<Buttons, int> mLayers;
    std::set<Buttons> mStarts;
};

class Stack {
public:
    explicit Stack(const Table &aTable, long long aShortMs = kShortPressMs) : mTable(aTable), mShortMs(aShortMs) {}

    // Once per pass, with the buttons as they are (raw, not hidden).
    void Update(const std::array<bool, kPins> &aDown, long long aNowMs);
    // The active combination; empty when none.
    Buttons Active() const;
    // The active combination's layer, -1 when none.
    int ActiveLayer() const;
    // The layer is on the stack, active or under another one.
    bool HasLayer(int aLayer) const;
    // The button's normal job does not run now.
    bool Hidden(int aPin) const;
    // Something of the active layer was used: the first button gives no press.
    void MarkUsed() { mFirstUsed = true; }
    // Buttons whose press is due now (released short and unused, or before
    // a combination was found), since the last call.
    std::vector<int> TakeReplays();
    // Forgets all (a new instrument, a new table).
    void Reset();

private:
    enum class State { Stack, Pass, Dead };
    struct Held {
        int pin;
        State state;
        // A combination with this button was found.
        bool inCombination = false;
    };
    void Release(size_t aIndex, long long aNowMs);
    void Press(int aPin, long long aNowMs);

    const Table &mTable;
    long long mShortMs;
    std::vector<Held> mPath;
    std::vector<size_t> mLevels;  // lengths of the path's starts that are combinations
    long long mFirstSince = 0;
    bool mFirstUsed = false;
    std::vector<int> mReplays;
};

}  // namespace neb::combos

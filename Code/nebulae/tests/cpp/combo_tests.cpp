// The button combinations' stack (buttoncombos.h) with the cases decided for
// it: order, depth 5, pass-through presses, releases, the first button's press.

#include <cstdio>
#include <string>

#include "buttoncombos.h"

using namespace neb::combos;

namespace {

int failures = 0;

void Check(bool aOk, const std::string &aWhat) {
    if (aOk) return;
    ++failures;
    std::printf("FAILED: %s\n", aWhat.c_str());
}

// Shift register pins as Nebulae has them.
constexpr int kReset = 0, kRecord = 3, kFreeze = 4, kSource = 5, kFile = 7;

// Buttons pressed and released one pass at a time, 10 ms apart.
struct Hand {
    Stack &stack;
    std::array<bool, kPins> down{};
    long long now = 1000;
    void Press(int aPin) { down[aPin] = true; Pass(); }
    void Release(int aPin) { down[aPin] = false; Pass(); }
    void Wait(long long aMs) { now += aMs; stack.Update(down, now); }
    void Pass() { now += 10; stack.Update(down, now); }
};

}  // namespace

int main() {
    Table table;
    // layer 0: Nebulae's source, file, record; layer 1: an instrument's source, file
    Check(table.Add({kSource, kFile, kRecord}, 0), "add a combination of three");
    Check(table.Add({kSource, kFile}, 1), "add a combination of two");
    Check(!table.Add({kSource, kFile}, 2), "the same buttons twice: refused");
    Check(!table.Add({}, 2), "no buttons: refused");
    Check(!table.Add({kReset, kReset}, 2), "a button twice: refused");
    Check(!table.Add({kReset, kRecord, kFreeze, kSource, kFile, 1}, 2), "six buttons: refused");
    Check(table.Add({kReset, kRecord, kFreeze, kSource, kFile}, 3), "five buttons");
    Check(table.Add({kSource, kRecord, kFreeze}, 4), "source, record, freeze");
    Check(table.Starts({kSource}) && table.Starts({kSource, kFile}) && !table.Starts({kSource, kFile, kRecord}),
          "starts of combinations");

    Stack stack(table, 500);
    Hand hand{stack};

    // Your stack: [source,file] active, record on top, released: back again.
    hand.Press(kSource);
    Check(stack.Active().empty() && stack.Hidden(kSource), "source alone: no combination yet, hidden");
    hand.Press(kFile);
    Check(stack.ActiveLayer() == 1, "source, file: the instrument's layer");
    hand.Press(kRecord);
    Check(stack.ActiveLayer() == 0, "source, file, record: Nebulae's on top");
    Check(stack.HasLayer(1) && stack.HasLayer(0) && !stack.HasLayer(3), "both layers on the stack");
    Check(stack.Hidden(kSource) && stack.Hidden(kFile) && stack.Hidden(kRecord), "all three hidden");
    hand.Release(kRecord);
    Check(stack.ActiveLayer() == 1 && !stack.Hidden(kRecord), "record up: the instrument's layer again");
    hand.Release(kFile);
    Check(stack.Active().empty(), "file up: no layer");
    hand.Release(kSource);
    Check(stack.TakeReplays().empty(), "source was used for a combination: no press of its own");

    // Order counts: file, source is no combination; both do their normal job.
    hand.Press(kFile);
    hand.Press(kSource);
    Check(stack.Active().empty() && !stack.Hidden(kFile) && !stack.Hidden(kSource), "file, source: nothing");
    hand.Release(kSource);
    hand.Release(kFile);
    Check(stack.TakeReplays().empty(), "file was no start of a combination: its press was its own");

    // A press that is no combination: freeze does its job, [source,file]
    // stays; record after it is source, file, freeze, record: nothing.
    hand.Press(kSource);
    hand.Press(kFile);
    hand.Press(kFreeze);
    Check(stack.ActiveLayer() == 1 && !stack.Hidden(kFreeze), "freeze passes, the layer stays");
    hand.Press(kRecord);
    Check(stack.ActiveLayer() == 1 && !stack.Hidden(kRecord), "source, file, freeze, record: no combination");
    hand.Release(kRecord);
    hand.Release(kFreeze);
    hand.Press(kRecord);
    Check(stack.ActiveLayer() == 0, "freeze up, record again: source, file, record");
    hand.Release(kRecord);
    hand.Release(kFile);
    hand.Release(kSource);

    // A button in the middle let go: its levels end, record stays hidden
    // until it is up and makes nothing; a release makes no combination.
    hand.Press(kSource);
    hand.Press(kFile);
    hand.Press(kRecord);
    hand.Release(kFile);
    Check(stack.Active().empty(), "file up: both levels end");
    Check(stack.Hidden(kRecord) && stack.Hidden(kSource), "source and record stay hidden");
    hand.Press(kFile);
    Check(stack.Active().empty() && !stack.Hidden(kFile), "file again while record is still down: nothing");
    hand.Release(kFile);
    hand.Press(kFreeze);
    Check(stack.Active().empty(), "source and record left over, then freeze: not source, record, freeze");
    hand.Release(kFreeze);
    hand.Release(kRecord);
    Check(!stack.Hidden(kRecord), "record up: not hidden any more");
    hand.Press(kFile);
    Check(stack.ActiveLayer() == 1, "source still held, file again: the layer");
    hand.Release(kFile);
    hand.Release(kSource);
    stack.TakeReplays();

    // The first button: a short press gives its press back on release; a
    // long one, or one with an encoder used, does not.
    hand.Press(kSource);
    hand.Release(kSource);
    auto replays = stack.TakeReplays();
    Check(replays.size() == 1 && replays[0] == kSource, "a short source: its press on release");
    hand.Press(kSource);
    hand.Wait(600);
    hand.Release(kSource);
    Check(stack.TakeReplays().empty(), "a long source: no press");
    hand.Press(kSource);
    hand.Press(kFile);
    stack.MarkUsed();
    hand.Release(kFile);
    hand.Release(kSource);
    Check(stack.TakeReplays().empty(), "source with file pressed: no press");

    // A later button on the way to a longer combination: released before it
    // is found, its press comes back; once found, it gives nothing.
    Table secondary;
    secondary.Add({kSource}, 0);
    secondary.Add({kSource, kFile, kRecord}, 1);
    Stack second(secondary, 500);
    Hand hand2{second};
    hand2.Press(kSource);
    hand2.Press(kFile);
    Check(second.Hidden(kFile) && second.ActiveLayer() == 0, "source, file: file hidden, source's layer");
    hand2.Release(kFile);
    replays = second.TakeReplays();
    Check(replays.size() == 1 && replays[0] == kFile, "file up before record: its press on release");
    hand2.Press(kFile);
    hand2.Press(kRecord);
    hand2.Release(kRecord);
    hand2.Release(kFile);
    Check(second.TakeReplays().empty(), "source, file, record found: file gives no press");
    hand2.Release(kSource);
    second.TakeReplays();

    // Five buttons.
    for (int pin : {kReset, kRecord, kFreeze, kSource, kFile}) hand.Press(pin);
    Check(stack.ActiveLayer() == 3, "all five in order: their layer");
    for (int pin : {kFile, kSource, kFreeze, kRecord, kReset}) hand.Release(pin);
    Check(stack.Active().empty(), "all up");

    // Two buttons down in one pass: in pin order (source 5 before file 7).
    hand.down[kSource] = hand.down[kFile] = true;
    hand.Pass();
    Check(stack.ActiveLayer() == 1, "source and file in one pass: source, file");
    hand.down[kSource] = hand.down[kFile] = false;
    hand.Pass();

    // Reset forgets the path.
    hand.Press(kSource);
    stack.Reset();
    Check(!stack.Hidden(kSource), "reset: nothing hidden");

    std::printf("%s (%d failures)\n", failures ? "FAILED" : "all combination tests passed", failures);
    return failures ? 1 : 0;
}

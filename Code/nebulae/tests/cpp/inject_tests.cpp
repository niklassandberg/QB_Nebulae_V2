// The test builds' input injection (inject.h): lines through the FIFO
// override the fake hardware's codes, pins and steps until released.

#include <fcntl.h>
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <string>

#include "fake_nebio.h"
#include "host/inject.h"
#include "controls/inputs.h"

using namespace neb;

namespace {

int failures = 0;

void Check(bool aOk, const std::string &aWhat) {
    if (aOk) return;
    ++failures;
    std::printf("FAILED: %s\n", aWhat.c_str());
}

void Send(const std::string &aLines) {
    int fd = open(kInjectFifo, O_WRONLY | O_NONBLOCK);
    Check(fd >= 0, "the FIFO opens for writing");
    if (fd < 0) return;
    Check(write(fd, aLines.data(), aLines.size()) == static_cast<ssize_t>(aLines.size()), "written");
    close(fd);
}

// AdcData's readings of a code (control.cpp).
double Pot(int aCode) { return (aCode >> 3) / 511.0; }
double Cv(int aCode) { return ((4095.0 - aCode) - 2047.0) / 2047.0; }

}  // namespace

int main() {
    fakes::FakeNebioC real;
    real.mAdc[8 + 2] = 100;
    real.mGpio[23] = 1;
    real.mSr = 0;
    real.mEncIds = {{6, 11}, {17, 12}};
    InjectNebioC inject(real);
    Check(inject.EncoderId(6, 13) == 11, "the speed encoder's id passes through");
    Check(inject.EncoderId(17, 27) == 12, "the pitch encoder's id passes through");
    int adc[16], gpio[64];

    Send("pot density 0.8\ncv blend -0.5\nbutton file 1\ngate file 1\ngate source 1\nenc pitch 3\n");
    inject.Snapshot();
    inject.AdcCodes(adc, 16);
    inject.GpioLevels(gpio, 64);
    Check(std::fabs(Pot(adc[8 + 2]) - 0.8) < 0.002, "pot density 0.8");
    Check(std::fabs(Cv(adc[3]) + 0.5) < 0.001, "cv blend -0.5");
    Check(inject.SrBits() == ((1 << kPinNext) | (1 << kPinSourceGate)), "file button and source gate");
    Check(gpio[23] == 0, "a high file gate reads 0");
    Check(inject.EncoderSteps(12) == 3, "three pitch steps");
    Check(inject.EncoderSteps(12) == 0, "the steps once only");
    Check(inject.EncoderSteps(11) == 0, "no speed steps");

    Send("release pot density\nrelease gate file\n");
    inject.Snapshot();
    inject.AdcCodes(adc, 16);
    inject.GpioLevels(gpio, 64);
    Check(adc[8 + 2] == 100, "density back to the hardware");
    Check(std::fabs(Cv(adc[3]) + 0.5) < 0.001, "blend's cv still held");
    Check(gpio[23] == 1, "file gate back to the hardware");

    Send("load supercollider my instr \nnonsense 1 2\npot nothing 0.5\n");
    inject.Snapshot();
    auto load = inject.TakeLoad();
    Check(load && load->first == "supercollider" && load->second == "my instr", "load with a space");
    Check(!inject.TakeLoad(), "the load once only");

    // Half a line waits for its end.
    Send("button res");
    inject.Snapshot();
    Check(inject.SrBits() == ((1 << kPinNext) | (1 << kPinSourceGate)), "half a line: nothing yet");
    Send("et 1\nrelease\n");
    inject.Snapshot();
    inject.AdcCodes(adc, 16);
    Check(inject.SrBits() == 0 && std::fabs(Cv(adc[3]) - Cv(0)) < 1e-9, "release: all back");

    if (failures == 0) std::printf("inject_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}

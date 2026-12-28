#include "host/inject.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <sstream>
#include <vector>

#include "controls/inputs.h"
#include "host/nebio.h"
#include "util/textnum.h"

namespace neb {

namespace {

struct Named {
    const char *mName;
    int mIndex;
};

// The ADC channels of controlhandler.cpp's table and the pins of inputs.h,
// controlhandler.h and ui.h.
constexpr Named kPots[] = {{"start", 0},   {"size", 6},  {"blend", 1},
                           {"density", 2}, {"overlap", 7}, {"window", 5}};
constexpr Named kCvs[] = {{"speed", 1},   {"pitch", 4},   {"start", 0},   {"size", 6},
                          {"blend", 3},   {"density", 2}, {"overlap", 7}, {"window", 5}};
constexpr Named kButtons[] = {{"record", kPinRecord}, {"file", kPinNext}, {"source", kPinSource},
                              {"reset", kPinReset},   {"freeze", kPinFreeze}};
// The source gate is on the shift register (bit kPinSourceGate), the others on GPIO.
constexpr Named kGates[] = {{"record", 24}, {"file", 23}, {"reset", 25}, {"freeze", 4}};
// Pin A of each encoder (ui.h): speed is index 0, pitch 1.
constexpr Named kEncoderPins[] = {{"speed", 6}, {"pitch", 17}};

template <size_t N>
int Find(const Named (&aTable)[N], const std::string &aName) {
    for (const Named &n : aTable)
        if (aName == n.mName) return n.mIndex;
    return -1;
}

}  // namespace

InjectNebioC::InjectNebioC(NebioC &aReal) : mReal(aReal) {
    std::fill(std::begin(mAdc), std::end(mAdc), -1);
    std::fill(std::begin(mGpio), std::end(mGpio), -1);
    std::fill(std::begin(mSr), std::end(mSr), -1);
    unlink(kInjectFifo);
    if (mkfifo(kInjectFifo, 0666) != 0) {
        NLOG(mLog, ERROR, "no %s: %s", kInjectFifo, std::strerror(errno));
        return;
    }
    // mkfifo's mode goes through the umask; anyone may write test lines.
    chmod(kInjectFifo, 0666);
    mFd = open(kInjectFifo, O_RDONLY | O_NONBLOCK);
    mKeepFd = open(kInjectFifo, O_WRONLY | O_NONBLOCK);
    NLOG(mLog, WARNING, "test build: inputs injected from %s", kInjectFifo);
}

InjectNebioC::~InjectNebioC() {
    if (mKeepFd >= 0) close(mKeepFd);
    if (mFd >= 0) close(mFd);
    unlink(kInjectFifo);
}

std::optional<std::pair<std::string, std::string>> InjectNebioC::TakeLoad() {
    std::lock_guard<std::mutex> lock(mMutex);
    auto load = mLoad;
    mLoad.reset();
    return load;
}

void InjectNebioC::ReadFifo() {
    if (mFd < 0) return;
    char buffer[512];
    ssize_t n;
    while ((n = read(mFd, buffer, sizeof buffer)) > 0) mPartial.append(buffer, static_cast<size_t>(n));
    size_t end;
    while ((end = mPartial.find('\n')) != std::string::npos) {
        std::string line = mPartial.substr(0, end);
        mPartial.erase(0, end + 1);
        if (line.find_first_not_of(" \t\r") != std::string::npos) Apply(line);
    }
}

void InjectNebioC::Apply(const std::string &aLine) {
    std::istringstream in(aLine);
    std::vector<std::string> words;
    for (std::string w; in >> w;) words.push_back(w);
    bool ok = true;
    if (words[0] == "load" && words.size() >= 3) {
        // The instrument is the rest of the line: a name may hold spaces.
        size_t at = aLine.find(words[1]) + words[1].size();
        size_t from = aLine.find_first_not_of(" \t", at);
        size_t to = aLine.find_last_not_of(" \t\r");
        mLoad = {words[1], aLine.substr(from, to + 1 - from)};
    } else if (words[0] == "release" && words.size() == 1) {
        std::fill(std::begin(mAdc), std::end(mAdc), -1);
        std::fill(std::begin(mGpio), std::end(mGpio), -1);
        std::fill(std::begin(mSr), std::end(mSr), -1);
    } else if (words[0] == "release" && words.size() == 3) {
        ok = Set(words[1], words[2], std::nullopt);
    } else if (words.size() == 3 && ParseDouble(words[2])) {
        ok = Set(words[0], words[1], ParseDouble(words[2]));
    } else {
        ok = false;
    }
    if (ok)
        NLOG(mLog, INFO, "%s", aLine.c_str());
    else
        NLOG(mLog, ERROR, "not understood: %s", aLine.c_str());
}

// No aValue: back to the hardware.
bool InjectNebioC::Set(const std::string &aKind, const std::string &aName, std::optional<double> aValue) {
    double v = aValue.value_or(0.0);
    if (aKind == "pot" && Find(kPots, aName) >= 0) {
        // AdcData::GetPot: (code >> 3) / 511.
        int code = static_cast<int>(std::lround(std::clamp(v, 0.0, 1.0) * 511.0)) << 3;
        mAdc[nebio::kAdcPot * 8 + Find(kPots, aName)] = aValue ? code : -1;
    } else if (aKind == "cv" && Find(kCvs, aName) >= 0) {
        // AdcData::GetCv: ((4095 - code) - 2047) / 2047.
        int code = 2048 - static_cast<int>(std::lround(std::clamp(v, -1.0, 1.0) * 2047.0));
        mAdc[nebio::kAdcCv * 8 + Find(kCvs, aName)] = aValue ? std::clamp(code, 0, 4095) : -1;
    } else if (aKind == "button" && Find(kButtons, aName) >= 0) {
        mSr[Find(kButtons, aName)] = aValue ? v != 0.0 : -1;
    } else if (aKind == "gate" && aName == "source") {
        mSr[kPinSourceGate] = aValue ? v != 0.0 : -1;
    } else if (aKind == "gate" && Find(kGates, aName) >= 0) {
        // The gate inputs are inverted: a high gate reads 0 (inputs.h Switch).
        mGpio[Find(kGates, aName)] = aValue ? v == 0.0 : -1;
    } else if (aKind == "enc" && aValue && Find(kEncoderPins, aName) >= 0) {
        mEncoderSteps[aName == "speed" ? 0 : 1] += static_cast<int>(v);
    } else {
        return false;
    }
    return true;
}

long long InjectNebioC::Snapshot() {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        ReadFifo();
    }
    return mReal.Snapshot();
}

int InjectNebioC::SrBits() {
    int bits = mReal.SrBits();
    std::lock_guard<std::mutex> lock(mMutex);
    for (int i = 0; i < 8; ++i) {
        if (mSr[i] < 0) continue;
        bits = mSr[i] ? (bits | (1 << i)) : (bits & ~(1 << i));
    }
    return bits;
}

int InjectNebioC::AdcCodes(int *aOut, int aN) {
    int n = mReal.AdcCodes(aOut, aN);
    std::lock_guard<std::mutex> lock(mMutex);
    for (int i = 0; i < std::min(aN, kAdcs); ++i)
        if (mAdc[i] >= 0) aOut[i] = mAdc[i];
    return n;
}

int InjectNebioC::GpioLevels(int *aOut, int aN) {
    int n = mReal.GpioLevels(aOut, aN);
    std::lock_guard<std::mutex> lock(mMutex);
    for (int i = 0; i < std::min(aN, kPins); ++i)
        if (mGpio[i] >= 0) aOut[i] = mGpio[i];
    return n;
}

int InjectNebioC::EncoderId(int aPinA, int aPinB) {
    int id = mReal.EncoderId(aPinA, aPinB);
    std::lock_guard<std::mutex> lock(mMutex);
    for (int i = 0; i < kEncoders; ++i)
        if (kEncoderPins[i].mIndex == aPinA) mEncoderId[i] = id;
    return id;
}

int InjectNebioC::EncoderSteps(int aId) {
    int steps = mReal.EncoderSteps(aId);
    std::lock_guard<std::mutex> lock(mMutex);
    for (int i = 0; i < kEncoders; ++i) {
        if (aId < 0 || mEncoderId[i] != aId) continue;
        steps += mEncoderSteps[i];
        mEncoderSteps[i] = 0;
    }
    return steps;
}

}  // namespace neb

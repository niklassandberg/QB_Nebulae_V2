#include "engines/engineoptions.h"

#include <algorithm>
#include <cstdlib>

namespace neb {

std::string JackUnit(const JackSettings &aS) {
    return "jack@" + std::to_string(std::get<0>(aS)) + "-" + std::to_string(std::get<1>(aS)) + "-" +
           std::to_string(std::get<2>(aS)) + ".service";
}

JackSettings EngineOptions::Jack(const std::string &aInstr, const NebConfig &aConfig) const {
    auto read = [&](std::optional<int> (NebConfig::*aGet)(std::string *) const, int aDef) {
        std::string error;
        auto value = (aConfig.*aGet)(&error);
        if (value) return *value;
        NLOG(mLog, WARNING, "%s: %s, using %d", aInstr.c_str(), error.c_str(), aDef);
        return aDef;
    };
    int period = read(&NebConfig::BlockSize, kDefaultBlockSize);
    int periods = read(&NebConfig::NPeriods, kDefaultNperiods);
    int wished = read(&NebConfig::SampleRate, kDefaultSampleRate);
    std::vector<int> rates = mHost.CardRates();
    int rate = *std::min_element(rates.begin(), rates.end(), [&](int aA, int aB) {
        return std::make_pair(std::abs(aA - wished), -aA) <
               std::make_pair(std::abs(aB - wished), -aB);
    });
    if (rate != wished) {
        std::string list;
        for (int r : rates) list += (list.empty() ? "" : ", ") + std::to_string(r);
        NLOG(mLog, WARNING, "%s: -r %d is not possible on this card (%s): using %d", aInstr.c_str(),
             wished, list.c_str(), rate);
    }
    return {period, periods, rate};
}

// An own buffer (scsynth's, a program's) needs -Z a multiple of JACK's period
// and of -z, and without -Z a block (-z) at most JACK's period: else
// scsynth would be silent.
EngineBuffer EngineOptions::Buffer(const std::string &aInstr, const NebConfig &aConfig,
                                   int aPeriod) const {
    EngineBuffer out;
    std::string error;
    if (auto z = aConfig.EngineBlockSize(&error))
        out.blockSize = *z;
    else
        NLOG(mLog, WARNING, "%s: %s, using %d", aInstr.c_str(), error.c_str(), out.blockSize);
    if (auto buffer = aConfig.OwnBuffer(&error))
        out.buffer = *buffer;
    else
        NLOG(mLog, WARNING, "%s: %s, using none", aInstr.c_str(), error.c_str());
    if (out.buffer > aPeriod && (out.buffer % aPeriod || out.buffer % out.blockSize)) {
        NLOG(mLog, WARNING,
             "%s: -Z %d is not a multiple of JACK's period (%d) and -z (%d): no own buffer",
             aInstr.c_str(), out.buffer, aPeriod, out.blockSize);
        out.buffer = 0;
    }
    if (out.buffer > 0 && out.buffer <= aPeriod) {
        NLOG(mLog, WARNING, "%s: -Z %d is not larger than JACK's period (%d): no own buffer",
             aInstr.c_str(), out.buffer, aPeriod);
        out.buffer = 0;
    }
    if (out.buffer == 0 && out.blockSize > aPeriod) {
        NLOG(mLog, WARNING, "%s: -z %d is larger than JACK's period (%d) without -Z: -z %d",
             aInstr.c_str(), out.blockSize, aPeriod, aPeriod);
        out.blockSize = aPeriod;
    }
    return out;
}

// Pd's -callback mode cuts each JACK period to whole Pd blocks (64): at a
// smaller period it is silent. Without -callback, JACK's callback fills and
// empties a ring of -audiobuf ms (whole blocks, at least JACK's period) and
// wakes Pd's thread, which computes a block when one fits (s_audio_jack.c);
// Pd's own delay is the ring plus a block. Pd needs a ring of one block (less
// is silent); Nebulae gives it a period and a block: Pd's messages (a
// soundfiler read, a burst) run in its audio thread between blocks, and the
// extra block is their room. Measured: Resources/engine_build/puredata/test.
int EngineOptions::PdAudioBuf(const std::string &aInstr, const NebConfig &aConfig,
                              const JackSettings &aJack) const {
    constexpr int kPdBlock = 64;
    int period = std::get<0>(aJack);
    int rate = std::get<2>(aJack);
    std::string error;
    auto ms = aConfig.PdAudioBuf(&error);
    if (!ms) {
        NLOG(mLog, WARNING, "%s: %s, using none", aInstr.c_str(), error.c_str());
        ms = 0;
    }
    if (*ms == 0 && period % kPdBlock == 0) return 0;
    auto ringFrames = [&](int aMs) {
        return std::max(static_cast<int>(1LL * aMs * rate / 1000) / kPdBlock * kPdBlock, period);
    };
    int need = (period + 2 * kPdBlock - 1) / kPdBlock * kPdBlock;
    int out = std::max(*ms, 1);
    while (ringFrames(out) < need && out < 1000) ++out;
    if (*ms == 0)
        NLOG(mLog, WARNING,
             "%s: JACK's period (%d) is not a multiple of Pd's block (%d): -audiobuf %d",
             aInstr.c_str(), period, kPdBlock, out);
    else if (out != *ms)
        NLOG(mLog, WARNING, "%s: -audiobuf %d is too small for JACK's period (%d): -audiobuf %d",
             aInstr.c_str(), *ms, period, out);
    return out;
}

}  // namespace neb

// The Csound orchestra and score of an instrument: its .instr
// body behind Nebulae's channels, one table per audio file.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "config/nebconfig.h"
#include "host/filehandler.h"

namespace neb {

// The orchestra's channel exports and data buffers.
extern const char *const kOrcHeader;
// The first audio file's table; the files follow it.
constexpr int kFirstAudioTable = 400;

// "setksmps <ksmps>" as the first line of every instr block.
std::string WithLocalKsmps(const std::string &aBody, long long aKsmps);
// The numbers and names after each "instr", as written.
std::vector<std::string> InstrIds(const std::string &aBody);

class Conductor {
public:
    // config: the instrument's nebconfig block (Nebulae reads it once per start);
    // the audio files as RefreshFileHandler() last found them.
    void GenerateOrc(const std::string &aInstr, const std::string &aInstrBank, const NebConfig &aConfig);
    long long NumFiles() const { return mFilehandler->NumFiles(); }
    ConfigBlock GetConfigBlock() const { return mConfig->AsConfigBlock(); }
    void RefreshFileHandler();

    std::string mSource = "instr";
    std::string mInstr = "granular_test";
    std::string mDir = "/home/alarm/audio/";
    // The generated csd, for reading it later.
    std::string mLogPath = "/home/alarm/QB_Nebulae_V2/Code/log/formattedcsd.txt";
    std::string mPreamble, mOrcheader, mArrayinitlines, mCurOrc, mCurSco;
    std::unique_ptr<FileHandler> mFilehandler;

    // Live mode: one Csound instance for every instrument, at this ksmps (0:
    // each instrument's own, an instance of its own).
    int mSharedKsmps = 0;
    // The running instance's audio files, as its tables hold them.
    std::vector<std::string> mInstanceFiles;
    // What compiles into the running instance (mCurOrc/mCurSco start a new one).
    std::string mWarmOrc, mWarmSco;
    // The instruments of the orchestra just generated.
    std::vector<std::string> mInstrIds;
    // Why the instrument does not run at its own ksmps, else empty.
    std::string mKsmpsNote;

private:
    std::optional<NebConfig> mConfig;
};

}  // namespace neb

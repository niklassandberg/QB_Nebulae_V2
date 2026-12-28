// The Csound orchestra and score of an instrument: its .instr
// body behind Nebulae's channels, one table per audio file.
#pragma once

#include <memory>
#include <optional>
#include <string>

#include "host/filehandler.h"
#include "config/nebconfig.h"

namespace neb {

// The orchestra's channel exports and data buffers.
extern const char *const kOrcHeader;

class Conductor {
public:
    // config: the instrument's nebconfig block (Nebulae reads it once per start).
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

private:
    std::optional<NebConfig> mConfig;
};

}  // namespace neb

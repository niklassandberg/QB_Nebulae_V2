// conductor.py: the Csound orchestra and score of an instrument: its .instr
// body behind Nebulae's channels, one table per audio file.
#pragma once

#include <memory>
#include <optional>
#include <string>

#include "filehandler.h"
#include "nebconfig.h"

namespace neb {

// The orchestra's channel exports and data buffers.
extern const char *const ORC_HEADER;

class Conductor {
public:
    // config: the instrument's nebconfig block (read once by nebulae.py).
    void generate_orc(const std::string &instr, const std::string &instr_bank, const NebConfig &config);
    long long numFiles() const { return filehandler->numFiles(); }
    OrderedDict getConfigDict() const { return config->asDict(); }
    void refreshFileHandler();

    std::string source = "instr";
    std::string instr = "granular_test";
    std::string dir = "/home/alarm/audio/";
    // The generated csd, for reading it later.
    std::string logPath = "/home/alarm/QB_Nebulae_V2/Code/log/formattedcsd.txt";
    std::string preamble, orcheader, arrayinitlines, curOrc, curSco;
    std::unique_ptr<FileHandler> filehandler;

private:
    std::optional<NebConfig> config;
};

}  // namespace neb

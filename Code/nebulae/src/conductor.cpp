#include "conductor.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "settings.h"

namespace neb {

const char *const kOrcHeader = R"(
; File-Looping Orc
nchnls=2
0dbfs=1
; primary controls
gkpitch chnexport "pitch", 1
gkspeed chnexport "speed", 1
gkloopstart chnexport "start", 1
gkloopsize chnexport "size", 1
gkdensity chnexport "density", 1
gkoverlap chnexport "overlap", 1
gkwindow chnexport "window", 1
gkfilesel chnexport "file", 1
gkfreeze chnexport "freeze", 1
gkreset chnexport "reset", 1
gkblend chnexport "blend", 1
gkrecord chnexport "record", 1
gkfilestate chnexport "filestate", 1
gksource chnexport "source", 1
gksourcegate chnexport "sourcegate", 1
gksourcebuttonstate chnexport "source_state", 1
gkeol chnexport "eol", 2
gksizestatus chnexport "sizestatus", 2
gkrecordstatus chnexport "recordstatus", 2
gkbufferlength chnexport "bufferlength", 2
; secondary controls
gkloopstart_alt chnexport "start_alt", 1
gkloopsize_alt chnexport "size_alt", 1
gkdensity_alt chnexport "density_alt", 1
gkoverlap_alt chnexport "overlap_alt", 1
gkwindow_alt chnexport "window_alt", 1
gkfreeze_alt chnexport "freeze_alt", 1
gkrecord_alt chnexport "record_alt", 1
gkfile_alt chnexport "file_alt", 1
gkreset_alt chnexport "reset_alt", 1
gksource_alt chnexport "source_alt", 1
gkpitch_alt chnexport "pitch_alt", 1
gkblend_alt chnexport "blend_alt", 1
; data buffers -- 100 Files maximum
gilen[] init 100
gichn[] init 100
gSname[] init 100
gisr[] init 100
gipeak[] init 100
            )";

void Conductor::GenerateOrc(const std::string &aInstr, const std::string &aInstrBank, const NebConfig &aConfig) {
    RefreshFileHandler();
    instr = aInstr;
    orcheader = kOrcHeader;
    source = aInstrBank;
    mConfig = aConfig;
    preamble = "ksmps = " + mConfig->Value("ksmps", "128") + "\n";
    preamble += "sr = " + mConfig->Value("sr", "48000") + "\n";
    // The longest possible score, i1 running all of it.
    std::string isco = std::string("f 0 2147483641\n") + "i1 1 -10\n";
    std::string fsco, init = "\n";
    for (size_t i = 0; i < filehandler->files.size(); ++i) {
        const std::string &f = filehandler->files[i];
        std::string n = std::to_string(i);
        fsco += "f " + std::to_string(400 + i) + " 0 0 1 \"" + f + "\" 0 0 1\n";
        init += "gSname[" + n + "] = \"" + f + "\"\n";
        init += "gilen[" + n + "] filelen \"" + f + "\"\n";
        init += "gichn[" + n + "] filenchnls \"" + f + "\"\n";
        init += "gisr[" + n + "] filesr \"" + f + "\"\n";
        init += "gipeak[" + n + "] filepeak \"" + f + "\"\n";
    }
    init += "ginumfiles init " + std::to_string(NumFiles()) + "\n";
    arrayinitlines = init;
    curOrc = preamble + orcheader + arrayinitlines + mConfig->body;
    curSco = isco + fsco;

    if (gRemountFs) std::system("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh rw");
    std::error_code ec;
    auto logDir = std::filesystem::path(logPath).parent_path();
    if (!std::filesystem::is_directory(logDir, ec)) std::filesystem::create_directories(logDir, ec);
    std::ofstream f(logPath, std::ios::trunc);
    if (!f) {
        std::puts("Could not write log of current csd");
        return;
    }
    f << "Beginning of generated CSOUND Score/Orchestra" << curSco << curOrc << "End of generated CSOUND Score/Orchestra";
    f.close();
    if (gRemountFs) std::system("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh ro");
}

void Conductor::RefreshFileHandler() {
    filehandler = std::make_unique<FileHandler>(dir, std::vector<std::string>{".wav", ".aif", ".aiff", ".flac"});
}

}  // namespace neb

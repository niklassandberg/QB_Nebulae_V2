#include "engines/conductor.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "config/settings.h"
#include "util/textnum.h"

namespace neb {

namespace {

// "instr 1, 2" or "  instr Name ; comment": the text after instr, else empty.
std::string InstrHeader(const std::string &aLine) {
    size_t start = aLine.find_first_not_of(" \t");
    if (start == std::string::npos || aLine.compare(start, 5, "instr") != 0) return {};
    size_t after = start + 5;
    if (after >= aLine.size() || (aLine[after] != ' ' && aLine[after] != '\t')) return {};
    return aLine.substr(after, aLine.find(';', after) - after);
}

template <typename F>
void EachLine(const std::string &aText, F aFn) {
    size_t start = 0;
    while (start < aText.size()) {
        size_t nl = aText.find('\n', start);
        size_t end = nl == std::string::npos ? aText.size() : nl + 1;
        aFn(aText.substr(start, end - start));
        start = end;
    }
}

// Csound says nothing when an instrument's init is done: the score starts this
// right after i1, and its channel tells Nebulae (CsoundLib::Ready).
const char *const kReadyInstr = "\ninstr NebReady\nchnset 1, \"neb_ready\"\nturnoff\nendin\n";

}  // namespace

std::string WithLocalKsmps(const std::string &aBody, long long aKsmps) {
    std::string out;
    EachLine(aBody, [&](const std::string &aLine) {
        out += aLine;
        if (InstrHeader(aLine).empty()) return;
        if (out.back() != '\n') out += '\n';
        out += "setksmps " + std::to_string(aKsmps) + "\n";
    });
    return out;
}

std::vector<std::string> InstrIds(const std::string &aBody) {
    std::vector<std::string> ids;
    EachLine(aBody, [&](const std::string &aLine) {
        std::string header = InstrHeader(aLine);
        size_t start = 0;
        while (start < header.size()) {
            size_t end = std::min(header.find(',', start), header.size());
            std::string id = Strip(header.substr(start, end - start));
            if (!id.empty()) ids.push_back(id);
            start = end + 1;
        }
    });
    return ids;
}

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
    mInstr = aInstr;
    mOrcheader = kOrcHeader;
    mSource = aInstrBank;
    mConfig = aConfig;
    std::string ksmps = mConfig->Value("ksmps", "128");
    std::string body = mConfig->mBody;
    mKsmpsNote.clear();
    if (mSharedKsmps > 0) {
        // One instance for every instrument: its ksmps; an instrument that
        // wants less gets it per instr block (setksmps), one that wants more
        // runs at the instance's.
        long long wanted = ParseInt(ksmps).value_or(mSharedKsmps);
        if (wanted < mSharedKsmps && wanted > 0 && mSharedKsmps % wanted == 0)
            body = WithLocalKsmps(body, wanted);
        else if (wanted != mSharedKsmps)
            mKsmpsNote = "ksmps " + ksmps + " runs at " + std::to_string(mSharedKsmps);
        ksmps = std::to_string(mSharedKsmps);
    }
    mInstrIds = InstrIds(body);
    mPreamble = "ksmps = " + ksmps + "\n";
    mPreamble += "sr = " + mConfig->Value("sr", "48000") + "\n";
    // The longest possible score, i1 running all of it; NebReady right behind
    // it, so its init ends when instr 1's has.
    std::string isco = std::string("f 0 2147483641\n") + "i1 1 -10\ni \"NebReady\" 1 0.01\n";
    std::string fsco, init = "\n";
    for (size_t i = 0; i < mFilehandler->mFiles.size(); ++i) {
        const std::string &f = mFilehandler->mFiles[i];
        std::string n = std::to_string(i);
        fsco += "f " + std::to_string(400 + i) + " 0 0 1 \"" + f + "\" 0 0 1\n";
        init += "gSname[" + n + "] = \"" + f + "\"\n";
        init += "gilen[" + n + "] filelen \"" + f + "\"\n";
        init += "gichn[" + n + "] filenchnls \"" + f + "\"\n";
        init += "gisr[" + n + "] filesr \"" + f + "\"\n";
        init += "gipeak[" + n + "] filepeak \"" + f + "\"\n";
    }
    init += "ginumfiles init " + std::to_string(NumFiles()) + "\n";
    mArrayinitlines = init;
    mCurOrc = mPreamble + mOrcheader + mArrayinitlines + body + kReadyInstr;
    mCurSco = isco + fsco;
    // Into a running instance: its header and channels stay, and so do the
    // audio files' tables while the files are the same. Csound 6 never frees
    // a compile's global code, so only what is new is compiled.
    bool sameFiles = mInstanceFiles == mFilehandler->mFiles;
    mWarmOrc = (sameFiles ? std::string() : mArrayinitlines) + body + kReadyInstr;
    mWarmSco = "i1 0 -10\ni \"NebReady\" 0 0.01\n" + (sameFiles ? std::string() : fsco);

    if (gRemountFs) std::system("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh rw");
    std::error_code ec;
    auto logDir = std::filesystem::path(mLogPath).parent_path();
    if (!std::filesystem::is_directory(logDir, ec)) std::filesystem::create_directories(logDir, ec);
    std::ofstream f(mLogPath, std::ios::trunc);
    if (!f) {
        std::puts("Could not write log of current csd");
        return;
    }
    f << "Beginning of generated CSOUND Score/Orchestra" << mCurSco << mCurOrc << "End of generated CSOUND Score/Orchestra";
    f.close();
    if (gRemountFs) std::system("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh ro");
}

void Conductor::RefreshFileHandler() {
    mFilehandler = std::make_unique<FileHandler>(mDir, std::vector<std::string>{".wav", ".aif", ".aiff", ".flac"});
}

}  // namespace neb

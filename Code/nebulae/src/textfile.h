// Text files a person can edit are UTF-8, with or without a
// BOM; \r\n and \r line ends read as \n. Any other encoding:
// fatal::BadFile().
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace neb {
namespace textfile {

// Why a file could not be read: errno (ENOENT: it does not exist, EILSEQ: it
// is not UTF-8) and a text for the log.
struct ReadError {
    int code = 0;
    std::string text;
};

// nullopt when it cannot be read. Not UTF-8 stops Nebulae (fatal::BadFile);
// only without that stop (the tests, the build step) it is EILSEQ here.
std::optional<std::string> Decode(const std::string &aData, const std::string &aPath, ReadError *aError = nullptr);
std::optional<std::string> Read(const std::string &aPath, ReadError *aError = nullptr);
// Every line ends with "\n" but the last.
std::optional<std::vector<std::string>> Lines(const std::string &aPath, ReadError *aError = nullptr);

// Written to aPath.new, synced, renamed onto aPath and the folder synced: a
// power cut leaves the old file or the new one, never a part. False and
// aError when it could not be written.
bool WriteAtomic(const std::string &aPath, const std::string &aText, std::string &aError);

}  // namespace textfile
}  // namespace neb

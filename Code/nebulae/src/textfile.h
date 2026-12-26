// textfile.py: text files a person can edit are UTF-8, with or without a
// BOM; \r\n and \r line ends read as \n. Any other encoding:
// fatal::BadFile().
#pragma once

#include <string>
#include <vector>

namespace neb {
namespace textfile {

std::string Decode(const std::string &aData, const std::string &aPath);
// PyError FileNotFoundError, PermissionError, IsADirectoryError or OSError.
std::string Read(const std::string &aPath);
// As iterating a file in text mode: every line ends with "\n" but the last.
std::vector<std::string> Lines(const std::string &aPath);

// Written to aPath.new, synced, renamed onto aPath and the folder synced: a
// power cut leaves the old file or the new one, never a part. False and
// aError when it could not be written.
bool WriteAtomic(const std::string &aPath, const std::string &aText, std::string &aError);

// The PyError types that are OSError subclasses in Python.
bool IsOsError(const std::string &aType);

}  // namespace textfile
}  // namespace neb

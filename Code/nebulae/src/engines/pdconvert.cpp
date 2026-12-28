#include "engines/pdconvert.h"

#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <utility>
#include <vector>

#include "util/classlogger.h"
#include "util/textnum.h"
#include "config/settings.h"
#include "util/textfile.h"

namespace neb::pdconvert {

namespace fs = std::filesystem;

namespace {

Logger &Log() {
    static Logger sL("PdConvert");
    return sL;
}

const char *const kObjects[] = {"#X obj",  "#X msg",        "#X text",    "#X floatatom",
                               "#X symbolatom", "#X listbox", "#X restore"};
const std::regex kNetreceive(R"(#X obj (-?\d+) (-?\d+) netreceive( .*)?)");
const std::regex kConnect(R"(#X connect (\d+) (\d+) (\d+) (\d+))");
const std::regex kConnectFrom0(R"(#X connect \d+ 0 (\d+) (\d+))");

bool StartsWith(const std::string &aS, const std::string &aP) { return aS.compare(0, aP.size(), aP) == 0; }

std::string Norm(const std::string &aS) {
    std::istringstream in(aS);
    std::string word, out;
    while (in >> word) out += (out.empty() ? "" : " ") + word;
    return out;
}

std::vector<std::string> Split(const std::string &aS) {
    std::istringstream in(aS);
    std::vector<std::string> out;
    std::string word;
    while (in >> word) out.push_back(word);
    return out;
}

// The TCP link: [netreceive 3000] or [netreceive 3000 0]; "-u" or a
// protocol 1 is UDP, "-b" binary.
bool IsTcp(const std::vector<std::string> &aArgs) {
    return aArgs == std::vector<std::string>{"3000"} || aArgs == std::vector<std::string>{"3000", "0"};
}

bool IsOsc(const std::vector<std::string> &aArgs) {
    bool u = false, b = false;
    std::vector<std::string> rest;
    for (auto &a : aArgs) {
        if (!a.empty() && a[0] == '-') {
            u = u || a == "-u";
            b = b || a == "-b";
        } else {
            rest.push_back(a);
        }
    }
    return u && b && !rest.empty() && rest[0] == "3000";
}

// [statement, its terminator]: a ";" not after a backslash, spaces or tabs,
// a newline.
using Part = std::pair<std::string, std::string>;

std::vector<Part> Statements(const std::string &aText) {
    std::vector<Part> parts;
    size_t pos = 0;
    for (size_t i = 0; i < aText.size(); ++i) {
        if (aText[i] != ';' || (i > 0 && aText[i - 1] == '\\')) continue;
        size_t j = i + 1;
        while (j < aText.size() && (aText[j] == ' ' || aText[j] == '\t')) ++j;
        if (j < aText.size() && aText[j] == '\r') ++j;
        if (j >= aText.size() || aText[j] != '\n') continue;
        parts.emplace_back(aText.substr(pos, i - pos), aText.substr(i, j + 1 - i));
        pos = j + 1;
        i = j;
    }
    if (!Strip(aText.substr(pos)).empty()) parts.emplace_back(aText.substr(pos), "");
    return parts;
}

struct Canvas {
    int objects = 0;
    int lastObj = -1;
    int close = -1;
};

std::string WithoutWidth(const std::string &aT) {
    static const std::regex kWidth(R"(, f \d+$)");
    return std::regex_replace(aT, kWidth, "");
}

}  // namespace

std::optional<std::string> Convert(const std::string &aText, std::string &aError) {
    auto fail = [&](const std::string &aWhy) {
        aError = aWhy;
        return std::nullopt;
    };
    std::string nl = aText.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::vector<Part> list = Statements(aText);
    std::vector<int> canvasOf, stack;
    std::vector<Canvas> canvases;
    // (canvas, object number, statement)
    std::vector<std::tuple<int, int, int>> tcp;
    int osc = 0;
    for (auto &[stmt, term] : list) {
        std::string t = Norm(stmt);
        if (StartsWith(t, "#N canvas")) {
            canvases.push_back(Canvas());
            stack.push_back(static_cast<int>(canvases.size()) - 1);
            canvasOf.push_back(stack.back());
            continue;
        }
        if (StartsWith(t, "#X restore") && stack.size() > 1) {
            canvases[stack.back()].close = static_cast<int>(canvasOf.size());
            stack.pop_back();
        }
        if (stack.empty()) return fail("not a Pd patch");
        int c = stack.back();
        canvasOf.push_back(c);
        bool object = false;
        for (auto *o : kObjects) object = object || StartsWith(t, o);
        if (object) {
            std::smatch m;
            std::string bare = WithoutWidth(t);
            if (std::regex_match(bare, m, kNetreceive)) {
                std::vector<std::string> args = Split(m[3].str());
                if (IsTcp(args))
                    tcp.emplace_back(c, canvases[c].objects, static_cast<int>(canvasOf.size()) - 1);
                else if (IsOsc(args))
                    ++osc;
            }
            canvases[c].objects += 1;
            canvases[c].lastObj = static_cast<int>(canvasOf.size()) - 1;
        }
    }
    if (tcp.empty()) return std::nullopt;
    if (tcp.size() > 1 || osc) return fail("more than one [netreceive " + std::to_string(kPort) + "]");
    auto [k, nr, nrIndex] = tcp[0];
    Canvas &c = canvases[k];
    std::vector<int> links;
    for (size_t i = 0; i < list.size(); ++i) {
        std::smatch m;
        std::string t = Norm(list[i].first);
        if (canvasOf[i] != k || !std::regex_match(t, m, kConnect)) continue;
        int src = std::stoi(m[1]), outlet = std::stoi(m[2]), dst = std::stoi(m[3]);
        if (dst == nr) return fail("something is connected into [netreceive " + std::to_string(kPort) + "]");
        if (src == nr) {
            if (outlet != 0)
                return fail("[netreceive " + std::to_string(kPort) + "]'s connection outlet is used (TCP only)");
            links.push_back(static_cast<int>(i));
        }
    }
    int oscparse = c.objects, trim = c.objects + 1;
    std::string term = ";" + nl;
    std::vector<std::optional<Part>> parts(list.begin(), list.end());
    std::string stmt = parts[nrIndex]->first;
    static const std::regex kTcpArgs(R"(netreceive 3000( 0)?(?=\s|,|$))");
    parts[nrIndex]->first =
        std::regex_replace(stmt, kTcpArgs, "netreceive -u -b 3000", std::regex_constants::format_first_only);
    std::smatch at;
    std::string normalised = Norm(stmt);
    std::regex_match(normalised, at, kNetreceive);
    int x = std::stoi(at[1]), y = std::stoi(at[2]);
    std::vector<std::optional<Part>> moved;
    for (int i : links) {
        std::smatch m;
        std::string t = Norm(parts[i]->first);
        std::regex_match(t, m, kConnectFrom0);
        moved.emplace_back(Part("#X connect " + std::to_string(trim) + " 0 " + m[1].str() + " " + m[2].str(), term));
        parts[i].reset();
    }
    std::vector<std::optional<Part>> newLinks = {
        Part("#X connect " + std::to_string(nr) + " 0 " + std::to_string(oscparse) + " 0", term),
        Part("#X connect " + std::to_string(oscparse) + " 0 " + std::to_string(trim) + " 0", term)};
    newLinks.insert(newLinks.end(), moved.begin(), moved.end());
    size_t close = c.close >= 0 ? static_cast<size_t>(c.close) : parts.size();
    // a last statement without its ";"
    if (close == parts.size() && parts.back() && parts.back()->second.empty()) parts.back()->second = term;
    parts.insert(parts.begin() + static_cast<long>(close), newLinks.begin(), newLinks.end());
    std::vector<std::optional<Part>> added = {
        Part("#X obj " + std::to_string(x) + " " + std::to_string(y + 25) + " oscparse", term),
        Part("#X obj " + std::to_string(x) + " " + std::to_string(y + 50) + " list trim", term)};
    parts.insert(parts.begin() + c.lastObj + 1, added.begin(), added.end());
    std::string out;
    for (auto &p : parts)
        if (p) out += p->first + p->second;
    return out;
}

std::string CopyPath(const std::string &aPath) {
    fs::path p(aPath);
    std::string name = p.filename().string();
    return (p.parent_path() / ("." + name.substr(0, name.size() - 3) + ".osc.pd")).string();
}

std::string ForNebulae(const std::string &aPath) {
    std::string copy = CopyPath(aPath);
    std::error_code ec1, ec2;
    auto copyTime = fs::last_write_time(copy, ec1);
    auto pathTime = fs::last_write_time(aPath, ec2);
    if (!ec1 && !ec2 && copyTime >= pathTime) return copy;
    std::string name = fs::path(aPath).filename().string();
    std::string error;
    auto text = textfile::Read(aPath);
    if (!text) {
        NLOG(Log(), WARNING, "%s: cannot be read: it gets no values", name.c_str());
        return aPath;
    }
    std::optional<std::string> converted = Convert(*text, error);
    if (!error.empty())
        NLOG(Log(), WARNING, "%s: cannot use it over OSC (%s): it gets no values", name.c_str(), error.c_str());
    if (!converted) return aPath;
    MountFs("rw");
    std::string err;
    bool written = textfile::WriteAtomic(copy, *converted, err);
    MountFs("ro");
    if (!written) {
        NLOG(Log(), ERROR, "%s: could not write the OSC copy: %s", name.c_str(), err.c_str());
        return aPath;
    }
    NLOG(Log(), INFO, "%s: old TCP patch, using an OSC copy", name.c_str());
    return copy;
}

}  // namespace neb::pdconvert

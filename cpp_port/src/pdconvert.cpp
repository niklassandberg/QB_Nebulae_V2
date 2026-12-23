#include "pdconvert.h"

#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <utility>
#include <vector>

#include "classlogger.h"
#include "pyvalue.h"
#include "settings.h"
#include "textfile.h"

namespace neb::pdconvert {

namespace fs = std::filesystem;

namespace {

Logger &log() {
    static Logger l("PdConvert");
    return l;
}

const char *const OBJECTS[] = {"#X obj",  "#X msg",        "#X text",    "#X floatatom",
                               "#X symbolatom", "#X listbox", "#X restore"};
const std::regex NETRECEIVE(R"(#X obj (-?\d+) (-?\d+) netreceive( .*)?)");
const std::regex CONNECT(R"(#X connect (\d+) (\d+) (\d+) (\d+))");
const std::regex CONNECT_FROM_0(R"(#X connect \d+ 0 (\d+) (\d+))");

bool startsWith(const std::string &s, const std::string &p) { return s.compare(0, p.size(), p) == 0; }

std::string norm(const std::string &s) {
    std::istringstream in(s);
    std::string word, out;
    while (in >> word) out += (out.empty() ? "" : " ") + word;
    return out;
}

std::vector<std::string> split(const std::string &s) {
    std::istringstream in(s);
    std::vector<std::string> out;
    std::string word;
    while (in >> word) out.push_back(word);
    return out;
}

// The TCP link: [netreceive 3000] or [netreceive 3000 0]; "-u" or a
// protocol 1 is UDP, "-b" binary.
bool isTcp(const std::vector<std::string> &args) {
    return args == std::vector<std::string>{"3000"} || args == std::vector<std::string>{"3000", "0"};
}

bool isOsc(const std::vector<std::string> &args) {
    bool u = false, b = false;
    std::vector<std::string> rest;
    for (auto &a : args) {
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

std::vector<Part> statements(const std::string &text) {
    std::vector<Part> parts;
    size_t pos = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != ';' || (i > 0 && text[i - 1] == '\\')) continue;
        size_t j = i + 1;
        while (j < text.size() && (text[j] == ' ' || text[j] == '\t')) ++j;
        if (j < text.size() && text[j] == '\r') ++j;
        if (j >= text.size() || text[j] != '\n') continue;
        parts.emplace_back(text.substr(pos, i - pos), text.substr(i, j + 1 - i));
        pos = j + 1;
        i = j;
    }
    if (!strip(text.substr(pos)).empty()) parts.emplace_back(text.substr(pos), "");
    return parts;
}

struct Canvas {
    int objects = 0;
    int last_obj = -1;
    int close = -1;
};

std::string withoutWidth(const std::string &t) {
    static const std::regex width(R"(, f \d+$)");
    return std::regex_replace(t, width, "");
}

}  // namespace

std::optional<std::string> convert(const std::string &text) {
    std::string nl = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::vector<Part> list = statements(text);
    std::vector<int> canvas_of, stack;
    std::vector<Canvas> canvases;
    // (canvas, object number, statement)
    std::vector<std::tuple<int, int, int>> tcp;
    int osc = 0;
    for (auto &[stmt, term] : list) {
        std::string t = norm(stmt);
        if (startsWith(t, "#N canvas")) {
            canvases.push_back(Canvas());
            stack.push_back(static_cast<int>(canvases.size()) - 1);
            canvas_of.push_back(stack.back());
            continue;
        }
        if (startsWith(t, "#X restore") && stack.size() > 1) {
            canvases[stack.back()].close = static_cast<int>(canvas_of.size());
            stack.pop_back();
        }
        if (stack.empty()) throw PyError("ValueError", "not a Pd patch");
        int c = stack.back();
        canvas_of.push_back(c);
        bool object = false;
        for (auto *o : OBJECTS) object = object || startsWith(t, o);
        if (object) {
            std::smatch m;
            std::string bare = withoutWidth(t);
            if (std::regex_match(bare, m, NETRECEIVE)) {
                std::vector<std::string> args = split(m[3].str());
                if (isTcp(args))
                    tcp.emplace_back(c, canvases[c].objects, static_cast<int>(canvas_of.size()) - 1);
                else if (isOsc(args))
                    ++osc;
            }
            canvases[c].objects += 1;
            canvases[c].last_obj = static_cast<int>(canvas_of.size()) - 1;
        }
    }
    if (tcp.empty()) return std::nullopt;
    if (tcp.size() > 1 || osc)
        throw PyError("ValueError", "more than one [netreceive " + std::to_string(PORT) + "]");
    auto [k, nr, nr_index] = tcp[0];
    Canvas &c = canvases[k];
    std::vector<int> links;
    for (size_t i = 0; i < list.size(); ++i) {
        std::smatch m;
        std::string t = norm(list[i].first);
        if (canvas_of[i] != k || !std::regex_match(t, m, CONNECT)) continue;
        int src = std::stoi(m[1]), outlet = std::stoi(m[2]), dst = std::stoi(m[3]);
        if (dst == nr)
            throw PyError("ValueError", "something is connected into [netreceive " + std::to_string(PORT) + "]");
        if (src == nr) {
            if (outlet != 0)
                throw PyError("ValueError",
                              "[netreceive " + std::to_string(PORT) + "]'s connection outlet is used (TCP only)");
            links.push_back(static_cast<int>(i));
        }
    }
    int oscparse = c.objects, trim = c.objects + 1;
    std::string term = ";" + nl;
    std::vector<std::optional<Part>> parts(list.begin(), list.end());
    std::string stmt = parts[nr_index]->first;
    static const std::regex tcpArgs(R"(netreceive 3000( 0)?(?=\s|,|$))");
    parts[nr_index]->first =
        std::regex_replace(stmt, tcpArgs, "netreceive -u -b 3000", std::regex_constants::format_first_only);
    std::smatch at;
    std::string normalised = norm(stmt);
    std::regex_match(normalised, at, NETRECEIVE);
    int x = std::stoi(at[1]), y = std::stoi(at[2]);
    std::vector<std::optional<Part>> moved;
    for (int i : links) {
        std::smatch m;
        std::string t = norm(parts[i]->first);
        std::regex_match(t, m, CONNECT_FROM_0);
        moved.emplace_back(Part("#X connect " + std::to_string(trim) + " 0 " + m[1].str() + " " + m[2].str(), term));
        parts[i].reset();
    }
    std::vector<std::optional<Part>> new_links = {
        Part("#X connect " + std::to_string(nr) + " 0 " + std::to_string(oscparse) + " 0", term),
        Part("#X connect " + std::to_string(oscparse) + " 0 " + std::to_string(trim) + " 0", term)};
    new_links.insert(new_links.end(), moved.begin(), moved.end());
    size_t close = c.close >= 0 ? static_cast<size_t>(c.close) : parts.size();
    // a last statement without its ";"
    if (close == parts.size() && parts.back() && parts.back()->second.empty()) parts.back()->second = term;
    parts.insert(parts.begin() + static_cast<long>(close), new_links.begin(), new_links.end());
    std::vector<std::optional<Part>> added = {
        Part("#X obj " + std::to_string(x) + " " + std::to_string(y + 25) + " oscparse", term),
        Part("#X obj " + std::to_string(x) + " " + std::to_string(y + 50) + " list trim", term)};
    parts.insert(parts.begin() + c.last_obj + 1, added.begin(), added.end());
    std::string out;
    for (auto &p : parts)
        if (p) out += p->first + p->second;
    return out;
}

std::string copyPath(const std::string &path) {
    fs::path p(path);
    std::string name = p.filename().string();
    return (p.parent_path() / ("." + name.substr(0, name.size() - 3) + ".osc.pd")).string();
}

std::string forNebulae(const std::string &path) {
    std::string copy = copyPath(path);
    std::error_code ec1, ec2;
    auto copyTime = fs::last_write_time(copy, ec1);
    auto pathTime = fs::last_write_time(path, ec2);
    if (!ec1 && !ec2 && copyTime >= pathTime) return copy;
    std::string name = fs::path(path).filename().string();
    std::optional<std::string> converted;
    try {
        converted = convert(textfile::read(path));
    } catch (const PyError &e) {
        if (e.type != "ValueError") throw;
        NLOG(log(), WARNING, "%s: cannot use it over OSC (%s): it gets no values", name.c_str(), e.what());
        return path;
    }
    if (!converted) return path;
    mountFs("rw");
    {
        std::ofstream f(copy, std::ios::binary | std::ios::trunc);
        f << *converted;
    }
    mountFs("ro");
    NLOG(log(), INFO, "%s: old TCP patch, using an OSC copy", name.c_str());
    return copy;
}

}  // namespace neb::pdconvert

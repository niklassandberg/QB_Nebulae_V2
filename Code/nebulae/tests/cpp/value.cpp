#include "value.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace neb {

std::string PyRepr(double aX) {
    if (std::isnan(aX)) return "nan";
    if (std::isinf(aX)) return aX > 0 ? "inf" : "-inf";
    if (aX == 0.0) return std::signbit(aX) ? "-0.0" : "0.0";
    // Shortest digits that read back to x (as Python's repr).
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof buf, aX, std::chars_format::scientific);
    std::string sci(buf, res.ptr);
    bool neg = sci[0] == '-';
    if (neg) sci.erase(0, 1);
    size_t e = sci.find('e');
    std::string mant = sci.substr(0, e);
    int exp10 = std::atoi(sci.c_str() + e + 1);
    std::string digits;
    for (char c : mant)
        if (c != '.') digits += c;
    int decpt = exp10 + 1;  // digits[0] is at 10^(decpt-1)
    std::string out;
    if (decpt <= -4 || decpt > 16) {
        out = digits.substr(0, 1);
        if (digits.size() > 1) out += "." + digits.substr(1);
        char eb[16];
        std::snprintf(eb, sizeof eb, "e%c%02d", exp10 < 0 ? '-' : '+', std::abs(exp10));
        out += eb;
    } else if (decpt <= 0) {
        out = "0." + std::string(-decpt, '0') + digits;
    } else if (static_cast<size_t>(decpt) >= digits.size()) {
        out = digits + std::string(decpt - digits.size(), '0') + ".0";
    } else {
        out = digits.substr(0, decpt) + "." + digits.substr(decpt);
    }
    return neg ? "-" + out : out;
}

double Value::Number() const {
    switch (type) {
    case Bool: return b ? 1.0 : 0.0;
    case Int: return static_cast<double>(i);
    case Float: return f;
    default: throw PyError("TypeError", "not a number");
    }
}

bool Value::Truthy() const {
    switch (type) {
    case None: return false;
    case Bool: return b;
    case Int: return i != 0;
    case Float: return f != 0.0;
    case Str: return !s.empty();
    case List: return !list.empty();
    }
    return false;
}

bool operator==(const Value &aA, const Value &aB) {
    if (aA.IsNumber() && aB.IsNumber()) {
        if (aA.type != Value::Float && aB.type != Value::Float)
            return (aA.type == Value::Bool ? aA.b : aA.i) == (aB.type == Value::Bool ? aB.b : aB.i);
        return aA.Number() == aB.Number();
    }
    if (aA.type != aB.type) return false;
    switch (aA.type) {
    case Value::None: return true;
    case Value::Str: return aA.s == aB.s;
    case Value::List: return aA.list == aB.list;
    default: return false;
    }
}

std::string PyStr(const Value &aV) {
    switch (aV.type) {
    case Value::None: return "None";
    case Value::Bool: return aV.b ? "True" : "False";
    case Value::Int: return std::to_string(aV.i);
    case Value::Float: return NumText(aV.f);
    case Value::Str: return aV.s;
    case Value::List: {
        std::string out = "[";
        for (size_t k = 0; k < aV.list.size(); ++k) {
            if (k) out += ", ";
            const Value &x = aV.list[k];
            out += x.type == Value::Str ? "'" + x.s + "'" : PyStr(x);
        }
        return out + "]";
    }
    }
    return "";
}

static bool BothInts(const Value &aA, const Value &aB) {
    if (!aA.IsNumber() || !aB.IsNumber()) throw PyError("TypeError", "unsupported operand");
    return aA.type != Value::Float && aB.type != Value::Float;
}

static long long AsInt(const Value &aV) { return aV.type == Value::Bool ? (aV.b ? 1 : 0) : aV.i; }

Value Add(const Value &aA, const Value &aB) {
    return BothInts(aA, aB) ? I(AsInt(aA) + AsInt(aB)) : F(aA.Number() + aB.Number());
}

Value Sub(const Value &aA, const Value &aB) {
    return BothInts(aA, aB) ? I(AsInt(aA) - AsInt(aB)) : F(aA.Number() - aB.Number());
}

Value Mul(const Value &aA, const Value &aB) {
    return BothInts(aA, aB) ? I(AsInt(aA) * AsInt(aB)) : F(aA.Number() * aB.Number());
}

bool Lt(const Value &aA, const Value &aB) {
    if (BothInts(aA, aB)) return AsInt(aA) < AsInt(aB);
    return aA.Number() < aB.Number();
}

bool Gt(const Value &aA, const Value &aB) { return Lt(aB, aA); }

long long ToInt(const Value &aV) {
    switch (aV.type) {
    case Value::Bool: return aV.b ? 1 : 0;
    case Value::Int: return aV.i;
    case Value::Float:
        if (std::isnan(aV.f)) throw PyError("ValueError", "int(nan)");
        if (std::isinf(aV.f)) throw PyError("OverflowError", "int(inf)");
        return static_cast<long long>(std::trunc(aV.f));
    case Value::Str: {
        auto i = ParseInt(aV.s);
        if (!i) throw PyError("ValueError", "int()");
        return *i;
    }
    default: throw PyError("TypeError", "int()");
    }
}

double ToFloat(const Value &aV) {
    if (aV.IsNumber()) return aV.Number();
    if (aV.type == Value::Str) {
        auto f = ParseDouble(aV.s);
        if (!f) throw PyError("ValueError", "float()");
        return *f;
    }
    throw PyError("TypeError", "float()");
}

}  // namespace neb

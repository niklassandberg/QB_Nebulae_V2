#include "value.h"

#include <cmath>

namespace neb {

double Value::number() const {
    switch (type) {
    case Bool: return b ? 1.0 : 0.0;
    case Int: return static_cast<double>(i);
    case Float: return f;
    default: throw PyError("TypeError", "not a number");
    }
}

bool Value::truthy() const {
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

bool operator==(const Value &a, const Value &b) {
    if (a.isNumber() && b.isNumber()) {
        if (a.type != Value::Float && b.type != Value::Float)
            return (a.type == Value::Bool ? a.b : a.i) == (b.type == Value::Bool ? b.b : b.i);
        return a.number() == b.number();
    }
    if (a.type != b.type) return false;
    switch (a.type) {
    case Value::None: return true;
    case Value::Str: return a.s == b.s;
    case Value::List: return a.list == b.list;
    default: return false;
    }
}

std::string pyStr(const Value &v) {
    switch (v.type) {
    case Value::None: return "None";
    case Value::Bool: return v.b ? "True" : "False";
    case Value::Int: return std::to_string(v.i);
    case Value::Float: return numText(v.f);
    case Value::Str: return v.s;
    case Value::List: {
        std::string out = "[";
        for (size_t k = 0; k < v.list.size(); ++k) {
            if (k) out += ", ";
            const Value &x = v.list[k];
            out += x.type == Value::Str ? "'" + x.s + "'" : pyStr(x);
        }
        return out + "]";
    }
    }
    return "";
}

static bool bothInts(const Value &a, const Value &b) {
    if (!a.isNumber() || !b.isNumber()) throw PyError("TypeError", "unsupported operand");
    return a.type != Value::Float && b.type != Value::Float;
}

static long long asInt(const Value &v) { return v.type == Value::Bool ? (v.b ? 1 : 0) : v.i; }

Value add(const Value &a, const Value &b) {
    return bothInts(a, b) ? I(asInt(a) + asInt(b)) : F(a.number() + b.number());
}

Value sub(const Value &a, const Value &b) {
    return bothInts(a, b) ? I(asInt(a) - asInt(b)) : F(a.number() - b.number());
}

Value mul(const Value &a, const Value &b) {
    return bothInts(a, b) ? I(asInt(a) * asInt(b)) : F(a.number() * b.number());
}

bool lt(const Value &a, const Value &b) {
    if (bothInts(a, b)) return asInt(a) < asInt(b);
    return a.number() < b.number();
}

bool gt(const Value &a, const Value &b) { return lt(b, a); }

Value roundTo(const Value &v, int ndigits) {
    if (v.type == Value::Float) return F(pyRound(v.f, ndigits));
    if (v.type == Value::Int || v.type == Value::Bool) return I(asInt(v));
    throw PyError("TypeError", "round()");
}

long long toInt(const Value &v) {
    switch (v.type) {
    case Value::Bool: return v.b ? 1 : 0;
    case Value::Int: return v.i;
    case Value::Float:
        if (std::isnan(v.f)) throw PyError("ValueError", "int(nan)");
        if (std::isinf(v.f)) throw PyError("OverflowError", "int(inf)");
        return static_cast<long long>(std::trunc(v.f));
    case Value::Str: {
        auto i = pyInt(v.s);
        if (!i) throw PyError("ValueError", "int()");
        return *i;
    }
    default: throw PyError("TypeError", "int()");
    }
}

double toFloat(const Value &v) {
    if (v.isNumber()) return v.number();
    if (v.type == Value::Str) {
        auto f = pyFloat(v.s);
        if (!f) throw PyError("ValueError", "float()");
        return *f;
    }
    throw PyError("TypeError", "float()");
}

}  // namespace neb

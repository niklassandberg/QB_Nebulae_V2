// The scenario runner's values: a number, text, bool, list or None as the
// scenarios give them (i:3 f:0.5 s:x None L:a,b), with Python's == and
// arithmetic. Nebulae itself uses plain C++ types.
#pragma once

#include <string>
#include <vector>

#include "pyvalue.h"

namespace neb {

struct Value {
    enum Type { None, Bool, Int, Float, Str, List };
    Type type = None;
    bool b = false;
    long long i = 0;
    double f = 0.0;
    std::string s;
    std::vector<Value> list;

    Value() = default;
    static Value none() { return Value(); }
    static Value boolean(bool v) { Value x; x.type = Bool; x.b = v; return x; }
    // Every number is a double (no int/float types as Python has).
    static Value integer(long long v) { return real(static_cast<double>(v)); }
    static Value real(double v) { Value x; x.type = Float; x.f = v; return x; }
    static Value str(const std::string &v) { Value x; x.type = Str; x.s = v; return x; }
    static Value of(std::vector<Value> v) { Value x; x.type = List; x.list = std::move(v); return x; }

    bool isNone() const { return type == None; }
    bool isNumber() const { return type == Bool || type == Int || type == Float; }
    double number() const;  // bool/int/float as a double
    bool truthy() const;
};


// Python's ==: numbers by value (1 == 1.0 == True), str by text, never str == number.
bool operator==(const Value &a, const Value &b);
inline bool operator!=(const Value &a, const Value &b) { return !(a == b); }

std::string pyStr(const Value &v);  // str(v)

// Python arithmetic on numbers: int op int stays int, otherwise float.
Value add(const Value &a, const Value &b);
Value sub(const Value &a, const Value &b);
Value mul(const Value &a, const Value &b);
bool lt(const Value &a, const Value &b);
bool gt(const Value &a, const Value &b);
Value roundTo(const Value &v, int ndigits);  // round(v, n): an int stays int
long long toInt(const Value &v);             // int(v); PyError ValueError/TypeError
double toFloat(const Value &v);              // float(v); PyError ValueError/TypeError
inline Value F(double v) { return Value::real(v); }
inline Value I(long long v) { return Value::integer(v); }

}  // namespace neb

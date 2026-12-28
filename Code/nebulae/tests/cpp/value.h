// The scenario runner's values: a number, text, bool, list or None as the
// scenarios give them (i:3 f:0.5 s:x None L:a,b), with Python's == and
// arithmetic. Nebulae itself uses plain C++ types.
#pragma once

#include <stdexcept>
#include <string>
#include <vector>

#include "util/textnum.h"

namespace neb {

// A scenario step that fails ("E" in the trace), with a type name for the few
// traces that show which. Only the tests have exceptions; Nebulae has none.
struct ScenarioError : std::runtime_error {
    std::string mType;
    ScenarioError(const std::string &aT, const std::string &aMsg) : std::runtime_error(aMsg), mType(aT) {}
};

struct Value {
    enum Type { None, Bool, Int, Float, Str, List };
    Type mType = None;
    bool mB = false;
    long long mI = 0;
    double mF = 0.0;
    std::string mS;
    std::vector<Value> mList;

    Value() = default;
    static Value Nothing() { return Value(); }
    static Value Boolean(bool aV) { Value x; x.mType = Bool; x.mB = aV; return x; }
    // Every number is a double (no int/float types as Python has).
    static Value Integer(long long aV) { return Real(static_cast<double>(aV)); }
    static Value Real(double aV) { Value x; x.mType = Float; x.mF = aV; return x; }
    static Value Text(const std::string &aV) { Value x; x.mType = Str; x.mS = aV; return x; }
    static Value Of(std::vector<Value> aV) { Value x; x.mType = List; x.mList = std::move(aV); return x; }

    bool IsNone() const { return mType == None; }
    bool IsNumber() const { return mType == Bool || mType == Int || mType == Float; }
    double Number() const;  // bool/int/float as a double
    bool Truthy() const;
};


// Python's ==: numbers by value (1 == 1.0 == True), str by text, never str == number.
bool operator==(const Value &aA, const Value &aB);

// The traces' numbers as Python's repr(float) wrote them.
std::string TraceNumber(double aX);
inline bool operator!=(const Value &aA, const Value &aB) { return !(aA == aB); }

std::string PyStr(const Value &aV);  // str(v)

// Python arithmetic on numbers: int op int stays int, otherwise float.
Value Add(const Value &aA, const Value &aB);
Value Sub(const Value &aA, const Value &aB);
Value Mul(const Value &aA, const Value &aB);
bool Lt(const Value &aA, const Value &aB);
bool Gt(const Value &aA, const Value &aB);
long long ToInt(const Value &aV);             // int(v); ScenarioError ValueError/TypeError
double ToFloat(const Value &aV);              // float(v); ScenarioError ValueError/TypeError
inline Value F(double aV) { return Value::Real(aV); }
inline Value I(long long aV) { return Value::Integer(aV); }

}  // namespace neb

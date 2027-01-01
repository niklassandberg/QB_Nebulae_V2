// Unit tests of Nebulae's Python-semantics helpers (textnum.h) against
// values taken from CPython 3.14. Scenario tests cover the classes.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>

#include "config/configsettings.h"
#include "config/livemode.h"
#include "engines/conductor.h"
#include "enginemix/gainramp.h"
#include "ui/ui.h"
#include "util/fastmath.h"
#include "value.h"

using namespace neb;

static int failures = 0;

#define CHECK(cond)                                                   \
    do {                                                              \
        if (!(cond)) {                                                \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                               \
        }                                                             \
    } while (0)

#define CHECK_EQ(a, b)                                                                          \
    do {                                                                                        \
        auto va = (a);                                                                          \
        auto vb = (b);                                                                          \
        if (!(va == vb)) {                                                                      \
            std::printf("FAIL %s:%d: %s == %s\n", __FILE__, __LINE__, #a, #b);                  \
            ++failures;                                                                         \
        }                                                                                       \
    } while (0)

int main() {
    // The shared Csound: instr blocks at an instrument's own ksmps, its instruments' ids
    {
        std::string body = "giT ftgen 0, 0, 16, 7, 0\ninstr 1, 2 ; voices\na1 oscili 1, 440\nendin\n"
                           "  instr Rec\nendin\nopcode Op, a, a\nxout a1\nendop\n";
        CHECK_EQ(WithLocalKsmps(body, 4),
                 std::string("giT ftgen 0, 0, 16, 7, 0\ninstr 1, 2 ; voices\nsetksmps 4\na1 oscili 1, 440\n"
                             "endin\n  instr Rec\nsetksmps 4\nendin\nopcode Op, a, a\nxout a1\nendop\n"));
        CHECK_EQ(InstrIds(body), (std::vector<std::string>{"1", "2", "Rec"}));
        CHECK_EQ(InstrIds("instrument = 3\n"), std::vector<std::string>{});
    }
    // live mode's settings: only valid values pass, the rest keep theirs
    {
        std::map<std::string, std::string> in = {{"live_mode", "on"},      {"live_period", "48"},
                                                 {"live_rate", "96000"},   {"live_priority", "99"},
                                                 {"live_softmode", "off"}, {"live_timeout", "50"},
                                                 {"live_kernel", "any"},   {"wifi", "on"}};
        auto checked = live::Checked(in);
        CHECK_EQ(checked.size(), size_t(3));
        CHECK_EQ(checked["live_mode"], std::string("on"));
        CHECK_EQ(checked["live_rate"], std::string("96000"));
        CHECK_EQ(checked["live_softmode"], std::string("off"));
        live::Settings s = live::Read(in);
        CHECK_EQ(s.on, true);
        CHECK_EQ(s.period, 32);
        CHECK_EQ(s.rate, 96000);
        CHECK_EQ(s.priority, 75);
        CHECK_EQ(s.softMode, false);
        CHECK_EQ(s.timeout, 2000);
        CHECK_EQ(s.kernel, std::string("rt"));
        CHECK_EQ(live::JackEnvironment(live::Settings{}), std::string(""));
        CHECK_EQ(live::JackEnvironment(s), std::string("NEB_JACK_PRIORITY=75\nNEB_JACK_SOFT=\nNEB_JACK_TIMEOUT=2000\n"));
        std::map<std::string, std::string> back;
        for (const char *line : {"live_mode=on", "live_period=32", "live_periods=3", "live_rate=96000",
                                 "live_priority=75", "live_softmode=off", "live_timeout=2000", "live_kernel=rt"}) {
            std::string l = line;
            back[l.substr(0, l.find('='))] = l.substr(l.find('=') + 1);
        }
        CHECK_EQ(live::Read(back) == s, true);
        CHECK_EQ(live::Format(s).find("live_softmode=off\n") != std::string::npos, true);
    }

    // repr(float)
    CHECK_EQ(TraceNumber(0.1), std::string("0.1"));
    CHECK_EQ(TraceNumber(1.0), std::string("1.0"));
    CHECK_EQ(TraceNumber(-0.0), std::string("-0.0"));
    CHECK_EQ(TraceNumber(1e16), std::string("1e+16"));
    CHECK_EQ(TraceNumber(1234567890123456.0), std::string("1234567890123456.0"));
    CHECK_EQ(TraceNumber(0.0001), std::string("0.0001"));
    CHECK_EQ(TraceNumber(0.00001), std::string("1e-05"));
    CHECK_EQ(TraceNumber(1.5e-7), std::string("1.5e-07"));
    CHECK_EQ(TraceNumber(123.456), std::string("123.456"));
    CHECK_EQ(TraceNumber(1.0 / 3.0), std::string("0.3333333333333333"));
    CHECK_EQ(TraceNumber(2.0 / 3.0), std::string("0.6666666666666666"));
    CHECK_EQ(TraceNumber(1e300 * 10), std::string("1e+301"));
    CHECK_EQ(TraceNumber(INFINITY), std::string("inf"));
    CHECK_EQ(TraceNumber(NAN), std::string("nan"));
    CHECK_EQ(TraceNumber(5e-324), std::string("5e-324"));
    CHECK_EQ(TraceNumber(0.1 + 0.2), std::string("0.30000000000000004"));

    // roundDecimals: halves to even
    CHECK_EQ(RoundDecimals<2>(0.125), 0.12);
    CHECK_EQ(RoundDecimals<2>(0.375), 0.38);
    CHECK_EQ(RoundDecimals<4>(0.12344), 0.1234);
    CHECK_EQ(RoundDecimals<0>(-0.5), -0.0);
    CHECK_EQ(RoundDecimals<0>(2.5), 2.0);
    CHECK_EQ(RoundDecimals<6>(0.1234565), 0.123456);
    CHECK_EQ(RoundDecimals<1>(-0.25), -0.2);

    // ClampTo: limits, inside, NaN gives the low limit
    CHECK_EQ(ClampTo(-0.5, 0.0, 1.0), 0.0);
    CHECK_EQ(ClampTo(1.5, 0.0, 1.0), 1.0);
    CHECK_EQ(ClampTo(0.25, 0.0, 1.0), 0.25);
    CHECK_EQ(ClampTo(40.0, 0.0, 32.0), 32.0);
    CHECK_EQ(ClampTo(std::nan(""), 0.0, 1.0), 0.0);

    // SampleToInt16: rounded, clipped
    CHECK_EQ(SampleToInt16(1.0), 32767);
    CHECK_EQ(SampleToInt16(-1.0), -32767);
    CHECK_EQ(SampleToInt16(1.5), 32767);
    CHECK_EQ(SampleToInt16(-1.5), -32768);
    CHECK_EQ(SampleToInt16(0.5 / 32767.0 * 0.9), 0);
    CHECK_EQ(SampleToInt16(1.6 / 32767.0), 2);
    CHECK_EQ(SampleToInt16(-1.6 / 32767.0), -2);
    CHECK_EQ(SampleToInt16(0.0), 0);

    // FloorDiv, FloorMod, CeilDiv
    CHECK_EQ(FloorDiv(7, 2), 3LL);
    CHECK_EQ(FloorDiv(-7, 2), -4LL);
    CHECK_EQ(FloorMod(-7, 5), 3LL);
    CHECK_EQ(FloorMod(10, 5), 0LL);
    CHECK_EQ(CeilDiv(7, 2), 4LL);
    CHECK_EQ(CeilDiv(10, 5), 2LL);
    CHECK_EQ(CeilDiv(0, 5), 0LL);

    // ParseDouble: the whole text, spaces around; a '+' too, no underscores
    CHECK(ParseDouble(" 1.5\n").value() == 1.5);
    CHECK(ParseDouble("+0.25").value() == 0.25);
    CHECK(!ParseDouble("+-1"));
    CHECK(!ParseDouble("1_000.5"));
    CHECK(ParseDouble(".5").value() == 0.5);
    CHECK(ParseDouble("5.").value() == 5.0);
    CHECK(!ParseDouble("."));
    CHECK(!ParseDouble("1e"));
    CHECK(ParseDouble("1E+2").value() == 100.0);
    CHECK(std::isinf(ParseDouble("-Infinity").value()));
    CHECK(std::isnan(ParseDouble("nan").value()));
    CHECK(!ParseDouble("0x10"));
    CHECK(!ParseDouble(""));
    CHECK(!ParseDouble("1 2"));
    CHECK(!ParseDouble("1e999"));
    CHECK(ParseDouble("-2.5e-3").value() == -0.0025);

    // ParseInt
    CHECK(ParseInt(" 42 ").value() == 42);
    CHECK(ParseInt("007").value() == 7);
    CHECK(ParseInt("-1000").value() == -1000);
    CHECK(ParseInt("+3").value() == 3);
    CHECK(!ParseInt("1_000"));
    CHECK(!ParseInt("5.0"));
    CHECK(!ParseInt("1e3"));
    CHECK(!ParseInt(""));
    CHECK(ParseInt("99999999999999999999999").value() == 9223372036854775807LL);
    CHECK(ParseInt("-99999999999999999999999").value() == -9223372036854775807LL - 1);

    // NumText: whole numbers without a point, else the shortest form
    CHECK_EQ(NumText(23.0), std::string("23"));
    CHECK_EQ(NumText(-0.0), std::string("0"));
    CHECK_EQ(NumText(0.625), std::string("0.625"));
    CHECK_EQ(NumText(0.1 + 0.2), std::string("0.30000000000000004"));
    CHECK_EQ(NumText(1e16), std::string("1e+16"));
    CHECK_EQ(ParseDouble(NumText(1.0 / 3.0)).value(), 1.0 / 3.0);

    // == compares numbers by value
    CHECK(I(1) == F(1.0));
    CHECK(Value::Boolean(true) == I(1));
    CHECK(!(Value::Text("1") == I(1)));
    CHECK(Value() == Value());
    CHECK_EQ(ToInt(F(-2.9)), -2LL);
    CHECK_EQ(PyStr(F(0.5)), std::string("0.5"));
    CHECK_EQ(PyStr(I(5)), std::string("5"));
    CHECK_EQ(PyStr(Value::Boolean(false)), std::string("False"));
    CHECK_EQ(PyStr(Value::Of({Value::Text("a"), F(1)})), std::string("['a', 1]"));

    // strip / rstrip: ASCII and Unicode spaces, not other bytes
    CHECK_EQ(Strip(" \t" "a b" "\r\n"), std::string("a b"));
    CHECK_EQ(Strip("\x1c" "a" "\x1f"), std::string("\x1c" "a" "\x1f"));
    CHECK_EQ(Strip("\xc2\xa0" "0.5" "\xe2\x80\x83\xe3\x80\x80"), std::string("0.5"));
    CHECK_EQ(Strip("\xc2\xa0\xc2\x85\xe2\x80\xa8"), std::string(""));
    CHECK_EQ(Strip("\xc3\xa5"), std::string("\xc3\xa5"));        // å stays
    CHECK_EQ(Strip("\xe2\x80\x8b" "x"), std::string("\xe2\x80\x8b" "x"));  // zero width space is no space
    CHECK_EQ(Rstrip(" a\xc2\xa0 "), std::string(" a"));
    CHECK_EQ(IndentOf("\xc2\xa0 \tx "), size_t(3));
    CHECK(ParseDouble("\xc2\xa0" "1.5\n").value() == 1.5);
    CHECK(ParseInt("\xe3\x80\x80" "42\r\n").value() == 42);

    // The speed encoder pressed and turned: octaves, 0, then mirrored.
    {
        double zero = 0.125;
        auto walk = [&](double aRate, int aDirection, int aSteps) {
            for (int k = 0; k < aSteps; ++k) aRate = SpeedOctaveStep(aRate, aDirection, zero);
            return aRate;
        };
        CHECK_EQ(walk(1, 1, 1), 2.0);
        CHECK_EQ(walk(1, 1, 2), 4.0);
        CHECK_EQ(walk(1, 1, 3), 4.0);
        CHECK_EQ(walk(1, -1, 3), 0.125);
        CHECK_EQ(walk(1, -1, 4), 0.0);
        CHECK_EQ(walk(1, -1, 5), -0.125);
        CHECK_EQ(walk(1, -1, 10), -4.0);
        CHECK_EQ(walk(1, -1, 11), -4.0);
        CHECK_EQ(walk(-4, 1, 6), 0.0);
        CHECK_EQ(walk(-4, 1, 10), 1.0);
        // Detuned: each step exactly one octave, the mirror the same magnitude.
        CHECK_EQ(walk(1.03, -1, 3), 0.12875);
        CHECK_EQ(walk(1.03, -1, 4), 0.0);
        CHECK_EQ(zero, 0.12875);
        CHECK_EQ(walk(0, -1, 1), -0.12875);
        CHECK_EQ(walk(0, 1, 1), 0.12875);
        CHECK_EQ(walk(0.97, -1, 3), 0.12125);
        CHECK_EQ(walk(0.97, -1, 4), 0.0);
        CHECK_EQ(walk(3.5, 1, 1), 3.5);
        // Near the middle by the knob: a step out goes to the kept magnitude.
        CHECK_EQ(walk(0.01, 1, 1), 0.12125);
        CHECK_EQ(walk(0.01, -1, 1), -0.12125);
    }

    // The engines' mix: a gain in a straight line, then at once.
    {
        GainRamp ramp;
        float in[4] = {1, 1, 1, 1}, outL[4] = {}, outR[4] = {};
        ramp.Set(1.0f, 4);
        ramp.Mix(in, in, outL, outR, 4);
        CHECK_EQ(outL[0], 0.25f);
        CHECK_EQ(outL[1], 0.5f);
        CHECK_EQ(outR[3], 1.0f);
        ramp.Set(0.0f, 0);
        float silent[4] = {};
        ramp.Mix(in, in, silent, silent, 4);
        CHECK_EQ(silent[2], 0.0f);
        CHECK_EQ(ramp.Gain(), 0.0f);
    }

    // SetAtSound: the ramp waits for the input's first sample over the threshold.
    {
        GainRamp ramp;
        float quiet[4] = {0.0005f, 0, 0, 0}, loud[4] = {0, 0.5f, 0.5f, 0.5f};
        float outL[4] = {}, outR[4] = {};
        ramp.SetAtSound(1.0f, 4, 0.001f);
        ramp.Mix(quiet, quiet, outL, outR, 4);
        CHECK(!ramp.Sounded());
        CHECK_EQ(ramp.Gain(), 0.0f);
        CHECK_EQ(outL[0], 0.0f);
        ramp.Mix(loud, loud, outL, outR, 4);
        CHECK(ramp.Sounded());
        CHECK_EQ(ramp.Gain(), 1.0f);
        CHECK_EQ(outL[1], 0.25f);
        // A Set while waiting (the timeout) ramps at once.
        ramp.SetAtSound(0.0f, 0, 0.001f);
        ramp.Mix(quiet, quiet, outL, outR, 4);
        ramp.Set(1.0f, 0);
        ramp.Mix(quiet, quiet, outL, outR, 4);
        CHECK(!ramp.Sounded());
        CHECK_EQ(ramp.Gain(), 1.0f);
    }

    // live_keep_engines and live_fade: off and 50 ms, a fade over 5 s is not valid.
    {
        live::Settings s = live::Read({{"live_keep_engines", "on"}, {"live_fade", "6000"}});
        CHECK_EQ(s.keepEngines, true);
        CHECK_EQ(s.fadeMs, 50);
        s = live::Read({{"live_fade", "300"}});
        CHECK_EQ(s.keepEngines, false);
        CHECK_EQ(s.fadeMs, 300);
        CHECK(live::Format(s).find("live_keep_engines=off\nlive_fade=300\n") != std::string::npos);
    }

    // live_fadein_timeout: 4000 ms, by hand only; over 30 s is not valid.
    {
        live::Settings s = live::Read({{"live_fadein_timeout", "40000"}});
        CHECK_EQ(s.fadeInTimeoutMs, 4000);
        s = live::Read({{"live_fadein_timeout", "6000"}});
        CHECK_EQ(s.fadeInTimeoutMs, 6000);
        CHECK(live::Format(s).find("\nlive_fadein_timeout=6000\n") != std::string::npos);
    }

    // The button combinations' defaults: the same in the web page.
    {
        std::ifstream in(NEB_WEB_CONFIGSETTINGS);
        std::stringstream text;
        text << in.rdbuf();
        std::string s = text.str();
        std::smatch m;
        bool found = std::regex_search(s, m, std::regex("BUTTON_COMBO_DEFAULT = \"([^\"]*)\""));
        CHECK(found);
        CHECK_EQ(found ? m[1].str() : std::string(), config::gButtonComboDefault);
        found = std::regex_search(s, m, std::regex("SELECTOR_COMBO_DEFAULT = \"([^\"]*)\""));
        CHECK(found);
        CHECK_EQ(found ? m[1].str() : std::string(), config::gSelectorComboDefault);
        // SETTING_EFFECTS: every entry as config::EffectOf, and every key EffectOf
        // knows of is there.
        const std::map<std::string, config::Effect> names = {
            {"next_instrument", config::Effect::NextInstrument},
            {"restart_nebulae", config::Effect::RestartNebulae},
            {"reboot_pi", config::Effect::RebootPi}};
        std::regex entry("\"([a-z_0-9]+)\": \"(next_instrument|restart_nebulae|reboot_pi)\"");
        int entries = 0;
        for (auto it = std::sregex_iterator(s.begin(), s.end(), entry); it != std::sregex_iterator(); ++it) {
            ++entries;
            CHECK_EQ(static_cast<int>(config::EffectOf((*it)[1].str())), static_cast<int>(names.at((*it)[2].str())));
        }
        int known = 0;
        for (auto &key : live::kKeys) known += config::EffectOf(key) != config::Effect::Now;
        for (const char *key : {"run_as_jack", "power_regulator"}) known += config::EffectOf(key) != config::Effect::Now;
        CHECK_EQ(entries, known);
    }

    std::printf("%s (%d failures)\n", failures ? "FAILED" : "all unit tests passed", failures);
    return failures ? 1 : 0;
}

#!/usr/bin/env python3
# make_cpp_report.py
# Builds cpp_cpu_report.pdf: Nebulae without Csound's audio thread in three
# firmwares, all with Csound a_granularlooper and no user input: the original
# Python firmware, Python with nebio, and the C++ Nebulae (cpp_port, branch
# nebulae-all-in-cpp). Uses the layout of make_report.py. Needs reportlab
# (WSL Arch: python-reportlab).
#
#   wsl -d archlinux -- python3 /mnt/c/Users/niksan/Documents/QB_Nebulae_V2/measurements/cpustat/make_cpp_report.py

import os

from reportlab.graphics.charts.barcharts import VerticalBarChart
from reportlab.graphics.shapes import Drawing, String
from reportlab.lib import colors
from reportlab.lib.pagesizes import A4
from reportlab.lib.units import mm
from reportlab.platypus import Preformatted, SimpleDocTemplate, Spacer

from make_report import CODE, GREEN, GREY, H1, H2, H3, NOTE, ORANGE, PURPLE, SUB, bullets, p, table

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "cpp_cpu_report.pdf")

# From the reports' thread tables, mean % of one core. "other": the
# remaining small threads.
RUNS = [
    {"name": "Original Python", "file": "orig_cs_granular_20261016_222919", "date": "2026-10-16",
     "process": 130.7, "csound": 51.8, "main": 71.1, "nebio": None, "other": 7.8,
     "color": ORANGE},
    {"name": "Python + nebio", "file": "nebio_matched_cs_granular_20261016_230314",
     "date": "2026-10-16", "process": 119.9, "csound": 49.5, "main": 52.5, "nebio": 14.8,
     "other": 3.0, "color": GREEN},
    {"name": "C++ Nebulae", "file": "cpp_cs_granular_20261116_153717", "date": "2026-12-23",
     "process": 93.3, "csound": 74.8, "main": 4.3, "nebio": 13.3, "other": 1.0,
     "color": PURPLE},
]


def without_csound(run):
    return run["process"] - run["csound"]


def bars():
    d = Drawing(170 * mm, 62 * mm)
    bc = VerticalBarChart()
    bc.x, bc.y = 20 * mm, 10 * mm
    bc.width, bc.height = 140 * mm, 46 * mm
    bc.data = [[without_csound(r) for r in RUNS]]
    bc.valueAxis.valueMin = 0
    bc.valueAxis.valueMax = 100
    bc.valueAxis.valueStep = 20
    bc.valueAxis.labels.fontSize = 7
    bc.valueAxis.visibleGrid = True
    bc.valueAxis.gridStrokeColor = colors.HexColor("#dddddd")
    bc.categoryAxis.categoryNames = [r["name"] for r in RUNS]
    bc.categoryAxis.labels.fontSize = 8
    bc.barWidth = 12 * mm
    for i, r in enumerate(RUNS):
        bc.bars[(0, i)].fillColor = r["color"]
        bc.bars[(0, i)].strokeColor = r["color"]
    bc.barLabelFormat = "%.1f %%"
    bc.barLabels.fontSize = 8
    bc.barLabels.nudge = 6
    d.add(bc)
    d.add(String(5 * mm, 33 * mm, "% of one core", fontName="Helvetica", fontSize=7,
                 textAnchor="middle"))
    return d


def footer(canvas, doc):
    canvas.saveState()
    canvas.setFont("Helvetica", 8)
    canvas.setFillColor(GREY)
    canvas.drawString(18 * mm, 10 * mm, "QB Nebulae V2 - C++ Nebulae CPU measurement")
    canvas.drawRightString(A4[0] - 18 * mm, 10 * mm, "Page %d" % doc.page)
    canvas.restoreState()


def build():
    W = A4[0] - 36 * mm
    orig, nebio, cpp = RUNS
    s = []
    s.append(p("C++ Nebulae vs. Python Nebulae: CPU", H1))
    s.append(p("QB Nebulae V2 (RPi4) &middot; Nebulae without Csound's audio thread: the original "
               "Python firmware, Python with nebio, and the C++ Nebulae (<b>cpp_port</b>, branch "
               "<b>nebulae-all-in-cpp</b>) &middot; measured on the device", SUB))
    s.append(Spacer(1, 6))

    s.append(p("1. Result", H2))
    s.append(p("Without Csound, Nebulae needs <b>%.1f %%</b> of one core in C++, against "
               "<b>%.1f %%</b> with Python + nebio and <b>%.1f %%</b> in the original Python "
               "firmware: <b>%.0f %% of one core freed</b> against the original (%.0f %% of the "
               "whole Pi), about a quarter of what it used." %
               (without_csound(cpp), without_csound(nebio), without_csound(orig),
                without_csound(orig) - without_csound(cpp),
                (without_csound(orig) - without_csound(cpp)) / 4)))
    s.append(bars())

    def cell(v):
        return "-" if v is None else "%.1f" % v

    s.append(table([
        ["Mean, % of one core", orig["name"], nebio["name"], cpp["name"]],
        ["Main loop (updateAll, UI)"] + [cell(r["main"]) for r in RUNS],
        ["nebio (inputs, own thread)"] + [cell(r["nebio"]) for r in RUNS],
        ["Other threads"] + [cell(r["other"]) for r in RUNS],
        ["<b>Nebulae without Csound</b>"] + ["<b>%.1f</b>" % without_csound(r) for r in RUNS],
        ["Same, share of the whole Pi"] + ["%.1f %%" % (without_csound(r) / 4) for r in RUNS],
    ], [W * 0.34, W * 0.22, W * 0.22, W * 0.22]))
    s.append(Spacer(1, 4))
    s.append(p("Without Csound: the whole Nebulae process minus Csound's audio thread (51.8, 49.5 "
               "and 74.8 % of one core). It is left out because the instrument's settings and "
               "audio files were not the same in the C++ measurement (5.6 MB then, 29 MB now), and "
               "the system changed in between (see 4). The original firmware reads the inputs in "
               "Python, in its main loop and two threads, so it has no nebio row.", NOTE))

    s.append(p("2. Conclusion", H2))

    s.append(p("2.1 What going full C++ gained", H3))
    s.extend(bullets([
        "<b>CPU:</b> Nebulae without Csound went from %.1f %% (original Python) and %.1f %% "
        "(Python + nebio) to <b>%.1f %%</b> of one core: about a quarter, %.0f %% of one core "
        "freed against Python + nebio (%.0f %% of the whole Pi), %.0f %% against the original." %
        (without_csound(orig), without_csound(nebio), without_csound(cpp),
         without_csound(nebio) - without_csound(cpp),
         (without_csound(nebio) - without_csound(cpp)) / 4,
         without_csound(orig) - without_csound(cpp)),
        "<b>Main loop:</b> %.1f %% of a core in Python + nebio, %.1f %% in C++, about %d times "
        "less: about half a core more room for engines and instruments." %
        (nebio["main"], cpp["main"], int(nebio["main"] / cpp["main"])),
        "<b>Start:</b> Nebulae logs its first line 0.25 s after startup.sh hands over, against "
        "2.5 s of Python imports on a cold boot. Sound came 1.4-1.8 s earlier in one cold boot "
        "(8.0 s after kernel start, against 9.4-9.8 s), even with five times more audio files.",
        "<b>Restart:</b> a plain Nebulae restart (no kernel switch) takes 3.8 s to sound.",
        "<b>One code base:</b> the Pi and the desktop instrument tester run the same C++ code "
        "(NebulaeHost), so a fix lands in both.",
        "<b>New with it:</b> the build at boot shows its progress on the button LEDs, and "
        "instruments can show a progress bar or a point on them (/neb/led/progress, "
        "/neb/led/point).",
    ]))

    s.append(p("2.2 Where the gain comes from: nebio against the port", H3))
    s.append(p("<b>nebio gained little CPU, the C++ port gained a lot.</b> nebio moved only the "
               "reading of the hardware (knobs, CV, buttons, LEDs) out of Python. The main loop "
               "saved %.1f points of a core and Python's small input threads %.1f, but nebio's "
               "own thread costs %.1f: only %.1f points net. The Python main loop's own work (the "
               "control maths 400 times a second, Csound's channels, the LED colours) stayed in "
               "Python." %
               (orig["main"] - nebio["main"], orig["other"] - nebio["other"], nebio["nebio"],
                without_csound(orig) - without_csound(nebio))))
    ported_py = without_csound(nebio) - nebio["nebio"]
    ported_cpp = without_csound(cpp) - cpp["nebio"]
    s.append(p("The numbers above include nebio in all its columns, so the comparison is fair: "
               "nebio is the same C++ library in both and costs about the same (%.1f and %.1f %%). "
               "Without Csound <i>and</i> without nebio, the code that was actually ported went "
               "from %.1f %% to %.1f %% of a core, about %d times less." %
               (nebio["nebio"], cpp["nebio"], ported_py, ported_cpp, int(ported_py / ported_cpp))))
    s.append(p("nebio's real gains were elsewhere: far fewer interrupts (kernel time, not part of "
               "Nebulae's process numbers) and inputs read at a steady rate in C++ instead of "
               "whenever Python got to them:"))
    s.append(table([
        ["Interrupts per second", orig["name"], nebio["name"], cpp["name"]],
        ["I2C (LED chip)", "5702", "1111", "below 94"],
        ["Function call (between cores)", "16140", "6619", "5764"],
        ["SPI (ADC: knobs, CV)", "6415", "6391", "5591"],
    ], [W * 0.31, W * 0.23, W * 0.23, W * 0.23]))
    s.append(Spacer(1, 4))
    s.extend(bullets([
        "<b>I2C -81 %:</b> nebio writes only the LEDs whose value changed; the original Python "
        "wrote them on every pass (measured, see nebio_cpu_report.pdf). The C++ Nebulae also "
        "draws the encoder LED colours only every 10 ms.",
        "<b>Between cores -59 %:</b> likely fewer threads waking each other: the original had two "
        "Python encoder threads sleeping 1 ms each (about 2000 wake-ups/s) and Python's "
        "interpreter lock passing between threads; nebio has one input thread at a fixed rate. "
        "Not measured directly.",
        "<b>SPI:</b> about the same, as the knobs and CV are read equally often; the C++ "
        "measurement skips two unused knob channels (from nebio's later optimisation).",
    ]))

    s.append(p("2.3 Why more than expected", H3))
    s.append(p("The bench test in November (cpp_port/tests/bench/main_loop.txt) pointed this way: "
               "one main-loop pass took about 300 &micro;s in Python and 30 &micro;s in C++ on the "
               "Pi 4, ten times faster. The measured main loop fits that (about %d times less). "
               "The total gain is bigger than the main loop alone because the port removed costs "
               "around it too: the interpreter's overhead on every nebio call, Csound's channels "
               "through ctcsound, and the LED colour maths." % int(nebio["main"] / cpp["main"])))

    s.append(p("2.4 How it was measured, and what is not compared", H3))
    s.extend(bullets([
        "All three on the Pi 4 itself with measurements/cpustat/cpustat.sh (/proc, per thread), not in "
        "WSL or on the PC; WSL only builds this PDF.",
        "<b>Csound's thread is left out:</b> the instrument's settings and the audio files were "
        "not the same (5.6 MB then, 29 MB now). In the C++ run it was higher (74.8 against about "
        "50-65 %), most likely from the system change (64-bit image, Csound 6.18, kernel 6.18) "
        "and its real-time priority, not from the port: it runs the same orchestra.",
        "<b>Temperature is not compared:</b> 74.4 &deg;C now against about 43 &deg;C then, while "
        "the Pi did less work; the C++ run was in the Eurorack case with other modules.",
        "<b>Memory:</b> 354 MB against about 304 MB, mostly the 64-bit system and the bigger "
        "audio files, not the C++ code.",
    ]))

    s.append(p("3. Suggested next improvements", H2))
    s.extend(bullets([
        "Remove the Python files: first change mandatory_files.txt (on the Pi and in the image "
        "recipe), so checkfirmware.sh does not revert the firmware.",
        "Scenario tests for the newest ports (nebulae, ui, scripts, fileloader) against "
        "regressions, now that Python is gone.",
        "Phase 2 of the port: remove the Python-isms (neb::Value, Python names) for idiomatic "
        "C++ in the style guide.",
        "The planned default kernel and blocksize setting (no instrument hunting to get back from "
        "RT or a small blocksize).",
        "Small: cpustat.sh should detect the C++ nebio; hwtest.py could move to C++.",
    ]))

    s.append(p("4. Setup", H2))
    s.append(table([
        ["", orig["name"], nebio["name"], cpp["name"]],
        ["Measured", orig["date"], nebio["date"], cpp["date"]],
        ["Firmware", "original (0419df1)", "nebio, input rates 1200 / 400 / 400 Hz",
         "C++ Nebulae, nebio 1200 / 400 / 400 Hz"],
        ["Instrument", "Csound a_granularlooper", "Csound a_granularlooper",
         "Csound a_granularlooper"],
        ["User input", "none", "none", "none"],
        ["Window", "300 s, every 1 s", "300 s, every 1 s", "300 s, every 1 s"],
        ["CPU", "performance, 1200 MHz", "performance, 1200 MHz", "performance, 1200 MHz"],
        ["System", "32-bit, kernel 5.15", "32-bit, kernel 5.15", "64-bit, kernel 6.18"],
        ["Place", "on the bench", "on the bench", "in the Eurorack case"],
    ], [W * 0.16, W * 0.28, W * 0.28, W * 0.28]))
    s.append(Spacer(1, 4))

    s.append(p("5. Files", H2))
    s.append(Preformatted("\n".join("%-53s %s" % (r["file"] + ".txt / .csv", r["name"]) for r in RUNS) +
                          "\n(the C++ file name has the Pi's clock date)", CODE))
    doc = SimpleDocTemplate(OUT, pagesize=A4, leftMargin=18 * mm, rightMargin=18 * mm,
                            topMargin=16 * mm, bottomMargin=18 * mm,
                            title="C++ Nebulae vs. Python Nebulae: CPU")
    doc.build(s, onFirstPage=footer, onLaterPages=footer)
    print("wrote", OUT)


if __name__ == "__main__":
    build()

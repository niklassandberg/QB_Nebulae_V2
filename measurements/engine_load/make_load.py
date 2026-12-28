# Writes the three load instruments (Csound, SuperCollider, Pd): each one
# with an own buffer of 512 frames, as the granular looper (-b 512, -Z 512,
# -audiobuf 11), and a number of muted voices that sets its load.
#
#   python3 make_load.py <dir> <csound voices> <sc voices> <pd voices>
import os
import sys

CSOUND = """nebconfigbegin
sr,48000
ksmps,64
-B,2048
-b,512
nebconfigend

; Muted voices: the load of the granular looper's own buffer, with nothing to hear.
; Held notes need numbers of their own (2.0001...): with the same one they tie.
giVoices = {voices}
gasum init 0

instr 1
icnt = 0
start:
schedule 2 + (icnt + 1) / 10000, 0, -1, icnt
loop_lt icnt, 1, giVoices, start
outs gasum * 0, gasum * 0
gasum = 0
endin

instr 2
a1 vco2 0.1, 80 + p4 * 7
a2 moogladder a1, 1500 + p4 * 20, 0.4
gasum = gasum + a2
endin
"""

SC = """/*
nebconfigbegin
blocksize,32
-z,64
-Z,512
kernel,rt
nebconfigend
*/

// Muted voices: the load of an own buffer of 512 frames, with nothing to hear.
s.waitForBoot {{
    NebInterface.init(s);
    NebInterface.synthDef(\\zload, {{
        var sig = Mix.fill({voices}, {{ |i|
            RLPF.ar(Saw.ar(80 + (i * 7)), 1500 + (i * 20), 0.4)
        }});
        Out.ar(0, (sig * \\amp.kr(0)) ! 2);
    }}).add;
    s.sync;
    ~zload = Synth(\\zload);
    NebInterface.ready(s);
}};
"""


def Pd(aVoices):
    lines = ["#N canvas 0 50 600 400 10;",
             "#X text 10 10 nebconfig blocksize \\, 32;",
             "#X text 10 30 nebconfig -audiobuf \\, 11;",
             "#X obj 10 60 loadbang;",
             "#X msg 10 80 \\; pd dsp 1;",
             "#X obj 10 120 *~ 0;",
             "#X obj 10 150 dac~;"]
    # Objects 0-1 are the texts; 2 loadbang, 3 dsp message, 4 *~ 0, 5 dac~.
    connects = ["#X connect 2 0 3 0;", "#X connect 4 0 5 0;", "#X connect 4 0 5 1;"]
    n = 6
    for i in range(aVoices):
        lines.append("#X obj 100 60 phasor~ %d;" % (80 + i * 7))
        lines.append("#X obj 100 80 lop~ %d;" % (1500 + i * 20))
        lines.append("#X obj 100 100 lop~ %d;" % (1200 + i * 20))
        lines.append("#X obj 100 120 hip~ 40;")
        connects += ["#X connect %d 0 %d 0;" % (n, n + 1), "#X connect %d 0 %d 0;" % (n + 1, n + 2),
                     "#X connect %d 0 %d 0;" % (n + 2, n + 3), "#X connect %d 0 4 0;" % (n + 3)]
        n += 4
    return "\n".join(lines + connects) + "\n"


def Main():
    out, cs, sc, pd = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, "z_load.instr"), "w") as f:
        f.write(CSOUND.format(voices=cs))
    with open(os.path.join(out, "z_load.scd"), "w") as f:
        f.write(SC.format(voices=sc))
    with open(os.path.join(out, "z_load.pd"), "w") as f:
        f.write(Pd(pd))


if __name__ == "__main__":
    Main()

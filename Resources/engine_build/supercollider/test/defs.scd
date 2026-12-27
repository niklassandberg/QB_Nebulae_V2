// Synth defs for scbuftest; dir from the environment (SCB_DEFS).
var dir = "SCB_DEFS".getenv;
SynthDef(\thru, { Out.ar(0, In.ar(NumOutputBuses.ir)) }).writeDefFile(dir);
// One sample of 1 at the synth's start, sample-accurate.
SynthDef(\click, { OffsetOut.ar(0, Impulse.ar(0)); Line.kr(0, 0, 0.05, doneAction: 2) }).writeDefFile(dir);
// A 16384-point FFT and IFFT once per 16384 samples: all the work in one block.
SynthDef(\fftspike, {
    var chain = FFT(LocalBuf(16384), WhiteNoise.ar, 1);
    chain = PV_MagSmear(chain, 8);
    Out.ar(0, IFFT(chain) * 0.0001);
}).writeDefFile(dir);
"defs written".postln;
0.exit;

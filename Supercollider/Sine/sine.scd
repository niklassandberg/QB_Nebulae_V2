/*
nebconfigbegin
kernel,rt
blocksize,64
osc:pitch,/scsynth/freq,32.703,1046.502,exp
osc:blend,/scsynth/shift,1,2,exp
osc:window,/scsynth/amp,0,1
nebconfigend
*/

// pitch   frequency, 5 octaves (1V/oct), computed in Nebulae (exp)
// blend   moves the range up 1 octave (x1 .. x2)
//         (low 32.7-1046.5 Hz .. high 65.4-2093 Hz)
// window  volume
s.waitForBoot {
	NebInterface.init(s);
	NebInterface.synthDef(\sineSynth, {
        var sig, freq;

        freq = NebCtl.kr(\freq) * NebCtl.kr(\shift);

        sig = SinOsc.ar(freq) * NebCtl.kr(\amp);
        Out.ar(0, sig ! 2);
    }).add;
    s.sync;
    ~sine = Synth(\sineSynth);
    NebInterface.ready(s);
};
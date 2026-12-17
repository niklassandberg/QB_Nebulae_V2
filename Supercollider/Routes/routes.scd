/*
nebconfigbegin
page:pitch:note,/scsynth/note,24,84,lin,0.5
page:pitch:note,/sclang/note,24,84,lin,0.5
page:pitch:cutoff,/scsynth/cutoff,100,12000,exp,0.6
page:speed:detune,/scsynth/detune,0,24
osc:density,/scsynth/level,0,1
osc:reset,/sclang/pluck,0,1
cv:pitch,note
cv:speed,none
nebconfigend
*/

/* Where Nebulae sends a value: a template for the three routes.

   /scsynth/<name>  straight onto a control bus of scsynth (no sclang on
                    the way): note, cutoff, detune, level
   /sclang/<name>   to sclang, for code: NebInterface.onBusChange(\pluck, ...)
   both             note: the bus comes from scsynth, sclang only runs its
                    function (here it posts the note)

   pitch    page 1 note C1..C6 (pitch CV here), page 2 cutoff (red)
   speed    detune 0..24 semitones
   density  level of the drone
   reset    plucks (button or gate)

   A SynthDef reads any of them with NebCtl.kr(\name), already scaled.
*/
s.waitForBoot {
	NebInterface.init(s);
	NebInterface.synthDef(\routes, { |t_pluck = 0|
		var note = NebCtl.kr(\note).lag(0.02);
		var freq = note.midicps;
		var pluck = EnvGen.kr(Env.perc(0.005, 0.6), t_pluck);
		var sig = Saw.ar([freq, freq * NebCtl.kr(\detune).midiratio]).sum * 0.3;
		sig = RLPF.ar(sig, NebCtl.kr(\cutoff).lag(0.05).clip(20, 18000), 0.3);
		sig = sig * (NebCtl.kr(\level).lag(0.02) + pluck).min(1);
		Out.ar(0, (sig * 0.5) ! 2);
	}).add;
	s.sync;
	~routes = Synth(\routes);
	NebInterface.onBusChange(\pluck, { |v| if (v > 0) { ~routes.set(\t_pluck, 1) } });
	NebInterface.onBusChange(\note, { |v| "routes: note %".format(v.round(0.1)).postln });
	NebInterface.ready(s);
};
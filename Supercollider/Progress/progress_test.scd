/*
nebconfigbegin
osc:start,/sclang/bar,0,1
osc:size,/sclang/hold,1,10
osc:reset,/sclang/sweep,0,1
osc:freeze,/sclang/off,0,1
osc:density,/sclang/point,0,1
osc:overlap,/sclang/spread,0,1
source,latching,rising
osc:source,/sclang/meter,0,1
nebconfigend
*/

/* Test of the progress bar and the point on the five button LEDs (record,
   file, source, reset, freeze): NebInterface.progress / point / progressOff,
   nebio's /neb/led/progress and /neb/led/point. No sound out.

   start    the bar by hand, 0..1 (stays until freeze or the next patch)
   size     hold time for the sweep's end, 1..10 s (shown in the post window)
   reset    a sweep 0 -> 1 in 4 s, then the full bar for "size" seconds,
            after which the LEDs go back to Nebulae by themselves
   freeze   progressOff: the LEDs back to Nebulae at once
   density  a point instead of the bar, 0 = record .. 1 = freeze
   overlap  the point's spread, 0..1 (0.5 at source: file + reset half)
   source   on: the input level (-60..0 dB) as the bar, about 30 times a
            second (scsynth measures, sclang sends it to nebio); off: stops

   Expected: 0.3 = record full, file half; the rest dark. While the bar is
   shown, Nebulae's own button LEDs are hidden (the buttons still work).
*/
s.waitForBoot {
	var hold = 3, sweep, point = 0.5, spread = 0, meter;
	NebInterface.init(s);
	// scsynth cannot send to nebio itself: it replies to sclang, which
	// sends the bar on.
	NebInterface.synthDef(\progressMeter, {
		var amp = Amplitude.kr(SoundIn.ar([0, 1]).sum * 0.5, 0.01, 0.2);
		SendReply.kr(Impulse.kr(30), '/progress_test/meter', amp);
	}).add;
	s.sync;
	OSCdef(\progressMeter, { |msg|
		NebInterface.progress(msg[3].ampdb.linlin(-60, 0, 0, 1));
	}, '/progress_test/meter');

	NebInterface.onBusChange(\bar, { |v| NebInterface.progress(v) });
	NebInterface.onBusChange(\hold, { |v|
		hold = v.round(0.1);
		"progress test: hold % s".format(hold).postln;
	});
	NebInterface.onBusChange(\sweep, { |v|
		if (v > 0) {
			sweep.stop;
			sweep = Routine {
				(0, 0.01 .. 1).do { |p| NebInterface.progress(p); 0.04.wait };
				// Timed: gone "hold" seconds after this last message.
				NebInterface.progress(1, hold);
				"progress test: full bar, gone in % s".format(hold).postln;
			}.play;
		}
	});
	NebInterface.onBusChange(\point, { |v|
		point = v;
		NebInterface.point(point, spread);
	});
	NebInterface.onBusChange(\spread, { |v|
		spread = v;
		NebInterface.point(point, spread);
	});
	NebInterface.onBusChange(\meter, { |v|
		meter.free;
		meter = nil;
		if (v > 0) {
			meter = Synth(\progressMeter);
			"progress test: input meter on".postln;
		} {
			NebInterface.progressOff;
			"progress test: input meter off".postln;
		}
	});
	NebInterface.onBusChange(\off, { |v|
		sweep.stop;
		NebInterface.progressOff;
		"progress test: off".postln;
	});
	NebInterface.ready(s);
};

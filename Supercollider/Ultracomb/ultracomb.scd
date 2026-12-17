/*
nebconfigbegin
osc:pitch,/scsynth/phasing,0,100
osc:speed,/scsynth/shift,-30,30
osc:start,/scsynth/flanging,0,1
osc:size,/scsynth/chaos,0,1
osc:density,/scsynth/multiplier,1,8
osc:blend,/scsynth/strength,0,1
osc:overlap,/scsynth/lowcut,30,22000,exp
osc:window,/scsynth/highcut,30,22000,exp
nebconfigend
*/

// Ultracomb, Au5's filter (after the open-source port github.com/Wasaka0/ultracomb).
// One chain: the input through a delay, 9 all-passes and a frequency shifter,
// summed 50/50 with the input through a second delay. The all-passes give
// notches against the dry branch, the shifter keeps them moving.
//   pitch    phasing: all-pass frequency and Q, 0 = near Nyquist, 100 = 1 kHz
//   speed    shift -30..30 Hz (centre = off)
//   start    flanging: delay of the all-pass branch, 0..2.5 ms
//   size     chaos: delay of the dry branch, 0..2.5 ms
//   density  multiplier: 1..8 chains in series, fractions fade in the next
//   blend    strength: dry/wet
//   overlap  low cut, window high cut: only the band between them is filtered
s.waitForBoot {
	NebInterface.init(s);
	NebInterface.synthDef(\ultracomb, {
		var maxStack = 8, numAllPass = 9, maxDelay = 0.0025;
		var nyquist = SampleRate.ir * 0.5;
		var apMax = nyquist - 1000;
		var phase = NebCtl.kr(\phasing).lag(0.1);
		var apFreq = Select.kr((phase >= 10) + (phase >= 30) + (phase >= 80), [
			apMax - ((apMax - 10000) / 10 * phase),
			10000 - ((phase - 10) * 250),
			5000 - ((phase - 30) * 70),
			1500 - ((phase - 80) * 25)
		]);
		var apQ = Select.kr((phase >= 10) + (phase >= 50) + (phase >= 70), [
			100 - (9.5 * phase),
			5 - ((phase - 10) * 0.075),
			2 - ((phase - 50) * 0.05),
			1 - ((phase - 70) * 0.02)
		]);
		var w0 = 2pi * apFreq / SampleRate.ir;
		var alpha = sin(w0) / (2 * apQ);
		var b0 = (1 - alpha) / (1 + alpha);
		var b1 = -2 * cos(w0) / (1 + alpha);
		var shift = NebCtl.kr(\shift).lag(0.1);
		// FreqShift at 0 Hz still shifts the phase, so it is faded out around the centre.
		var shiftOn = (shift.abs > 0.1).lag(0.05);
		var wetDelay = (NebCtl.kr(\flanging).clip(0, 1) ** 2.83 * maxDelay).lag(0.02);
		var dryDelay = (NebCtl.kr(\chaos).clip(0, 1) ** 2.83 * maxDelay).lag(0.02);
		var multiplier = NebCtl.kr(\multiplier).lag(0.05);
		var strength = NebCtl.kr(\strength).clip(0, 1).lag(0.01);
		var lowCut = NebCtl.kr(\lowcut).lag(0.05).clip(20, nyquist * 0.9);
		var highCut = NebCtl.kr(\highcut).lag(0.05).max(lowCut).clip(20, nyquist * 0.9);
		var rms = { |x| (x.squared.lag(0.3) + 1e-12).sqrt };
		var in = SoundIn.ar([0, 1]);
		var low = LPF.ar(LPF.ar(in, lowCut), lowCut);
		var high = HPF.ar(HPF.ar(in, highCut), highCut);
		var mid = in - low - high;
		var sig = mid;
		maxStack.do { |i|
			var weight = (multiplier - i).clip(0, 1);
			var wet = DelayC.ar(sig, maxDelay, wetDelay);
			numAllPass.do { wet = SOS.ar(wet, b0, b1, 1, b1.neg, b0.neg) };
			wet = wet + (shiftOn * (FreqShift.ar(wet, shift) - wet));
			wet = 0.5 * (DelayC.ar(sig, maxDelay, dryDelay) + wet);
			sig = sig + (weight * (wet - sig));
		};
		// The notches take level away: bring the band back to its input level.
		sig = sig * (rms.(mid) / rms.(sig).max(1e-4)).clip(0, 4);
		Out.ar(0, (mid + (strength * (sig - mid)) + low + high).clip2(1));
	}).add;
	s.sync;
	~ultracomb = Synth(\ultracomb);
	NebInterface.ready(s);
};

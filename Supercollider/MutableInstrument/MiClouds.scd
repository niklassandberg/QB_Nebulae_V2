/*
nebconfigbegin
ksmps,64
-B,2048
-b,512
sr,48000
freeze,latching,rising
reset,triggered,rising
source,latching,falling
file,incremental,falling
record,triggered,rising
osc:start,/scsynth/position,0,1
osc:density,/scsynth/density,0,1
osc:blend,/scsynth/drywet,0,1
osc:speed,/scsynth/speed,4,-4
osc:pitch,/scsynth/pitch,0,1
osc:overlap,/scsynth/size,0,1
osc:size,/scsynth/ssize,0,1
osc:window,/scsynth/texture,0,1
osc:freeze,/scsynth/freeze,0,1
osc:record,/scsynth/record,0,1
osc:record,/sclang/record,0,1
osc:record_alt,/scsynth/record_mode,0,1
osc:file,/scsynth/trig,0,1,raw
osc:reset,/scsynth/phase_reset,0,1
osc:filestate,/scsynth/record_reset,0,1
nebconfigend
*/

s.waitForBoot {

    NebInterface.init(s);
    s.sync;

    NebInterface.onBusChange(\record, { |val|
        if( val > 0.5 ) {
            "GOT RECORD ON".postln;
            ~clouds.set(\record_sc, 0);
            AppClock.sched( s.options.blockSize / s.sampleRate, {
                "SET RECORD OFF".postln;
                ~clouds.set(\record_sc, 1);
                nil;
            });
        };
    });

    NebInterface.synthDef(\micouds, {

        var pos = NebCtl.kr(\position).varlag(0.2);
        var dens = NebCtl.kr(\density);
        var drywet = NebCtl.kr(\drywet);
        var nebSpeed = NebCtl.kr(\speed);
        var pit = LinExp.kr(NebCtl.kr(\pitch).varlag(0.1), 0, 1, 0.125, 4.0);
        var size = NebCtl.kr(\size);
        var nebSize = NebCtl.kr(\ssize).varlag(0.2);
        var tex = NebCtl.kr(\texture);
        var freeze = NebCtl.kr(\freeze);
        var record = NebCtl.kr(\record);
        var record_mode = NebCtl.kr(\record_mode);
        var trig = NebCtl.kr(\trig);  // the file counter (raw)
        var phase_reset = NebCtl.kr(\phase_reset);
        var record_reset = NebCtl.kr(\record_reset);

        var input = SoundIn.ar([0, 1]);

        var out = MiClouds.ar(
            input, pit: pit, pos: pos, size: size, dens: dens, tex: tex, drywet: drywet, in_gain: 2.0,
            spread: 1.0, rvb: 0.0, fb: 0.0, freeze: freeze, mode: 3, trig: trig,
            speed: nebSpeed, ssize: nebSize, record: record, record_reset: record_reset, phasor_reset: phase_reset, record_mode: record_mode
        );

        //Out.ar(0, Limiter.ar(fb_output, 1.0, 0.01));
        Out.ar(0, out);
    }).add;

    s.sync;
    ~clouds = Synth(\micouds);
    NebInterface.ready(s);
};

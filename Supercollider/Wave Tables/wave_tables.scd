/*
nebconfigbegin
osc:pitch,/scsynth/freq,16.3515,523.248,exp
osc:blend,/scsynth/shift,1,4,exp
osc:speed,/scsynth/position,0,1
osc:window,/scsynth/scan,0,1
nebconfigend
*/

// Wavetable synth. The wt_*.wav files in the audio folder (mono, frames of
// 2048 samples, e.g. 256 x 2048 as from Serum) are prepared once without
// aliasing (NebPatch.loadWavetables) and kept in a cache until a file changes.
//   pitch   frequency, 5 octaves (1V/oct)
//   blend   moves the range up 2 octaves (x1 .. x4)
//           (low 16-523 Hz .. high 65-2093 Hz)
//   speed   position inside the wavetable file
//   window  scans across the files
// The four values go straight to scsynth (/scsynth/ in the block above), already
// scaled; the synth reads them with NebCtl.kr.
s.waitForBoot {
    var neb = NebInterface.init(s);
    var wtSize = 2048, numMaps = 16, ratio = 2.sqrt;  // as loadWavetables' defaults
    var bufs = neb.loadWavetables("^wt_.*wav$", wtSize, numMaps, ratio, true);
    if (bufs.isEmpty) {
        "wave_tables: no wt_*.wav in %".format(NebInterface.audioPath).warn;
    } {
        {
            var freq = NebCtl.kr(\freq) * NebCtl.kr(\shift);

            var sigs = bufs.collect { |b|
                var last = NebPatch.wavetablePositions(b, wtSize, numMaps) - 1.001;
                MultiWtOsc.ar(
                    freq,
                    NebCtl.kr(\position) * last,
                    0, 0,
                    bufnum: b, numTables: numMaps, wtSize: wtSize, ratio: ratio,
                    numOscs: 1, detune: 1.0,
                    interpolation: 4,  // cubic, cleaner than linear (2)
                    mapOffset: 1       // map 0 is unfiltered, see loadWavetables
                )
            };
            var wtScan = NebCtl.kr(\scan) * (bufs.size - 1);
            SelectX.ar(wtScan, sigs) ! 2 * 0.7
        }.play;
    };
    NebInterface.ready(s);
};

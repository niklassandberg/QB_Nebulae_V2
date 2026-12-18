NebInterface {
    classvar buses;
	classvar synthDefs;
    //classvar params;
	classvar remote;
	classvar server;
	classvar <>onReset;
	// While startup.scd boots scsynth early, /sclang/loadScFile waits: a patch
	// loaded before the first status reply rebooted the server.
	classvar <>earlyBoot = false;

    classvar initialized = false;
	
	classvar <>audioPath = nil;
	// Not in audioPath (emptied by USB loads) nor QB_Nebulae_V2 (updates).
	classvar <>wavetableCachePath = "/home/alarm/cache/wavetables/";
	
	classvar <>storedBuffers;
	classvar busCallbacks;
	classvar busValues;

	// Values the patch saves itself (see *stateAt / *statePut), one file per patch.
	classvar <>statePath = "/home/alarm/sc/";  // <patch>.state next to the .scd
	classvar <>saveDelay = 1.0;  // seconds after the last change before writing
	classvar currentPatch;       // name of the loaded .scd, nil when not loaded by Nebulae
	classvar state;
	classvar stateDirty = false;
	classvar saveTask;
	// Settings (see *initSettings): name -> value, name -> bus.
	classvar settings;
	classvar settingBuses;
	classvar pageBuses;          // encoder pages (Python): name -> bus of /neb/page/<name>
	// Where Nebulae sends the patch's values (see *prRoutes): name -> bus.
	classvar scsynthBuses;
	classvar sclangBuses;
	classvar routes = "";        // from /sclang/loadScFile, read by the next init
	// Version 0 (no \version key): the state dictionary alone.
	classvar stateVersion = 1;
	// +1 on every init, so an older NebPatch knows it is stale.
	classvar patch;
	classvar <generation = 0;

	/* Returns a NebPatch: the only way to get buffers (see NebPatch below).
	   s.waitForBoot {
	       var neb = NebInterface.init(s);
	       var rec = neb.addStereoAudioBuffer(20.0, true);
	       ...
	   };
	*/
    *init { |s|
		var params;
        if (initialized) {
            "NebInterface already initialized".warn;
			if (thisThread.isKindOf(Routine)) {
				this.prSoftReset(s);
			} {
				"Not inside of a Routine, nothing will happens by design.".warn;
				^patch;
			};
            //^this
        } {
			thisProcess.openUDPPort(3010);
            remote = NetAddr("127.0.0.1", 3011);
			onReset = {};
			storedBuffers = IdentityDictionary.new;
			busCallbacks = IdentityDictionary.new;
			busValues = IdentityDictionary.new;
			if (audioPath.isNil) {
				audioPath = "/home/alarm/audio/";
			};
        };
		
		server = s;
		synthDefs = [];
		buses = Dictionary.new;
		settingBuses = IdentityDictionary.new;
		pageBuses = IdentityDictionary.new;
		this.prRoutes;
		initialized = true;
		generation = generation + 1;
		patch = NebPatch(s, generation);
		this.prReadState;

        // assign the array here instead
        params = [
            \speed, \pitch, \start, \size, \blend,
            \density, \overlap, \window, \reset, \freeze,
            \record, \file, \source, \filestate, \sourcegate,
            \speed_alt, \pitch_alt, \start_alt, \size_alt, \blend_alt,
            \density_alt, \overlap_alt, \window_alt, \reset_alt, \freeze_alt,
            \source_alt, \record_alt, \file_alt,
            \record_instr, \file_instr, \source_instr,
            \reset_instr, \freeze_instr
        ];

        params.do { |name|
            this.addBus(name, "/neb/%".format(name));
        };

        OSCdef.new(\loadScFile, { |msg|
            var file = msg[1].asString;
			fork {
				var waited = 0;
				// the early boot first (at most 15 s), see earlyBoot
				while { earlyBoot and: { waited < 300 } } { 0.05.wait; waited = waited + 1 };
				earlyBoot = false;
				OSCdef(\hasBeenLoaded).free; // remove previous handshake listener before loading new file
				this.prSaveState; // the old patch's values, before its clocks are cleared
				currentPatch = PathName(file).fileNameWithoutExtension;
				routes = (msg[2] ? "").asString;
				file.load;
			};
        }, '/sclang/loadScFile');

		// A patch Nebulae refuses (see nebconfig.SCLANG_RESERVED): the old one
		// goes, nothing new comes.
		OSCdef.new(\free_n, { |msg|
			fork {
				OSCdef(\hasBeenLoaded).free;
				this.prSaveState;
				currentPatch = nil;
				routes = "";
				if (server.serverRunning) { this.init(server) };
			};
		}, '/sclang/free');

		OSCdef.new(\quit_n, { |msg|
            var code = "{ s.waitForBoot { NebInterface.init(s); s.quit; NebInterface.storedBuffers.clear; } }";
			var func = code.compile.value;
			this.prSaveState;
			func.value;
        }, '/sclang/quit');

		// Before Nebulae restarts: the values now, not after saveDelay.
		OSCdef.new(\save_n, { this.prSaveState }, '/sclang/save');

		^patch
    }

	*onBusChange { |name, action|
		busCallbacks[name] = action;
	}

    *addBus { |name, path, def = 0.0|
        var b = Bus.control(server, 1);
        b.set(def);
        buses[name] = b;
        OSCdef(name, { |msg| 
			var val = msg[1];
			b.set(val);
			busValues[name] = val;
			busCallbacks[name].value(val);
		}, path);
    }

	/* TODO: remove, will not be used.
	*addSynthReceiver { |symbol, action|
		OSCdef(symbol, { |msg| 
			action.value(msg[3]); 
		}, "/scsynth/" ++ symbol); // Ändrat + till ++
	}
	*/

    *bus { |name| ^buses[name] }
	*busValue { |name| ^busValues[name] ? 0.0 }

	/* Saved values of the patch: any key, any archivable SC object. They are
	   read in NebInterface.init and written by sclang itself (writeArchive)
	   saveDelay seconds after the last change, and at once when the next patch
	   is loaded or on /sclang/quit. File: statePath ++ <patch> ++ ".state", next
	   to the .scd. A firmware update keeps it, a USB load leaves it, and a
	   <patch>.state on the USB stick replaces it when that one is new or
	   changed (fileloader.py).

	   ~cutoff = NebInterface.stateAt(\cutoff, 1000);
	   NebInterface.statePut(\cutoff, ~cutoff);
	*/
	*stateAt { |key, default| ^state[key] ? default }

	*statePut { |key, value|
		state[key] = value;
		this.prStateChanged;
	}

	/* Settings: named numbers of the patch, each with its own control bus,
	   saved like the state (same file, same timing). Call it after
	   NebInterface.init and before the SynthDefs that read them.
	   Each entry: [name, default].

	   NebInterface.initSettings([
	       [\speed,  1.0],
	       [\reverb, 0.0],
	       [\tape,   0.0]
	   ]);

	   A saved value is used only if it is a number. Otherwise (first time, a
	   new setting, a value from another version of the patch) the default is
	   used. Saved settings that aren't declared any more are dropped.
	   Ranges are the patch's own business: NebInterface doesn't clip.

	   In a SynthDef:  NebSetting.kr(\speed)
	   From sclang:    NebInterface.setSetting(\speed, v)
	                   NebInterface.setting(\speed)
	*/
	*initSettings { |list|
		var saved = settings ? IdentityDictionary.new;
		settingBuses.do(_.free);
		settings = IdentityDictionary.new;
		settingBuses = IdentityDictionary.new;
		list.do { |entry|
			var name = entry[0].asSymbol, value = saved[name];
			if (value.isNumber.not) { value = entry[1] };
			settings[name] = value;
			settingBuses[name] = Bus.control(server, 1).set(value);
		};
	}

	*setting { |name| ^settings[name] }

	*settingBus { |name|
		var bus = settingBuses[name];
		if (bus.isNil) { Error("NebInterface: setting % not declared in initSettings".format(name)).throw };
		^bus
	}

	*setSetting { |name, value|
		if (settingBuses[name].isNil) { "NebInterface: setting % not declared in initSettings".format(name).warn; ^nil };
		settings[name] = value;
		settingBuses[name].set(value);
		this.prStateChanged;
		^value
	}

	/* Encoder pages: values a .scd gives the speed/pitch encoder in its
	   nebconfig block, owned by Python (encoderpages.py: click = next page,
	   turn = value, LEDs, CV target, saved as <patch>.pages):

	       page:speed:reverb,/neb/page/reverb,0,1
	       page:speed:tape,/neb/page/tape,0,1
	       cv:speed,none

	   Python sends each page, scaled to its range, to its path. A SynthDef
	   reads it with NebPage.kr(\reverb), the bus of /neb/page/reverb, made
	   on first use. (Pages and rawencoder are two ways to give an encoder more
	   values: with pages Python does the encoder, with rawencoder sclang.)
	*/
	*pageBus { |name|
		var bus = pageBuses[name];
		if (bus.isNil) {
			bus = Bus.control(server, 1);
			pageBuses[name] = bus;
			OSCdef(("page_" ++ name).asSymbol, { |msg| bus.set(msg[1]) }, "/neb/page/" ++ name);
		};
		^bus
	}

	/* Where Nebulae sends a value, set by the path in the .scd's nebconfig block:

	       osc:density,/scsynth/feedback,0,1           straight onto a control bus
	       page:pitch:note,/scsynth/note,16,76,lin,0.4  (no sclang on the way)
	       osc:reset,/sclang/strum,0,1                  to sclang: onBusChange(\strum, ...)

	   Nebulae reads the block (nebconfig.py) and sends the result with
	   /sclang/loadScFile: "scsynth:<name>=<bus> ... sclang:<name> ...". A SynthDef
	   reads any of them with NebCtl.kr(\feedback). A name with both: the bus
	   comes from scsynth, sclang only calls its function. Any other path
	   (/neb/page/<name>) is a page bus as before.
	*/
	*prRoutes {
		scsynthBuses = IdentityDictionary.new;
		sclangBuses = IdentityDictionary.new;
		routes.split($ ).do { |route|
			var kind = route.split($:), name, bus;
			if (kind.size == 2 and: { kind[0] == "scsynth" }) {
				#name, bus = kind[1].split($=);
				if (bus.notNil) {
					// Not reserved: the bus is above this client's allocator range
					// (maxLogins splits the buses), so reserve() would throw.
					bus = bus.asInteger;
					scsynthBuses[name.asSymbol] = Bus(\control, bus, 1, server);
				}
			};
			// The scsynth: routes come first: a name already there keeps its bus.
			if (kind.size == 2 and: { kind[0] == "sclang" }) {
				name = kind[1].asSymbol;
				if (scsynthBuses[name].isNil) { sclangBuses[name] = Bus.control(server, 1) };
				OSCdef(("sclang_" ++ name).asSymbol, { |msg|
					var val = msg[1];
					sclangBuses[name] !? { |b| b.set(val) };
					busValues[name] = val;
					busCallbacks[name].value(val);
				}, "/sclang/" ++ name);
			};
		};
	}

	// The bus of a name in the nebconfig block: /scsynth/, /sclang/ or a page.
	*ctlBus { |name|
		name = name.asSymbol;
		^scsynthBuses[name] ?? { sclangBuses[name] } ?? { this.pageBus(name) }
	}

	*prStateChanged {
		stateDirty = true;
		saveTask.stop;
		saveTask = Routine { saveDelay.wait; this.prSaveState }.play(SystemClock);
	}

	*prReadState {
		var path, data;
		state = IdentityDictionary.new;
		settings = IdentityDictionary.new;
		stateDirty = false;
		if (currentPatch.isNil) { ^this };
		path = statePath ++ currentPatch ++ ".state";
		if (File.exists(path).not) { ^this };
		try {
			data = Object.readArchive(path);
		} { |err|
			"NebInterface: could not read %: %".format(path, err.errorString).warn;
		};
		if (data.isKindOf(IdentityDictionary).not) { ^this };
		case
		{ data[\version] == stateVersion } {
			state = data[\state] ? IdentityDictionary.new;
			settings = data[\settings] ? IdentityDictionary.new;
		}
		{ data[\version].isNil } {
			// Version 0: the state alone. Its numbers can become settings.
			state = data;
			settings = data.copy;
		}
		{ "NebInterface: % has unknown version %, using defaults".format(path, data[\version]).warn };
	}

	*prSaveState {
		var path;
		if (saveTask.notNil and: { thisThread !== saveTask }) { saveTask.stop };
		saveTask = nil;
		if (stateDirty.not or: { currentPatch.isNil }) { ^this };
		path = statePath ++ currentPatch ++ ".state";
		try {
			File.mkdir(statePath);
			IdentityDictionary[
				\version -> stateVersion,
				\state -> state,
				\settings -> settings
			].writeArchive(path);
			stateDirty = false;
		} { |err|
			"NebInterface: could not save %: %".format(path, err.errorString).warn;
		};
	}

	/* rawencoder: the .scd declares "speed,rawencoder" and/or "pitch,rawencoder"
	   in its nebconfig block. nebio then sends the encoder's steps and clicks
	   here, and the patch does everything else itself: value, buses, saving
	   (stateAt / statePut) and the encoder's two LEDs (led).
	   onStep gets the steps: -1 or 1 (-n / n if turned faster than nebio scans).
	   onClick gets 1 when pressed, 0 when released.
	   No steps arrive in secondary controls or the instr selector; a click
	   held when that happens still gets its 0.
	   Call it after NebInterface.init (init frees all OSCdefs).

	   NebInterface.rawEncoder(\pitch,
	       onStep:  { |steps| ... },
	       onClick: { |state| ... });
	*/
	*rawEncoder { |name, onStep, onClick|
		OSCdef(("rawenc_" ++ name).asSymbol, { |msg|
			onStep.value(msg[1]);
		}, "/sclang/enc/%".format(name).asSymbol);
		if (onClick.notNil) { this.encoderClick(name, onClick) };
	}

	/* Press/release of the speed or pitch encoder, raw or not: nebio sends it
	   for both encoders in a SuperCollider patch (not in secondary controls or
	   the instr selector). For a hybrid encoder Python still does its own
	   thing with the click too (speed jumps between 0.625 and 0.375, pitch
	   goes back to 0.6).
	   func gets 1 when pressed, 0 when released.
	   Call it after NebInterface.init (init frees all OSCdefs).

	   NebInterface.encoderClick(\pitch, { |state| ... });
	*/
	*encoderClick { |name, func|
		OSCdef(("encclick_" ++ name).asSymbol, { |msg|
			func.value(msg[1]);
		}, "/sclang/enc/%/click".format(name).asSymbol);
	}

	/* Colour of an encoder LED owned by the patch (rawencoder):
	   \speed_pos, \speed_neg, \pitch_pos or \pitch_neg, r g b 0-4095. */
	*led { |name, r, g, b|
		remote.sendMsg("/sc/led/%".format(name), r.asInteger, g.asInteger, b.asInteger);
	}
    
    *ready { |s|
		storedBuffers = IdentityDictionary.new;
        OSCdef.new(\hasBeenLoaded, { |msg|
            remote.sendMsg("/sc/up", 0);
        }, '/sclang/hasbeenloaded');
    }
	
    *synthDef { |name, defFunc|
        synthDefs.add(name);
        ^SynthDef(name, defFunc);
    }

    *prSoftReset { |s|
	
		var savedBuffers;
	
		CmdPeriod.run;
		s.freeAll;
		
		//s.freeAllBuffers;
		//Just free that should be freed.
		savedBuffers = storedBuffers.values.as(Set);
		Buffer.cachedBuffersDo(s, { |buf|
			if (savedBuffers.includes(buf).not) {
				buf.free; 
			}
		});
		savedBuffers.clear;

		busCallbacks.clear;
		
		synthDefs.do { |name|
			s.sendMsg("/d_free", name);
		};
		
		// Clocks
		TempoClock.default.clear;
		SystemClock.clear;
		AppClock.clear;

		// OSC / MIDI
		if(buses.notNil) { buses.values.do { |b| b.free }; buses.clear };
		if(settingBuses.notNil) { settingBuses.do(_.free); settingBuses.clear };
		if(pageBuses.notNil) { pageBuses.do(_.free); pageBuses.clear };
		if(sclangBuses.notNil) { sclangBuses.do(_.free); sclangBuses.clear };
		OSCdef.all.do(_.free);   // free OSC callbacks
		MIDIdef.freeAll;
		
		//This can just be done at runtime, gives error othervice if compiled
		//O.SCFunc._a.ll.do(_.free)
		
		//Dont do this, scsynth should be running.
		//s.quit;
		//s.boot;
			
		s.reset;
		s.sync; //s.reset; needs to been runned on server.
		s.sendMsg("/g_new", 1, 0, 0); //add default group, probably removed.
		s.sync;
		
		onReset.value;
		"Soft reset complete".postln;
    }
	
	*loadBuffers { | path, regex, storeBuff = false, callback |
	
		var paths = List.new;
		var loaded = 0;
		var buffers;

		PathName(path).filesDo { |pathname|
			var fname = pathname.fileName;
			if (regex.matchRegexp(fname)) {
				paths.add([fname.asSymbol, pathname.fullPath]);
			};
		};

		buffers = Array.newClear(paths.size);

		paths.do { |pair, i|
			
			var fname = pair[0].asSymbol;
			var fullPath = pair[1];
			
			if (storedBuffers.includesKey(fname)) {
				buffers[i] = storedBuffers[fname];
				loaded = loaded + 1;
				
				if (loaded == paths.size) {
					callback.(buffers);
				};
			} {
				Buffer.read(server, fullPath, action: { |buf|
					buffers[i] = buf;

					if (storeBuff) {
						storedBuffers[fname] = buf;
					};

					loaded = loaded + 1;
					if (loaded == paths.size) {
						callback.(buffers);
					};
				});
			};
		};
	}
	
	/*
		Example usage localy:
			s.waitForBoot {
				NebInterface.audioPath = "C:/Users/niksan/Desktop/wavetable_kasta";
				NebInterface.initAndLoadAudio(s, "^wt_.*wav$", true,
					{ |buffers|
					"All buffers loaded: %".format(buffers).postln;
					//doneFunc.(buffers);
				});
			};
	*/
	*initAndLoadAudio { | s, regex, storeBuff = false, callback |
		NebInterface.init(s);
		
		NebInterface.audioPath.postln;
		NebInterface.loadBuffers(NebInterface.audioPath, regex, storeBuff, callback);
	}
}

/* What NebInterface.init gives back: buffers can only be made through it,
   so they always come after init. When init runs again (next patch, or the
   patch calls it twice), the old NebPatch is stale and throws: the buffers
   it made are freed by that init (except stored ones).

   Each method waits until scsynth is done and returns the buffer(s), so it
   must run inside a Routine (s.waitForBoot is one).

   s.waitForBoot {
       var neb    = NebInterface.init(s);
       var rec    = neb.addStereoAudioBuffer(20.0, true);
       var tables = neb.loadAudio("^wt_.*wav$", true);
       ...
       NebInterface.ready(s);
   };

   storeBuff: kept in NebInterface.storedBuffers, so the next patch can get
   the same buffer back (with its content) instead of a new one.
*/
NebPatch {
	var <server, generation;

	*new { |server, generation| ^super.newCopyArgs(server, generation) }

	isValid { ^generation == NebInterface.generation }

	/* An empty buffer of seconds length, e.g. to record into. A stored
	   buffer with the same name, length and number of channels is reused;
	   one of another size is freed and a new one allocated. */
	addAudioBuffer { |seconds, numChannels = 1, storeBuff = false, name = \audioBuffer|
		var frames, buf;
		this.prCheck;
		frames = (server.sampleRate * seconds).asInteger;
		buf = NebInterface.storedBuffers[name];
		if (buf.notNil and: { buf.numFrames != frames or: { buf.numChannels != numChannels } }) {
			buf.free;
			NebInterface.storedBuffers.removeAt(name);
			buf = nil;
		};
		if (buf.isNil) {
			buf = Buffer.alloc(server, frames, numChannels);
			if (storeBuff) { NebInterface.storedBuffers[name] = buf };
			server.sync;
		};
		^buf
	}

	addStereoAudioBuffer { |seconds, storeBuff = false, name = \stereoBuffer|
		^this.addAudioBuffer(seconds, 2, storeBuff, name)
	}

	/* The files in path (default NebInterface.audioPath) whose names match
	   regex, as an Array of Buffers. Stored ones are reused by file name. */
	loadAudio { |regex, storeBuff = false, path|
		var buffers = List.new;
		this.prCheck;
		PathName(path ? NebInterface.audioPath).filesDo { |pathname|
			var fname = pathname.fileName.asSymbol;
			var buf;
			if (regex.matchRegexp(pathname.fileName)) {
				buf = NebInterface.storedBuffers[fname];
				if (buf.isNil) {
					buf = Buffer.read(server, pathname.fullPath);
					if (storeBuff) { NebInterface.storedBuffers[fname] = buf };
				};
				buffers.add(buf);
			};
		};
		server.sync;
		^buffers.asArray
	}

	/* Wavetable files (mono, frames of wtSize samples, e.g. 256 x 2048 as from
	   Serum) prepared for MultiWtOsc (WavetablePrep): every frame gets numMaps
	   band-limited copies, each step of ratio lower, so MultiWtOsc can play
	   each pitch without aliasing. Returns an Array of Buffers, like loadAudio.

	   Map 0 is the unfiltered table (fudgeFactor 0): nothing is cut where it
	   wouldn't alias. Pass MultiWtOsc the same numMaps and ratio (numTables,
	   ratio) and mapOffset: 1, so each map is used only up to the pitch where
	   it would start to alias. interpolation: 4 (cubic) is cleaner than 2.

	   The defaults (ratio sqrt 2, 16 maps) were the best measured at 48 kHz,
	   65 Hz .. 2 kHz: aliasing -64 .. -84 dB, harmonics up to 17 .. 23 kHz.
	   Upstream's ratio 2, 8 maps, fudgeFactor 0.5 aliases up to -41 dB.
	   Memory: positions x numMaps x wtSize x 4 bytes (34 MB for 256 x 2048).

	   Preparing takes a while, so the result is saved in
	   NebInterface.wavetableCachePath and reused as long as the audio file is
	   unchanged (same md5, or size + time on a PC). A changed file is prepared
	   again and its old cache file deleted.

	   var tables = neb.loadWavetables("^wt_.*wav$", storeBuff: true);
	   MultiWtOsc.ar(freq, pos, bufnum: tables[0], wtSize: 2048, numTables: 16, ratio: 2.sqrt,
	       interpolation: 4, mapOffset: 1)
	   pos: 0 .. NebPatch.wavetablePositions(tables[0], 2048, 16) - 1
	*/
	loadWavetables { |regex, wtSize = 2048, numMaps = 16, ratio = 1.4142135623731, storeBuff = false, path, fudgeFactor = 0|
		var buffers = List.new, cacheDir = NebInterface.wavetableCachePath;
		this.prCheck;
		File.mkdir(cacheDir);
		PathName(path ? NebInterface.audioPath).filesDo { |pathname|
			var src = pathname.fullPath, base, cacheFile, key, buf;
			if (regex.matchRegexp(pathname.fileName)) {
				base = pathname.fileNameWithoutExtension;
				cacheFile = cacheDir ++ "%_%_%x%r%f%.wav".format(base, this.prFileKey(src), wtSize, numMaps,
					ratio.round(0.001), fudgeFactor.round(0.001));
				key = PathName(cacheFile).fileName.asSymbol;
				buf = NebInterface.storedBuffers[key];
				if (buf.isNil) {
					if (this.prCacheValid(src, cacheFile, wtSize, numMaps).not) {
						this.prPrepareWavetable(src, cacheFile, base, wtSize, numMaps, ratio, fudgeFactor);
					};
					buf = Buffer.read(server, cacheFile);
					if (storeBuff) { NebInterface.storedBuffers[key] = buf };
				};
				buffers.add(buf);
			};
		};
		server.sync;
		^buffers.asArray
	}

	// Number of wavetable positions in a buffer from loadWavetables.
	*wavetablePositions { |buf, wtSize = 2048, numMaps = 16|
		^buf.numFrames div: (wtSize * numMaps)
	}

	// Same content -> same key. md5 on Linux; size and time elsewhere.
	prFileKey { |file|
		var md5;
		if (thisProcess.platform.name == \linux) {
			md5 = ("md5sum " ++ file.shellQuote).unixCmdGetStdOut.split($ )[0];
			if (md5.size == 32) { ^md5 };
		};
		^"%-%".format(File.fileSize(file), File.mtime(file))
	}

	// A cache file cut short (power off while writing) is made again.
	prCacheValid { |src, cacheFile, wtSize, numMaps|
		var srcFile, cache, ok;
		if (File.exists(cacheFile).not) { ^false };
		srcFile = SoundFile.openRead(src);
		cache = SoundFile.openRead(cacheFile);
		ok = srcFile.notNil and: { cache.notNil } and: {
			cache.numFrames == ((srcFile.numFrames div: wtSize) * numMaps * wtSize)
		};
		srcFile !? { srcFile.close };
		cache !? { cache.close };
		^ok
	}

	prPrepareWavetable { |src, cacheFile, base, wtSize, numMaps, ratio, fudgeFactor|
		var prep = WavetablePrep(src, wtSize, numMaps, ratio).fudgeFactor_(fudgeFactor), t = Main.elapsedTime;
		"NebPatch: preparing wavetable % ...".format(PathName(src).fileName).postln;
		prep.readSync;
		(NebInterface.wavetableCachePath ++ base ++ "_*.wav").pathMatch.do { |old|
			if (old != cacheFile) { File.delete(old) };
		};
		prep.write(cacheFile);
		"NebPatch: % positions done in % s".format(prep.tables.size, (Main.elapsedTime - t).round(0.1)).postln;
	}

	prCheck {
		if (this.isValid.not) {
			Error("NebPatch: NebInterface.init was called again, use the NebPatch it returned").throw;
		};
		if (thisThread.isKindOf(Routine).not) {
			Error("NebPatch: call it inside a Routine (e.g. s.waitForBoot)").throw;
		};
	}
}

// -----------------------------
// Base generic class
// -----------------------------
UGenValueRange : UGen {
    
	*mapFunc { |val, srclo, srchi, min, max|
        ^val.linlin(srclo, srchi, min, max)
    }

    *kr { |srclo = 0, srchi = 1, min = nil, max = nil|
        var val;
		
		if(min.notNil and: max.isNil) {
			Error("NebInterface: tre number arguments not valid, 2 or 4 is").throw;
		};
		
		if(min.isNil or: max.isNil) {
			min = srclo;
			max = srchi;
			srclo = 0;
			srchi = 1;
		};
		
        val = In.kr(NebInterface.bus(this.busKey));
        ^this.mapFunc(val, srclo, srchi, min, max)
    }
}

// A setting declared with NebInterface.initSettings: NebSetting.kr(\reverb)
NebSetting {
	*kr { |name| ^In.kr(NebInterface.settingBus(name)) }
}

// A value of the .scd's nebconfig block (osc:, page:, hold:): NebCtl.kr(\reverb),
// wherever it is sent (/scsynth/, /sclang/ or /neb/page/).
NebCtl {
	*kr { |name| ^In.kr(NebInterface.ctlBus(name)) }
}

// As NebCtl, the older name.
NebPage {
	*kr { |name| ^In.kr(NebInterface.ctlBus(name)) }
}

NebPitch         : UGenValueRange { *busKey { ^\pitch } }
NebSpeed         : UGenValueRange { *busKey { ^\speed } }
NebStart         : UGenValueRange { *busKey { ^\start } }
NebSize          : UGenValueRange { *busKey { ^\size } }
NebBlend         : UGenValueRange { *busKey { ^\blend } }
NebDensity       : UGenValueRange { *busKey { ^\density } }
NebOverlap       : UGenValueRange { *busKey { ^\overlap } }
NebWindow        : UGenValueRange { *busKey { ^\window } }
NebFile          : UGenValueRange { *busKey { ^\file } }
NebReset : UGenValueRange {

    *busKey { ^\reset } 
    
	/*
    *mapFunc { |val, srclo, srchi, min, max| 
        var fileSig = NebFile.kr(0, 1);
		var resetValue = val.linlin(srclo, srchi, min, max);
		var isHigh = fileSig > 0.5 && resetValue > 0.5;
        var trigger = Trig1.kr( HPZ1.kr(isHigh) > 0, 0.1);
        SendReply.kr(trigger, '/scsynth/zeroBuffer');
        ^resetValue
    }
	*/

}
NebRecord        : UGenValueRange { *busKey { ^\record } }
NebFilestate     : UGenValueRange { *busKey { ^\filestate } }
NebSource        : UGenValueRange { *busKey { ^\source } }
NebSourcegate    : UGenValueRange { *busKey { ^\sourcegate } }
NebFreeze        : UGenValueRange { *busKey { ^\freeze } }

NebSpeed_alt     : UGenValueRange { *busKey { ^\speed_alt } }
NebPitch_alt     : UGenValueRange { *busKey { ^\pitch_alt } }
NebStart_alt     : UGenValueRange { *busKey { ^\start_alt } }
NebSize_alt      : UGenValueRange { *busKey { ^\size_alt } }
NebBlend_alt     : UGenValueRange { *busKey { ^\blend_alt } }
NebDensity_alt   : UGenValueRange { *busKey { ^\density_alt } }
NebOverlap_alt   : UGenValueRange { *busKey { ^\overlap_alt } }
NebWindow_alt    : UGenValueRange { *busKey { ^\window_alt } }
NebReset_alt     : UGenValueRange { *busKey { ^\reset_alt } }
NebFreeze_alt    : UGenValueRange { *busKey { ^\freeze_alt } }
NebSource_alt    : UGenValueRange { *busKey { ^\source_alt } }
NebRecord_alt    : UGenValueRange { *busKey { ^\record_alt } }
NebFile_alt      : UGenValueRange { *busKey { ^\file_alt } }

NebRecord_instr  : UGenValueRange { *busKey { ^\record_instr } }
NebFile_instr    : UGenValueRange { *busKey { ^\file_instr } }
NebSource_instr  : UGenValueRange { *busKey { ^\source_instr } }
NebReset_instr   : UGenValueRange { *busKey { ^\reset_instr } }
NebFreeze_instr  : UGenValueRange { *busKey { ^\freeze_instr } }

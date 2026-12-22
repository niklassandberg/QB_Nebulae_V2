var initAudioPath = "C:/Users/niksan/Desktop/wavetable_kasta";
var initScdFilePath = "C:/Users/niksan/Documents/QB_Nebulae_V2/Supercollider/Wave Tables/wave_tables.scd";

var guiAddr = NetAddr("127.0.0.1", 3010); // NebInterface OSC receiver

// Define the discrete pitch values (in Hz)
var pitchValues = [0.0, 0.2, 0.4, 0.6, 0.8, 1.0];
// Snap mode flag
var pitchPressed = false;

var width = 600, height = 650; // Increased height for new UI elements
var filePathBox, audioPathBox;
var statusLamp, statusAudioPathLamp;

var startKnob, densityKnob, blendKnob, speedKnob, pitchKnob, sizeKnob, overlapKnob, windowKnob;

var buttonFile, buttonReset;

var upperText;
var background_color = Color.new255(0, 0, 40);


s.quit; // Stäng av servern om den redan körs
s.options.inDevice = "MME : MOTU Analog 1-2 (MOTU Audio Wav";
s.options.outDevice = "MME : MOTU Phones 1-2 (MOTU Audio Wav";


// INTERFACE INIT
NebInterface.audioPath = initAudioPath;
NebInterface.init(s);

Window.closeAll;
w = Window.new("NEBULAE V2", Rect(0, 0, width, height), false).alwaysOnTop_(true).background_(background_color).front;

upperText = StaticText.new(w, Rect(width/2-50, 20, 100, 20));
upperText.stringColor_(Color.white).string_("Nebulae SC").font_(Font("Yuppy TC", 18));

// KNOBS
startKnob = Knob.new(w, Rect(60, 100, 80, 80)).color_([Color.white, background_color, background_color]);
densityKnob = Knob.new(w, Rect(60, 250, 80, 80)).color_([Color.white, background_color, background_color]);
blendKnob = Knob.new(w, Rect(150, 380, 80, 80)).color_([Color.white, background_color, background_color]);
speedKnob = Knob.new(w, Rect(width/2-60, 90, 120, 120)).color_([Color.white, background_color, background_color]);
pitchKnob = Knob.new(w, Rect(width/2-60, 230, 120, 120)).color_([Color.white, background_color, background_color]);
sizeKnob = Knob.new(w, Rect(width-140, 100, 80, 80)).color_([Color.white, background_color, background_color]);
overlapKnob = Knob.new(w, Rect(width-140, 250, 80, 80)).color_([Color.white, background_color, background_color]);
windowKnob = Knob.new(w, Rect(width-230, 380, 80, 80)).color_([Color.white, background_color, background_color]);

// STATIC TEXTS
StaticText.new(w, Rect(width/3.3, 100, 100, 100)).stringColor_(Color.white).string_("speed").font_(Font("Yuppy TC", 18));
StaticText.new(w, Rect(width/3.3, 240, 100, 100)).stringColor_(Color.white).string_("pitch").font_(Font("Yuppy TC", 20));
StaticText.new(w, Rect(width/7.5, 30, 200, 100)).stringColor_(Color.white).string_("start").font_(Font("Yuppy TC", 18));
StaticText.new(w, Rect(width/1.25, 30, 200, 100)).stringColor_(Color.white).string_("size").font_(Font("Yuppy TC", 18));
StaticText.new(w, Rect(width/1.28, 180, 200, 100)).stringColor_(Color.white).string_("overlap").font_(Font("Yuppy TC", 18));
StaticText.new(w, Rect(width/8.25, 180, 200, 100)).stringColor_(Color.white).string_("density").font_(Font("Yuppy TC", 18));
StaticText.new(w, Rect(width/3.6, 310, 200, 100)).stringColor_(Color.white).string_("blend").font_(Font("Yuppy TC", 18));
StaticText.new(w, Rect(width/1.6, 310, 200, 100)).stringColor_(Color.white).string_("window").font_(Font("Yuppy TC", 18));

// --- ROUTES: what Nebulae does with the patch's nebconfig block (nebconfig.py) ---
// osc:<control>,<path>,<min>,<max>[,curve]: the control's 0..1 value, scaled, goes
// to <path>: /scsynth/<name> straight onto a control bus (16000 + the order the
// names first appear), anything else to sclang. A control without a line is not sent.
~reserved = ["loadScFile", "hasbeenloaded", "save", "quit", "free",
    "enc/pitch", "enc/speed", "enc/pitch/click", "enc/speed/click"];
~bindings = IdentityDictionary.new;  // control -> [[path, lo, hi, curve], ...]
~pageDefaults = [];                  // [[path, lo, hi, curve, default], ...]
~scsynthBuses = Dictionary.new;      // name -> bus
~routes = "";

~scale = { |value, lo, hi, curve|
    var v = value.clip(0, 1), out;
    case
    { curve == "raw" } { value }
    { curve == "exp" } { lo * ((hi / lo) ** v) }
    { curve == "int" } { (lo + ((hi - lo) * v)).round }
    { lo + ((hi - lo) * v) };
};

~readRoutes = { |path|
    var inside = false, scsynthNames = List.new, sclangNames = List.new;
    ~bindings = IdentityDictionary.new;
    ~pageDefaults = [];
    File.readAllString(path).split($\n).do { |line|
        line = line.replace("\r", "");
        if (line.beginsWith("nebconfigend")) { inside = false };
        if (inside and: { line.beginsWith("#").not }) {
            var values = line.split($,).collect(_.stripWhiteSpace), key = values.removeAt(0);
            var routed = key.beginsWith("osc:") or: { key.beginsWith("page:") } or: { key.beginsWith("hold:") };
            if (routed and: { values.size >= 3 }) {
                var p = values[0], lo = values[1].asFloat, hi = values[2].asFloat;
                var curve = (values[3] ? "").toLower;
                if (curve.isEmpty) { curve = "lin" };
                if (p.beginsWith("/scsynth/") and: { p.size > 9 } and: { scsynthNames.includesEqual(p[9..]).not }) {
                    scsynthNames.add(p[9..]);
                };
                if (p.beginsWith("/sclang/") and: { p.size > 8 } and: { sclangNames.includesEqual(p[8..]).not }) {
                    sclangNames.add(p[8..]);
                };
                if (key.beginsWith("osc:")) {
                    var control = key[4..].asSymbol;
                    ~bindings[control] = (~bindings[control] ? []).add([p, lo, hi, curve]);
                } {
                    ~pageDefaults = ~pageDefaults.add([p, lo, hi, curve, (values[4] ? "0").asFloat]);
                };
            };
        };
        if (line.beginsWith("nebconfigbegin")) { inside = true };
    };
    ~scsynthBuses = Dictionary.new;
    scsynthNames.do { |name, i| ~scsynthBuses[name] = 16000 + i };
    ~routes = (scsynthNames.collect { |name, i| "scsynth:%=%".format(name, 16000 + i) }
        ++ sclangNames.collect { |name| "sclang:" ++ name }).join(" ");
};

~sendPath = { |p, out|
    case
    { p.beginsWith("/sclang/") and: { ~reserved.includesEqual(p[8..]) } } { }
    { p.beginsWith("/scsynth/") } {
        var bus = ~scsynthBuses[p[9..]];
        if (bus.notNil) { s.sendMsg("/c_set", bus, out) };
    }
    { guiAddr.sendMsg(p, out) };
};

~send = { |control, value|
    (~bindings[control.asSymbol] ? []).do { |b|
        ~sendPath.(b[0], ~scale.(value, b[1], b[2], b[3]));
    };
};

// --- SYNK Help function ---
~syncGuiToNeb = {
    "Syncing GUI knobs to Nebulae...".postln;
    ~send.(\start, startKnob.value);
    ~send.(\density, densityKnob.value);
    ~send.(\blend, blendKnob.value);
    ~send.(\speed, speedKnob.value);
    ~send.(\pitch, pitchKnob.value);
    ~send.(\size, sizeKnob.value);
    ~send.(\overlap, overlapKnob.value);
    ~send.(\window, windowKnob.value);
    ~send.(\file, buttonFile.value);
    ~send.(\reset, buttonReset.value);
    ~pageDefaults.do { |p| ~sendPath.(p[0], ~scale.(p[4], p[1], p[2], p[3])) };
};

// HELPERS
~bindKnob = { |knob, oscName|
    knob.action_ { |k|
        ~send.(oscName, k.value);
    };
};

pitchKnob.action_ { |k|
    var val = k.value;
    if (pitchPressed) {
		var diffs = pitchValues.collect { |p| (p - val).abs };
		var idx = diffs.indexOf(diffs.minItem);
		val = pitchValues[idx];
		k.value = val;
    };
    ("pitch value: %".format(val)).postln;
    ~send.(\pitch, val);
};

~bindKnob.(startKnob, \start);
~bindKnob.(densityKnob, \density);
~bindKnob.(blendKnob, \blend);
~bindKnob.(speedKnob, \speed);
~bindKnob.(sizeKnob, \size);
~bindKnob.(overlapKnob, \overlap);
~bindKnob.(windowKnob, \window);

// FILE PATH UI
StaticText.new(w, Rect(50, 475, 200, 20))
    .string_("SC file path:")
    .stringColor_(Color.gray).font_(Font("Arial", 10));

filePathBox = TextField.new(w, Rect(50, 500, 500, 30))
    .string_(initScdFilePath)
    .font_(Font("Arial", 12))
    .background_(Color.black)
    .stringColor_(Color.white);

statusLamp = UserView.new(w, Rect(15, 505, 20, 20));
statusLamp.drawFunc = { |v|
    Pen.fillColor = v.getProperty(\color) ?? { Color.red };
    Pen.fillOval(v.bounds.moveTo(0,0));
};
statusLamp.setProperty(\color, Color.red);

// AUDIO PATH UI
StaticText.new(w, Rect(50, 545, 200, 20))
    .string_("Audio directory path:")
    .stringColor_(Color.gray).font_(Font("Arial", 10));

audioPathBox = TextField.new(w, Rect(50, 570, 500, 30))
    .string_(initAudioPath)
    .font_(Font("Arial", 12))
    .background_(Color.black)
    .stringColor_(Color.white);

statusAudioPathLamp = UserView.new(w, Rect(15, 575, 20, 20));
statusAudioPathLamp.drawFunc = { |v|
    Pen.fillColor = v.getProperty(\color) ?? { Color.red };
    Pen.fillOval(v.bounds.moveTo(0,0));
};
statusAudioPathLamp.setProperty(\color, Color.red);

// ACTIONS
filePathBox.action_({ |field|
    var path = field.string.replace("\\", "/");
    {
        statusLamp.setProperty(\color, Color.red); // Reset to red while loading
        statusLamp.refresh;
    }.defer;
    ~readRoutes.(path);
    guiAddr.sendMsg("/sclang/loadScFile", path, ~routes);
    ("Sent OSC /sclang/loadScFile % %".format(path, ~routes)).postln;
    // As Nebulae: ping until the patch's NebInterface.ready answers with /neb/sc/up.
    ~upReceived = false;
    ~pingTask.stop;
    ~pingTask = Routine {
        50.do {
            0.5.wait;
            if (~upReceived) { nil.alwaysYield };
            guiAddr.sendMsg("/sclang/hasbeenloaded", 0);
        };
    }.play(AppClock);
});

audioPathBox.action_({ |field|
    var path = field.string.replace("\\", "/");
    if (File.exists(path)) {
        NebInterface.audioPath = path;
        {
            statusAudioPathLamp.setProperty(\color, Color.green);
            statusAudioPathLamp.refresh;
        }.defer;
        ("NebInterface.audioPath set to: " ++ path).postln;
    } {
        {
            statusAudioPathLamp.setProperty(\color, Color.red);
            statusAudioPathLamp.refresh;
        }.defer;
        ("ERROR: Directory does not exist: " ++ path).warn;
    };
});


buttonFile = Button.new(w, Rect(50, 420, 40, 40))
		.states_([
			["", Color.black, Color.white],
			["", Color.black, Color.gray]
		])
		.action_({ |btn|
			~send.(\file, btn.value);
			("file: " ++ btn.value).postln;
		});

	buttonReset = Button.new(w, Rect(width-90, 420, 40, 40))
		.states_([
			["", Color.black, Color.white],
			["", Color.black, Color.gray]
		])
		.action_({ |btn|
			~send.(\reset, btn.value);
			("reset: " ++ btn.value).postln;
		});

	StaticText.new(w, Rect(45, 400, 50, 20))
		.string_("file")
		.stringColor_(Color.white)
		.font_(Font("Yuppy TC", 14))
		.align_(\center);

	StaticText.new(w, Rect(width-95, 400, 50, 20))
		.string_("reset")
		.stringColor_(Color.white)
		.font_(Font("Yuppy TC", 14))
		.align_(\center);


// INITIAL STATE FOR AUDIO LAMP
if(NebInterface.audioPath.notNil && File.exists(NebInterface.audioPath)) {
    statusAudioPathLamp.setProperty(\color, Color.green);
};

// KEYBOARD HANDLING
~pLastDown = 0;
~debounceMS = 50;

w.view.keyDownAction_ { |view, char, mods|
    if (char.asString == "P") {
        var now = thisThread.clock.seconds * 1000;
        if ((now - ~pLastDown) > ~debounceMS) {
            pitchPressed = pitchPressed.not;
            ~pLastDown = now;
            "P pressed = true".postln;
        };
    };
	if (char.asString == "p") {
        var now = thisThread.clock.seconds * 1000;
        if ((now - ~pLastDown) > ~debounceMS) {
			var val = 0.6;
			pitchKnob.value = val;
			~send.(\pitch, val);
            pitchPressed = false;
            ~pLastDown = now;
            "Double p pressed = true".postln;
        };
    };
};

~setupTestGUI = {
    "Setup OSC Receiver for GUI".postln;
	thisProcess.openUDPPort(3011);
    OSCdef(\instrup, { |msg|
        ~upReceived = true;
        {
			~syncGuiToNeb.value;
            "GUI is up!".postln;
            statusLamp.setProperty(\color, Color.green);
            statusLamp.refresh;
        }.defer;
        {
			Window.allWindows.do { |win|
				if (win.view.children.any { |v| v.isKindOf(ScopeView) }) { win.close; }
			};
			FreqScope.new; s.scope;
        }.defer;
    }, '/neb/sc/up');
};

NebInterface.onReset = ~setupTestGUI;
~setupTestGUI.value;

audioPathBox.doAction;
filePathBox.doAction;

w.onClose_({ Window.closeAll; s.freeAll; });


s.freeAll();




~send.(\file, 1.0);
~send.(\reset, 1.0);
//Vänta
~send.(\file, 0.0);
~send.(\reset, 0.0);
# The nebconfig block of an instrument, one "key,value[,value...]" per line:
#   ksmps,64  -B,2048  -b,512  sr,48000      Csound
#   freeze,latching,rising                   button mode and edge
# The rest is the same for .scd, .pd and .prog:
#   speed,rawencoder                         the engine reads the encoder (/<engine>/enc/speed)
#   kernel,rt                                rt | normal | any
#   blocksize,256  -n,3  -r,48000            JACK
#   -z,64  -Z,1024                           .scd, .prog: the engine's block size and own buffer (0: none)
#   -audiobuf,3                              .pd: Pd's own buffer in ms (0: none, JACK's callback)
#   live,off                                 not loaded in live mode (livemode.py)
#   run,miRings                              .prog: binary or .sh/.py script
#   oscport,3020                             .prog (default 3020), .pd (default 3000)
#   osc:blend,/rings/structure,0,1[,lin|exp|int|raw]   raw: the value as it is (a counter), min/max unused
#                                            a control without one goes to /<name>, raw
#                                            (.scd: also onto its scsynth bus)
#   speedleds,playback                       osc:speed is a playback speed, shown on the LEDs
#   speedleds,off                            dark speed LEDs (default: the knob)
#   speed,pages                              (implied by page: lines)
#   page:pitch:note,/audrey/note,16,76[,curve[,default[,step]]]
#   cv:pitch,note                            page the CV goes to, or none
#   hold:record:speed:echo_cutoff,/audrey/echo_cutoff,100,8000[,curve[,default[,step]]]
#                                            the encoder while the button is held
#   hold:record+file:pitch:echo_volume,...   while file is held during the record hold
#   osc:density,/scsynth/feedback,0,1        .scd: a path /scsynth/<name> goes straight to
#                                            a control bus of scsynth, /sclang/<name> to
#                                            sclang (NebInterface.onBusChange), any other
#                                            path to sclang as it is; .pd/.prog: every
#                                            path to the engine's port. Reserved paths
#                                            are Nebulae's own messages, under the
#                                            engine's prefix (/sclang, /pd, /<program>):
#                                            an instrument that routes to one is not loaded
# Details: Programs/README.md.
#
# Where the entries are:
#   .instr  nebconfigbegin              .scd  /*
#   .prog   ksmps,64                          nebconfigbegin
#           nebconfigend                      speed,rawencoder
#                                             nebconfigend
#                                             */   (sclang never sees it)
#   .pd     one comment box per entry, starting with "nebconfig":
#           nebconfig kernel,rt
# A key given twice: the last one counts, except osc:, page: and hold: lines,
# which all count: a second line of the same page sends its value to one more
# path (its own min, max and curve). A line starting with # is a comment (a
# whole line only, not after an entry).

import io
import os
import re

import textfile

INSTR_DIRS = {"instr": ("/home/alarm/instr/", ".instr"),
              "supercollider": ("/home/alarm/sc/", ".scd"),
              "puredata": ("/home/alarm/pd/", ".pd"),
              "programs": ("/home/alarm/prog/", ".prog")}

# The engines' OSC ports on 127.0.0.1. Pd and a program: their oscport entry
# overrides the default; a Pd patch listens with [netreceive -u -b 3000] ->
# [oscparse] -> [list trim] (pdconvert.py converts the old TCP patches).
SCLANG_PORT = 3010
PD_PORT = 3000
PROG_PORT = 3020
# nebio's listener for every engine: /neb/led/..., /neb/sc/ready.
LISTEN_PORT = 3011
OSC_CURVES = ("lin", "exp", "int", "raw")
PAGE_STEP = 0.01
PAGE_FIELDS = "<path>,<min>,<max>[,curve[,default[,step]]]"
ENCODERS = ("speed", "pitch")
# Buttons on the shift register (kHoldPins in Nebulae's controlhandlerEncoders.cpp).
HOLD_BUTTONS = ("record", "file", "reset", "freeze", "source")

KERNELS = ("rt", "normal", "any")

SCSYNTH_PREFIX = "/scsynth/"
SCLANG_PREFIX = "/sclang/"
# Nebulae's own messages to every engine, under its prefix: never an
# instrument's route.
NEB_MESSAGES = ("save", "enc/pitch", "enc/speed", "enc/pitch/click", "enc/speed/click")
# And to sclang, which loads the patches.
SCLANG_RESERVED = ("loadScFile", "hasbeenloaded", "quit", "free")
SCLANG_RESERVED_PATHS = frozenset(SCLANG_PREFIX + name for name in NEB_MESSAGES + SCLANG_RESERVED)


# "/<prefix>/save", ...: an engine's own messages.
def reservedPaths(prefix):
    return frozenset(prefix + "/" + name for name in NEB_MESSAGES)


# The OSC prefix of a program: "/" + its name, what an OSC
# address cannot hold as "_".
def oscPrefix(name):
    return "/" + re.sub(r"[^A-Za-z0-9_.-]", "_", name)
# The top of scsynth's 16384 control buses, out of reach of sclang's allocator.
SCSYNTH_BUS_BASE = 16000
SCSYNTH_BUSES = 384

BLOCK_SIZES = (32, 64, 128, 256, 512, 1024)
DEFAULT_BLOCK_SIZE = 128
NPERIODS = (2, 3, 4)
DEFAULT_NPERIODS = 3
ENGINE_BLOCK_SIZES = (16, 32, 64, 128, 256, 512, 1024)
DEFAULT_ENGINE_BLOCK_SIZE = 64
OWN_BUFFERS = (0, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384)
DEFAULT_SAMPLE_RATE = 48000

PD_STATEMENT = re.compile(r"(?<!\\);[ \t]*\r?\n")
PD_NEBCONFIG = re.compile(r"^#X text -?\d+ -?\d+ nebconfig\s+(.*?);?$", re.S)
PD_WIDTH = re.compile(r",f \d+$")


def instrumentDir(bank):
    return INSTR_DIRS.get(bank, INSTR_DIRS["instr"])[0]


def instrumentPath(bank, instr):
    folder, ext = INSTR_DIRS.get(bank, INSTR_DIRS["instr"])
    return folder + instr + ext


class NebConfig(object):
    def __init__(self, entries, body=""):
        self._dict = dict()
        self._lines = []  # every entry in block order, a key given twice too
        for line in entries:
            line = line.rstrip()
            if not line or line.lstrip().startswith("#"):
                continue
            values = line.split(",")
            key = values.pop(0)
            self._lines.append((key, values))
            self._dict[key] = values
        self.body = body  # the file without the block

    @classmethod
    def read(cls, bank, instr):
        return cls.readFile(instrumentPath(bank, instr))

    @classmethod
    def readFile(cls, path):
        text = textfile.read(path)
        if path.endswith(".pd"):
            return cls(_pdEntries(text), text)
        entries, body = _blockEntries(text)
        return cls(entries, body)

    def entry(self, name):
        return self._dict.get(name)

    def value(self, name, default=None):
        values = self._dict.get(name)
        return values[0] if values else default

    def asDict(self):
        return self._dict

    def encoderType(self, name):
        value = self.value(name)
        value = value.strip().lower() if value else ""
        if value in ("rawencoder", "pages"):
            return value
        prefix = "page:%s:" % name
        if any(key.startswith(prefix) for key in self._dict):
            return "pages"
        return "hybrid"

    # The speed LEDs show, as the granular looper shows its speed: the knob
    # (None, the default), or "playback": the speed control's osc: value as a
    # playback speed (1 = normal, negative = backward); "off": dark.
    def speedLeds(self):
        value = (self.value("speedleds") or "").strip().lower()
        return value if value in ("playback", "off") else None

    def outputPeriod(self):
        ksmps = int(self.value("ksmps", "128"))
        sr = int(self.value("sr", "48000"))
        block_ms = (ksmps / float(sr)) * 1000.0
        return max(100.0, block_ms * 75)

    def holdWithTriggCombos(self):
        return []

    def kernel(self):
        value = self.value("kernel")
        return value.strip().lower() if value else "normal"

    def blockSize(self):
        return self._choice("blocksize", BLOCK_SIZES, DEFAULT_BLOCK_SIZE)

    def nPeriods(self):
        return self._choice("-n", NPERIODS, DEFAULT_NPERIODS)

    def engineBlockSize(self):
        return self._choice("-z", ENGINE_BLOCK_SIZES, DEFAULT_ENGINE_BLOCK_SIZE)

    def ownBuffer(self):
        return self._choice("-Z", OWN_BUFFERS, 0)

    def pdAudioBuf(self):
        value = self.value("-audiobuf")
        if value is None:
            return 0
        try:
            ms = int(value.strip())
        except ValueError:
            ms = -1
        if not 0 <= ms <= 1000:
            raise ValueError("-audiobuf %r: milliseconds, 0..1000" % value)
        return ms

    def sampleRate(self):
        value = self.value("-r")
        if value is None:
            return DEFAULT_SAMPLE_RATE
        try:
            rate = int(value.strip())
        except ValueError:
            rate = 0
        if rate <= 0:
            raise ValueError("-r %r: a sample rate in Hz, e.g. 48000" % value)
        return rate

    def run(self):
        value = self.value("run")
        if not value or not value.strip():
            return None
        value = value.strip()
        if os.path.isabs(value):
            return value
        return os.path.join(INSTR_DIRS["programs"][0], value)

    def oscPort(self, default=PROG_PORT):
        value = self.value("oscport")
        if value is None:
            return default
        try:
            port = int(value.strip())
        except ValueError:
            port = 0
        if not 1024 <= port <= 65535:
            raise ValueError("oscport %r: a UDP port, 1024..65535" % value)
        return port

    # ([(control, path, min, max, curve)], [error, ...])
    def oscBindings(self):
        bindings, errors = [], []
        for key, values in self._lines:
            if not key.startswith("osc:"):
                continue
            control = key[4:].strip()
            values = [v.strip() for v in values]
            try:
                if not control or len(values) < 3 or not values[0].startswith("/"):
                    raise ValueError("osc:<control>,<path>,<min>,<max>[,curve]")
                lo, hi = float(values[1]), float(values[2])
                curve = values[3].lower() if len(values) > 3 and values[3] else "lin"
                if curve not in OSC_CURVES:
                    raise ValueError("curve one of %s" % (OSC_CURVES,))
                if curve == "exp" and (lo <= 0 or hi <= 0):
                    raise ValueError("exp needs min and max > 0")
                bindings.append((control, values[0], lo, hi, curve))
            except ValueError as e:
                errors.append("%s,%s: %s" % (key, ",".join(values), e))
        return bindings, errors

    # ({encoder: [(name, path, min, max, curve, default, step, more)]}, [error, ...])
    # more: the further lines of the same page, [(path, min, max, curve)].
    def encoderPages(self):
        pages, errors, seen = {}, [], {}
        usage = "page:<speed|pitch>:<name>," + PAGE_FIELDS
        for key, values in self._lines:
            if not key.startswith("page:"):
                continue
            values = [v.strip() for v in values]
            try:
                parts = key.split(":")
                if len(parts) != 3 or parts[1] not in ENCODERS or not parts[2]:
                    raise ValueError(usage)
                pageList = pages.setdefault(parts[1], [])
                _addPage(pageList, seen, key, parts[2], _pageFields(values, usage))
            except ValueError as e:
                errors.append("%s,%s: %s" % (key, ",".join(values), e))
        return pages, errors

    # The encoders while a button is held ("record"), or while a second one is
    # pressed during that hold ("record+file"): as encoderPages, by layer.
    # ({layer: {encoder: [(name, path, min, max, curve, default, step)]}}, [error, ...])
    def holdPages(self):
        holds, errors, seen = {}, [], {}
        usage = "hold:<%s>[+<button>]:<speed|pitch>:<name>,%s" % ("|".join(HOLD_BUTTONS), PAGE_FIELDS)
        for key, values in self._lines:
            if not key.startswith("hold:"):
                continue
            values = [v.strip() for v in values]
            try:
                parts = key.split(":")
                if len(parts) != 4 or parts[2] not in ENCODERS or not parts[3]:
                    raise ValueError(usage)
                buttons = parts[1].split("+")
                if len(buttons) > 2 or len(set(buttons)) != len(buttons) \
                        or any(b not in HOLD_BUTTONS for b in buttons):
                    raise ValueError(usage)
                pageList = holds.setdefault(parts[1], {}).setdefault(parts[2], [])
                _addPage(pageList, seen, key, parts[3], _pageFields(values, usage))
            except ValueError as e:
                errors.append("%s,%s: %s" % (key, ",".join(values), e))
        return holds, errors

    # The names of the paths with this prefix in the osc:, page: and hold:
    # lines, in the order they first appear.
    def routeNames(self, prefix):
        names = []
        for key, values in self._lines:
            if not key.startswith(("osc:", "page:", "hold:")) or not values:
                continue
            path = values[0].strip()
            name = path[len(prefix):]
            if path.startswith(prefix) and name and name not in names:
                names.append(name)
        return names

    # name -> scsynth control bus of the "/scsynth/<name>" paths, then of
    # extra (the controls without an osc: line).
    def scsynthBuses(self, extra=()):
        names = _withExtra(self.routeNames(SCSYNTH_PREFIX), extra)[:SCSYNTH_BUSES]
        return dict((name, SCSYNTH_BUS_BASE + i) for i, name in enumerate(names))

    # The paths of reserved (a bank's own messages) this block routes to, in
    # the order they first appear: an instrument with any is not loaded.
    def reservedRoutes(self, reserved):
        paths = []
        for key, values in self._lines:
            if not key.startswith(("osc:", "page:", "hold:")) or not values:
                continue
            path = values[0].strip()
            if path in reserved and path not in paths:
                paths.append(path)
        return paths

    # What sclang needs to know, sent with /sclang/loadScFile: the scsynth bus of
    # each /scsynth/ name and the /sclang/ names to listen for.
    def scRoutes(self, extra=()):
        routes = ["scsynth:%s=%d" % (name, bus) for name, bus in self.scsynthBuses(extra).items()]
        routes += ["sclang:%s" % name for name in self.routeNames(SCLANG_PREFIX)]
        return " ".join(routes)

    def cvTargets(self):
        targets = {}
        for encoder in ("speed", "pitch"):
            value = self.value("cv:" + encoder)
            if value is not None:
                value = value.strip()
                targets[encoder] = None if value in ("", "none") else value
        return targets

    def _choice(self, key, choices, default):
        value = self.value(key)
        if value is None:
            return default
        try:
            number = int(value.strip())
        except ValueError:
            number = None
        if number not in choices:
            raise ValueError("%s %r: one of %s" % (key, value, choices))
        return number


def _withExtra(names, extra):
    return names + [name for name in extra if name not in names]


# A page's first line makes it; a later line of the same key (seen: key ->
# its page) adds a destination.
def _addPage(pageList, seen, key, name, fields):
    path, lo, hi, curve, default, step = fields
    if key in seen:
        seen[key][7].append((path, lo, hi, curve))
    else:
        seen[key] = (name, path, lo, hi, curve, default, step, [])
        pageList.append(seen[key])


# (path, min, max, curve, default, step) of a page: or hold: line.
def _pageFields(values, usage):
    if len(values) < 3 or not values[0].startswith("/"):
        raise ValueError(usage)
    lo, hi = float(values[1]), float(values[2])
    curve = values[3].lower() if len(values) > 3 and values[3] else "lin"
    if curve not in OSC_CURVES:
        raise ValueError("curve one of %s" % (OSC_CURVES,))
    if curve == "exp" and (lo <= 0 or hi <= 0):
        raise ValueError("exp needs min and max > 0")
    default = float(values[4]) if len(values) > 4 and values[4] else 0.0
    step = float(values[5]) if len(values) > 5 and values[5] else PAGE_STEP
    if not 0.0 < step <= 1.0:
        raise ValueError("step: a part of the range per click, 0 < step <= 1")
    return (values[0], lo, hi, curve, min(1.0, max(0.0, default)), step)


def _blockEntries(text):
    inside = False
    entries = []
    body = []
    for line in io.StringIO(text):
        if line.startswith("nebconfigbegin"):
            inside = True
        if inside:
            if line.startswith("nebconfigend"):
                inside = False
            elif not line.startswith("nebconfigbegin"):
                entries.append(line)
        else:
            body.append(line)
    return entries, "".join(body)


# Undoes Pd's escaped commas and the ", f 20" box width.
def _pdEntries(text):
    entries = []
    for statement in PD_STATEMENT.split(text):
        m = PD_NEBCONFIG.match(" ".join(statement.split()))
        if not m:
            continue
        entry = m.group(1).replace("\\,", ",").replace("\\;", ";").replace("\\$", "$")
        entry = re.sub(r"\s*,\s*", ",", entry.strip())
        entries.append(PD_WIDTH.sub("", entry))
    return entries

import control
import digitaldata
import encoderpages
import nebconfig
import nebio
import shiftregister as libSR
from controlhandler import ControlHandler, DIGITAL_CONTROLS

ENCODERS = ("speed", "pitch")
CV_ASSIGN_BUTTONS = ("file", "reset")
HOLD_PINS = {"record": libSR.PIN_RECORD, "file": libSR.PIN_NEXT, "reset": libSR.PIN_RESET,
             "freeze": libSR.PIN_FREEZE, "source": libSR.PIN_SOURCE}
# A hold: button reacts on release, so a hold is no press.
HOLD_EDGE_MODES = ("latching", "triggered", "incremental")

# Base for the SuperCollider, Pd and programs banks: the same nebconfig block
# and behaviour for all, the engine reached by OSC on oscPort. SC overrides how
# a value reaches its engine.
class EncoderControlHandler(ControlHandler):

    ENGINE_MODE = None
    # A nebio.ENGINE_TARGETS key.
    ENGINE_TARGET = "osc"

    def __init__(self, *args, **kwargs):
        self.oscPort = kwargs.pop("oscPort", None)
        super(EncoderControlHandler, self).__init__(*args, **kwargs)
        self.reserved = frozenset()
        # encoders[name][source]. A paged encoder keeps its hybrid channel for the CV.
        self.encoders = dict()
        for name in ENCODERS:
            self.encoders[name] = {"hybrid": self.channeldict[name],
                                   "rawencoder": control.ControlChannel(None, name, 0, "rawencoder")}
        self.rawReady = False
        self.pages = {}
        self.holds = {}            # layer ("record", "record+file") -> {encoder: EncoderPages}
        self.hold_since = {}       # button -> ms it went down, while down
        self.hold_active = None    # the layer the encoders show
        self.hold_used = False     # an encoder changed the layer: no press
        self.hold_blocked = set()  # second buttons of a layer: no press until released
        self.pageState = None
        self.page_sent = {}
        self.cv_assign = False
        self.bindings = {}  # control -> [(path, min, max, curve)], the osc: lines
        # The controls without an osc: line, sent to "/<name>".
        self.default_names = []
        self.osc_sent = {}
        self.speed_leds = None
        # The reserved paths the instrument routes to: not loaded.
        self.refused = []

    def setConfig(self, config, pages_path):  # nebconfig.NebConfig
        self.setRawActive(False)
        self.rawReady = False
        # The old instrument's LED colours.
        nebio.led_clear_sc()
        nebio.engine_set(self.ENGINE_TARGET, self.enginePrefix())
        self.reserved = self.reservedPaths()
        self.refused = config.reservedRoutes(self.reserved)
        for name in ENCODERS:
            source = config.encoderType(name)
            if source not in self.encoders[name] and source != "pages":
                self.classlog.error("%s,%s: not in this bank, hybrid", name, source)
                source = "hybrid"
            new = self.encoders[name]["hybrid" if source == "pages" else source]
            old = self.channeldict[name]
            if new is not old:
                # Same index: resistNormalSettings() pairs channels[i] with altchannels[i].
                self.channels[self.channels.index(old)] = new
                self.channeldict[name] = new
            self.classlog.info("%s: %s", name, source)
        bindings, errors = config.oscBindings()
        for error in errors:
            self.classlog.error("nebconfig: %s", error)
        self.setBindings(bindings)
        self.setPages(config, pages_path)
        self.setButtonConfig(config)
        self.setSpeedLeds(config)

    def setButtonConfig(self, nebConfig):
        output_period = nebConfig.outputPeriod()
        for ctrl in DIGITAL_CONTROLS:
            chn = self.channeldict.get(ctrl) or self.altchanneldict.get(ctrl)
            config = nebConfig.entry(ctrl) or self.defaultConfig.get(ctrl)
            if chn is None or config is None or len(config) < 2:
                continue
            edge = config[1]
            if ctrl in self.holdFirstButtons():
                if config[0] in HOLD_EDGE_MODES:
                    edge = "falling"
                else:
                    self.classlog.warning("%s,%s: also on while held for its hold: layer", ctrl, config[0])
            chn.setMode(config[0], edge)
            if config[0] == "triggered":
                chn.setOutputPeriod(output_period)
            else:
                chn.setOutputPeriod(digitaldata.DEFAULT_OUTPUT_PERIOD)

    # A control without an osc: line goes to "/<name>" as it is. Encoder
    # pages and raw encoders are never sent as a control (sendsControl,
    # sendControls).
    def setBindings(self, bindings):
        self.bindings = {}
        for control, path, lo, hi, curve in bindings:
            self.bindings.setdefault(control, []).append((path, lo, hi, curve))
        self.default_names = []
        for chn in self.channels + self.altchannels:
            if chn.name not in self.bindings:
                self.default_names.append(chn.name)
                self.bindings[chn.name] = [("/" + chn.name, 0.0, 1.0, "raw")]
        self.osc_sent = {}

    def setSpeedLeds(self, config):
        self.speed_leds = config.speedLeds()

    # What the speed LEDs show as a playback speed (speedleds), None: dark.
    def playbackSpeed(self):
        speed = self.channeldict["speed"].getValue()
        if self.speed_leds == "off" or "speed" in self.pages:
            return None
        if self.speed_leds == "playback":
            path, lo, hi, curve = self.bindings["speed"][0]
            return encoderpages.scale(speed, lo, hi, curve)
        return speed * 8.0 - 4.0

    # A bound control: each of its osc: paths, scaled; only what changed
    # unless full.
    def sendBound(self, name, value, full=False):
        sent = self.osc_sent
        for path, lo, hi, curve in self.bindings.get(name, []):
            out = encoderpages.scale(value, lo, hi, curve)
            if full or sent.get(path) != out:
                self.routePath(path, out)
                sent[path] = out

    # Every value of a route goes through here: never to a reserved path.
    def routePath(self, path, value):
        if path not in self.reserved:
            self.sendPath(path, value)

    # The bound controls of these channels (a raw encoder is the engine's
    # own), then the pages; only what changed.
    def sendControls(self, channels):
        for chn in channels:
            if chn.source != "rawencoder" and self.sendsControl(chn.name):
                self.sendBound(chn.name, chn.getValue())
        self.sendPages()

    # All channels and alt channels, updated and sent: secondary controls,
    # and once when the engine is ready.
    def sendAll(self):
        channels = self.channels + self.altchannels
        for chn in channels:
            if chn.source != "rawencoder":
                chn.update()
        self.sendControls(channels)

    # nebulae.py starts the handler once the engine listens: everything goes
    # on the first pass, then only changes.
    def updateAll(self):
        self.countUpdateAll()
        self.shiftReg.update()
        self.handleSourceHold()

        if self.control_mode == "secondary controls":
            self.sendAll()
            self.setInputLevel(self.altchanneldict["speed_alt"].getValue())
        elif self.control_mode == "instr selector":
            self.updateInstrSelector()
        else:
            self.updateCvAssign()
            self.updateHolds()
            for chn in self.channels:
                if chn.source == "rawencoder":
                    continue  # the engine reads it itself
                if chn.name != "sourcegate":
                    chn.setIgnoreHID(self.buttonBlocked(chn.name))
                chn.update()
            self.sendControls(self.channels)

    def setPages(self, config, pages_path):
        self.savePages()  # the previous instrument's
        entries, errors = config.encoderPages()
        for error in errors:
            self.classlog.error("nebconfig: %s", error)
        targets = config.cvTargets()
        self.pages = {}
        for name, pages in entries.items():
            if config.encoderType(name) == "pages":
                self.pages[name] = encoderpages.EncoderPages(
                    name, [encoderpages.Page(*p) for p in pages], targets.get(name))
        holds, errors = config.holdPages()
        for error in errors:
            self.classlog.error("nebconfig: %s", error)
        self.holds = {}
        for layer, encoders in holds.items():
            colour = encoderpages.HOLD2_COLOUR if "+" in layer else encoderpages.HOLD_COLOUR
            self.holds[layer] = {
                name: encoderpages.EncoderPages(name, [encoderpages.Page(*p) for p in pages], None, hold=colour)
                for name, pages in encoders.items()}
        self.hold_since = {}
        self.hold_active = None
        self.hold_used = False
        self.hold_blocked = set()
        self.pageState = encoderpages.PageState(pages_path)
        self.pageState.load(self.allPages())
        self.page_sent = {}
        self.cv_assign = False

    # Saved and sent: the encoder pages, and the hold layers as "<layer>:<encoder>".
    def allPages(self):
        out = dict(self.pages)
        for layer, encoders in self.holds.items():
            for name, pages in encoders.items():
                out["%s:%s" % (layer, name)] = pages
        return out

    # The buttons that start a layer ("record" of "record+file" too).
    def holdFirstButtons(self):
        return set(layer.split("+")[0] for layer in self.holds)

    def holdButtons(self):
        return set(b for layer in self.holds for b in layer.split("+"))

    # A second button's own press is held back; its gate still works.
    def buttonBlocked(self, name):
        return name in self.hold_blocked

    def saveInstrument(self):
        super(EncoderControlHandler, self).saveInstrument()
        self.savePages()
        # Nebulae saves what it sends; this is for the engine's own values.
        self.sendPath(self.enginePrefix() + "/save", 1)

    def savePages(self):
        if self.pageState is not None and self.pageState.dirty_time is not None:
            self.pageState.save(self.allPages())

    # What the encoder turns now: the held button's layer, else its pages.
    def encoderPages(self, encoder):
        if self.hold_active is not None:
            layer = self.holds.get(self.hold_active, {}).get(encoder)
            if layer is not None:
                return layer
        return self.pages.get(encoder)

    def pageStep(self, encoder, steps):
        self.touchedPages(encoder).step(steps)
        self.pageState.changed(self.now)

    def pageJump(self, encoder, steps):
        self.touchedPages(encoder).move(encoderpages.PAGE_JUMP * steps)
        self.pageState.changed(self.now)

    def nextPage(self, encoder):
        self.touchedPages(encoder).nextPage()

    def touchedPages(self, encoder):
        pages = self.encoderPages(encoder)
        if pages.hold:
            self.hold_used = True
        return pages

    def setCvOn(self, encoder, on):
        self.pages[encoder].setCandidate(on)

    def cvAssignActive(self):
        return self.cv_assign

    # The buttons get 0 once so a gate on them closes; their release is no press.
    def updateCvAssign(self):
        held_next = self.shiftReg.state(libSR.PIN_NEXT)
        held_reset = self.shiftReg.state(libSR.PIN_RESET)
        if held_next and held_reset and not self.cv_assign and self.pages:
            self.cv_assign = True
            self.hold_active = None
            for pages in self.pages.values():
                pages.startChoosing()
            for name in CV_ASSIGN_BUTTONS:
                self.channeldict[name].setIgnoreNextButton()
                self.sendControl(name, 0)
        elif self.cv_assign and not held_next and not held_reset:
            self.cv_assign = False
            changed = False
            for pages in self.pages.values():
                changed = pages.commitCandidate() or changed
            if changed:
                self.pageState.changed(self.now)
                self.classlog.info("CV targets: %s", ", ".join(
                    "%s -> %s" % (e, p.cv_target or "none") for e, p in self.pages.items()))

    # While the button is down the encoders show and change its layer. Its
    # release is a press only when short (HOLD_MS) and no encoder was used.
    # A second button pressed during the hold (a "record+file" layer) switches
    # to that layer until it is released; its own press is dropped, its gate
    # still works. Releasing the first button ends both.
    # Runs before the channels read the buttons, so those presses are dropped.
    # Not while choosing CV targets (file + reset).
    def updateHolds(self):
        first = self.holdFirstButtons()
        for button in self.holdButtons():
            if self.shiftReg.state(HOLD_PINS[button]):
                if button in self.hold_since:
                    continue
                self.hold_since[button] = self.now
                if self.cv_assign:
                    continue
                if self.hold_active is None:
                    if button in first:
                        self.hold_active = button
                        self.hold_used = False
                elif "+" not in self.hold_active:
                    layer = self.hold_active + "+" + button
                    if layer in self.holds:
                        self.hold_active = layer
                        self.hold_used = True
                        self.hold_blocked.add(button)
                continue
            since = self.hold_since.pop(button, None)
            if button in self.hold_blocked:
                self.hold_blocked.discard(button)
                self.channeldict[button].setIgnoreNextButton()
                if self.hold_active is not None and self.hold_active.endswith("+" + button):
                    self.logHold(self.hold_active)
                    self.hold_active = self.hold_active.split("+")[0]
            elif self.hold_active is not None and self.hold_active.split("+")[0] == button:
                self.logHold(self.hold_active)
                self.hold_active = None
                held = since is None or self.now - since >= encoderpages.HOLD_MS
                if self.hold_used or held:
                    self.channeldict[button].setIgnoreNextButton()

    def logHold(self, layer):
        self.classlog.info("hold %s: %s", layer, ", ".join(
            "%s %s" % (e, p.page().name) for e, p in self.holds.get(layer, {}).items()))

    def sendsControl(self, name):
        if name in self.pages:
            return False
        return not (self.cv_assign and name in CV_ASSIGN_BUTTONS)

    # hybrid = encoder + CV
    def encoderCV(self, encoder):
        chn = self.channeldict[encoder]
        return chn.getValue() - chn.getStaticVal()

    def sendPages(self, full=False):
        sent = self.page_sent
        for key, pages in self.allPages().items():
            cv = 0.0 if pages.hold else self.encoderCV(key)
            for path, out in pages.outputs(cv):
                if full or sent.get(path) != out:
                    self.routePath(path, out)
                    sent[path] = out
        if self.pageState is not None:
            self.pageState.saveIfDue(self.now, self.allPages())

    def sendControl(self, name, value):
        self.sendBound(name, value, full=True)

    # How a value reaches the bank's engine.
    def sendPath(self, path, value):
        nebio.osc_send(path, value)

    def openEngine(self):
        nebio.osc_open(self.oscPort)

    def closeEngine(self):
        nebio.osc_close()

    # Nebulae's own messages to the engine are "<prefix>/save", ...: a
    # program's name (nebconfig.oscPrefix); SC and Pd have their own.
    def enginePrefix(self):
        return nebconfig.oscPrefix(self.currentInstr)

    def reservedPaths(self):
        return nebconfig.reservedPaths(self.enginePrefix())

    def closeSockets(self):
        self.setRawActive(False)
        self.saveInstrument()
        super(EncoderControlHandler, self).closeSockets()
        self.closeEngine()

    def rawChannels(self):
        return [chn for chn in self.channels if chn.source == "rawencoder"]

    def isRaw(self, name):
        chn = self.channeldict.get(name)
        return chn is not None and chn.source == "rawencoder"

    # Also routes the clicks of both encoders (raw or hybrid) to the engine.
    def setRawActive(self, state):
        for chn in self.rawChannels():
            chn.input.setActive(state)
        for name in ENCODERS:
            nebio.encoder_set_click(name, state)

    # Once the engine listens. Its LED colours come on nebio's port 3011.
    def startRawEncoders(self):
        self.rawReady = True
        self.page_sent = {}
        self.osc_sent = {}
        nebio.engine_start_listener()
        if self.control_mode == self.ENGINE_MODE:
            self.setRawActive(True)

    def enterEngineMode(self, mode):
        super(EncoderControlHandler, self).enterEngineMode(mode)
        self.altchanneldict["source_alt"].setValue(0)
        if self.rawReady:
            self.setRawActive(True)

    def enterNormalMode(self):
        self.openEngine()
        self.enterEngineMode(self.ENGINE_MODE)

    def enterSecondaryMode(self):
        self.setRawActive(False)
        super(EncoderControlHandler, self).enterSecondaryMode()

    def enterInstrSelMode(self):
        self.setRawActive(False)
        if self.refused:
            nebio.led_animation_stop()  # the refused instrument's red pulse hides the selector
        super(EncoderControlHandler, self).enterInstrSelMode()

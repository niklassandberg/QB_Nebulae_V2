import time

import control
import nebconfig
import nebio
import scsender
from controlhandlerEncoders import EncoderControlHandler, ENCODERS

class SCControlHandler(EncoderControlHandler):

    def __init__(self, *args, **kwargs):
        super(SCControlHandler, self).__init__(*args, **kwargs)
        self.scSock = scsender.ScSend()
        self.rawReady = False
        self.scsynth_buses = {}  # name -> control bus of its "/scsynth/<name>" lines
        self.sc_routes = ""      # for sclang, with /sclang/loadScFile
        self.refused = []        # SCLANG_RESERVED names the patch routes to: not loaded
        for name in ENCODERS:
            self.encoders[name]["rawencoder"] = control.ControlChannel(None, name, 0, "rawencoder")

    def closeSockets(self):
        self.setRawActive(False)
        self.saveInstrument()
        super(SCControlHandler, self).closeSockets()
        if self.scSock.is_connected():
            self.scSock.close()

    # sclang writes the patch's own values (<patch>.state) 1 s after a change:
    # /sclang/save writes them now.
    def saveInstrument(self):
        super(SCControlHandler, self).saveInstrument()
        if self.scSock.is_connected():
            self.scSock.sendSclang("save", 1)

    # A control with osc: lines goes there, scaled; one without as /neb/<name>.
    def sendControl(self, name, value):
        if name in self.bindings:
            self.sendBound(name, value, full=True)
        else:
            self.scSock.send(name, value)

    def sendChannel(self, name, value):
        if name in self.bindings:
            self.sendBound(name, value)
        else:
            self.scSock.send(name, value)

    # /scsynth/<name>: straight onto its control bus; anything else (also
    # /sclang/<name>) to sclang, never to one of Nebulae's own messages.
    def sendPath(self, path, value):
        if path in nebconfig.SCLANG_RESERVED_PATHS:
            return
        if path.startswith(nebconfig.SCSYNTH_PREFIX):
            bus = self.scsynth_buses.get(path[len(nebconfig.SCSYNTH_PREFIX):])
            if bus is not None:
                nebio.scsynth_set(bus, value)
        else:
            nebio.sc_send_path_float(path, value)

    def rawChannels(self):
        return [chn for chn in self.channels if chn.source == "rawencoder"]

    def setConfig(self, config, pages_path):
        self.setRawActive(False)
        self.rawReady = False
        nebio.led_clear_sc()  # the old patch's LED colours
        bindings, errors = config.oscBindings()
        for error in errors:
            self.classlog.error("nebconfig: %s", error)
        self.setBindings(bindings)
        self.scsynth_buses = config.scsynthBuses()
        self.sc_routes = config.scRoutes()
        self.refused = config.reservedRoutes()
        super(SCControlHandler, self).setConfig(config, pages_path)
        self.setSpeedLeds(config)

    def isRaw(self, name):
        chn = self.channeldict.get(name)
        return chn is not None and chn.source == "rawencoder"

    # Also routes the clicks of both encoders (raw or hybrid) to sclang.
    def setRawActive(self, state):
        for chn in self.rawChannels():
            chn.input.setActive(state)
        for name in ENCODERS:
            nebio.encoder_set_click(name, state)

    def startRawEncoders(self):
        self.rawReady = True
        self.page_sent = {}  # the patch's NebPage buses exist now
        self.osc_sent = {}
        if self.control_mode == "supercollider":
            self.setRawActive(True)

    def enterSuperColliderMode(self): ##added supercollider mode, very similar to the PD mode
        self.prev_control_mode = self.control_mode
        for chn in self.channels: #mutes csound
            chn.muteCSound(True)
        if self.control_mode == "secondary controls":
            self.resistSecondarySettings()
        self.control_mode = "supercollider"
        self.saveInstrument()
        self.altchanneldict["source_alt"].setValue(0)
        #TODO: HERE ADD ALL SUPERCOLLIDER INITS!!!
        if not self.scSock.is_connected():
            self.classlog.info("def enterSuperColliderMode: Connecting to SC Socket")
            self.scSock.connectSender()
        for chn in self.channels:
            self.classlog.info("def enterSuperColliderMode: initializin %s value %s", chn.name, str(chn.getValue()))
        if self.rawReady:
            self.setRawActive(True)

    def enterNormalMode(self):
        self.enterSuperColliderMode()

    def enterSecondaryMode(self):
        if not self.scSock.is_connected() and self.control_mode == "supercollider" :
            self.classlog.info("def enterSecondaryMode: Connecting to SC Socket")
            #TODO: why call this???!!
            self.scSock.connectSender()
        self.setRawActive(False)
        super(SCControlHandler, self).enterSecondaryMode()

    def enterInstrSelMode(self):
        self.setRawActive(False)
        if self.refused:
            nebio.led_animation_stop()  # the refused patch's red pulse hides the selector
        super(SCControlHandler, self).enterInstrSelMode()

    def updateAll(self):
        self.countUpdateAll()
        self.shiftReg.update()
        self.handleSourceHold()

        if self.control_mode == "secondary controls":
            self.sendScOscMessages() # all channels and alt channels
            self.setInputLevel(self.altchanneldict["speed_alt"].getValue())
        elif self.control_mode == "instr selector":
            self.updateInstrSelector()
        else: # supercollider
            self.updateCvAssign()
            self.updateHolds()
            for chn in self.channels: #for each of the adc channels
                if chn.source == "rawencoder":
                    continue # nebio and sclang handle it
                if chn.name != "sourcegate":
                    chn.setIgnoreHID(self.buttonBlocked(chn.name))
                chn.update() #update all control values
                if self.sendsControl(chn.name):
                    self.sendChannel(chn.name, chn.getValue())
            self.sendPages()

    # specific supercollider things




    def startScOscServer(self):
        self.classlog.info("startScOscServer")
        self.scSock.connectSender()
        self.scSock.addResiver('/sc/up', None)
        self.scSock.addResiver('/neb/ready', None)
        #TODO: add other listener
        self.scSock.startListener()

    def synthIsUpStatus(self):
        try:
            retries = 0
            self.classlog.info("Waiting for synth handshake...")
            while not self.scSock.waitSynthIsUp(timeout=0.5):
                self.classlog.info("synth is not up yet, pinging SC...")
                self.scSock.pingLoaded()
                retries += 1
                if retries > 50:
                    self.classlog.error("Synth did not respond after 50 pings, giving up!")
                    return
            self.classlog.info("Synth is up!")
        except Exception as e:
            self.classlog.error("Error in synthIsUpStatus(): %s", e)

    # A loadScFile sent before sclang listens is lost: the bank stays silent.
    def waitForSclangPort(self, timeout=30.0):
        self.classlog.info("wait until sclang lisen on port %d", scsender.ScSend.rPort)
        port = ":%04X" % scsender.ScSend.rPort
        start = time.time()
        while time.time() - start < timeout:
            for table in ("/proc/net/udp", "/proc/net/udp6"):
                try:
                    with open(table) as f:
                        next(f)  # header
                        if any(line.split()[1].endswith(port) for line in f):
                            return True
                except (OSError, IndexError, StopIteration):
                    pass
            time.sleep(0.1)
        self.classlog.warning("sclang does not listen on %d after %.0f s, loading anyway",
                              scsender.ScSend.rPort, timeout)
        return False

    # A patch that routes to a reserved name is not loaded: sclang frees the
    # old one, so the bank stays silent.
    def loadScSynth(self, patch):
        self.scSock.setSynthIsDown()
        self.waitForSclangPort()
        if self.refused:
            self.classlog.error("%s not loaded: its nebconfig block routes to %s, reserved for Nebulae",
                                patch, ", ".join(nebconfig.SCLANG_PREFIX + n for n in self.refused))
            self.scSock.sendSclang("free")
            return
        nebio.sc_load(patch, self.sc_routes)
        self.synthIsUpStatus()

    def closeScSynthProcess(self):
        try:
            self.scSock.sendSclang("quit")
        except Exception as e:
            self.classlog.error("Error in closeScSynthProcess(): %s", e)

    def sendScOscMessages(self):
        for chn in self.channels: #for each of the adc channels
            if chn.source == "rawencoder":
                continue # nebio and sclang handle it
            chn.update()
            if self.sendsControl(chn.name):
                self.sendChannel(chn.name, chn.getValue())
        for chn in self.altchannels:
            chn.update()
            self.sendChannel(chn.name, chn.getValue())
        self.sendPages()


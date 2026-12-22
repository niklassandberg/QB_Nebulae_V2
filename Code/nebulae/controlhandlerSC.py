import time

import nebconfig
import nebio
from controlhandlerEncoders import EncoderControlHandler

# The engine is sclang, which loads the patches (/sclang/loadScFile) and
# answers /neb/sc/up; /scsynth/ routes go straight onto scsynth's control buses.
class SCControlHandler(EncoderControlHandler):

    ENGINE_MODE = "supercollider"
    ENGINE_TARGET = "sclang"

    def __init__(self, *args, **kwargs):
        super(SCControlHandler, self).__init__(*args, **kwargs)
        self.scsynth_buses = {}  # name -> control bus of its "/scsynth/<name>" lines
        # name -> bus of a control without an osc: line, also sent to sclang.
        self.default_buses = {}
        self.sc_routes = ""      # for sclang, with /sclang/loadScFile

    def closeSockets(self):
        self.closeScSynthProcess()
        super(SCControlHandler, self).closeSockets()
        nebio.sc_close()

    # /scsynth/<name>: straight onto its control bus; anything else (also
    # /sclang/<name>) to sclang, a control without an osc: line onto its bus too.
    def sendPath(self, path, value):
        if path.startswith(nebconfig.SCSYNTH_PREFIX):
            bus = self.scsynth_buses.get(path[len(nebconfig.SCSYNTH_PREFIX):])
            if bus is not None:
                nebio.scsynth_set(bus, value)
        else:
            nebio.sc_send_path_float(path, value)
            bus = self.default_buses.get(path[1:])
            if bus is not None:
                nebio.scsynth_set(bus, value)

    def enginePrefix(self):
        return "/sclang"

    def reservedPaths(self):
        return nebconfig.SCLANG_RESERVED_PATHS

    def setConfig(self, config, pages_path):
        super(SCControlHandler, self).setConfig(config, pages_path)
        self.scsynth_buses = config.scsynthBuses(self.default_names)
        self.sc_routes = config.scRoutes(self.default_names)
        self.default_buses = dict((name, self.scsynth_buses[name]) for name in self.default_names
                                  if name in self.scsynth_buses)

    def enterNormalMode(self):
        #TODO: HERE ADD ALL SUPERCOLLIDER INITS!!!
        nebio.sc_open()
        super(SCControlHandler, self).enterNormalMode()

    def synthIsUpStatus(self):
        try:
            retries = 0
            self.classlog.info("Waiting for synth handshake...")
            while not nebio.sc_wait_synth_up(0.5):
                self.classlog.info("synth is not up yet, pinging SC...")
                if nebio.sc_is_open():
                    nebio.sc_send("hasbeenloaded")
                retries += 1
                if retries > 50:
                    self.classlog.error("Synth did not respond after 50 pings, giving up!")
                    return
            self.classlog.info("Synth is up!")
        except Exception as e:
            self.classlog.error("Error in synthIsUpStatus(): %s", e)

    # A loadScFile sent before sclang listens is lost: the bank stays silent.
    def waitForSclangPort(self, timeout=30.0):
        self.classlog.info("wait until sclang lisen on port %d", nebconfig.SCLANG_PORT)
        port = ":%04X" % nebconfig.SCLANG_PORT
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
                              nebconfig.SCLANG_PORT, timeout)
        return False

    # A refused patch is not loaded: sclang frees the old one, so the bank
    # stays silent.
    def loadScSynth(self, patch):
        nebio.sc_open()
        #TODO: add other listener
        nebio.engine_start_listener()
        nebio.sc_set_synth_down()
        self.waitForSclangPort()
        if self.refused:
            nebio.sc_send("free")
            return
        nebio.sc_load(patch, self.sc_routes)
        self.synthIsUpStatus()

    def closeScSynthProcess(self):
        try:
            nebio.sc_send("quit")
        except Exception as e:
            self.classlog.error("Error in closeScSynthProcess(): %s", e)

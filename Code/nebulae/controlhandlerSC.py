import time

import nebconfig
import nebio
import scsender
from controlhandlerEncoders import EncoderControlHandler

# The engine is sclang, which loads the patches (/sclang/loadScFile) and
# answers /neb/sc/up; /scsynth/ routes go straight onto scsynth's control buses.
class SCControlHandler(EncoderControlHandler):

    ENGINE_MODE = "supercollider"
    ENGINE_TARGET = "sclang"

    def __init__(self, *args, **kwargs):
        super(SCControlHandler, self).__init__(*args, **kwargs)
        self.scSock = scsender.ScSend()
        self.scsynth_buses = {}  # name -> control bus of its "/scsynth/<name>" lines
        self.sc_routes = ""      # for sclang, with /sclang/loadScFile

    def closeSockets(self):
        self.closeScSynthProcess()
        super(SCControlHandler, self).closeSockets()
        if self.scSock.is_connected():
            self.scSock.close()

    # /scsynth/<name>: straight onto its control bus; anything else (also
    # /sclang/<name>) to sclang.
    def sendPath(self, path, value):
        if path.startswith(nebconfig.SCSYNTH_PREFIX):
            bus = self.scsynth_buses.get(path[len(nebconfig.SCSYNTH_PREFIX):])
            if bus is not None:
                nebio.scsynth_set(bus, value)
        else:
            nebio.sc_send_path_float(path, value)

    def enginePrefix(self):
        return "/sclang"

    def reservedPaths(self):
        return nebconfig.SCLANG_RESERVED_PATHS

    def setConfig(self, config, pages_path):
        self.scsynth_buses = config.scsynthBuses()
        self.sc_routes = config.scRoutes()
        super(SCControlHandler, self).setConfig(config, pages_path)

    def enterNormalMode(self):
        #TODO: HERE ADD ALL SUPERCOLLIDER INITS!!!
        if not self.scSock.is_connected():
            self.classlog.info("Connecting to SC Socket")
            self.scSock.connectSender()
        super(SCControlHandler, self).enterNormalMode()

    def startScOscServer(self):
        self.classlog.info("startScOscServer")
        self.scSock.connectSender()
        self.scSock.addResiver('/neb/sc/up', None)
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
        self.scSock.setSynthIsDown()
        self.waitForSclangPort()
        if self.refused:
            self.scSock.sendSclang("free")
            return
        nebio.sc_load(patch, self.sc_routes)
        self.synthIsUpStatus()

    def closeScSynthProcess(self):
        try:
            self.scSock.sendSclang("quit")
        except Exception as e:
            self.classlog.error("Error in closeScSynthProcess(): %s", e)

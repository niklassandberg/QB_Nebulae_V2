import nebio
from controlhandlerEncoders import EncoderControlHandler

# Programs bank: controls go to the program as OSC, by the .prog's osc: lines.
class ProgControlHandler(EncoderControlHandler):

    def __init__(self, *args, **kwargs):
        self.oscPort = kwargs.pop("oscPort")
        bindings = kwargs.pop("bindings")
        super(ProgControlHandler, self).__init__(*args, **kwargs)
        self.setBindings(bindings)

    def setConfig(self, config, pages_path):
        super(ProgControlHandler, self).setConfig(config, pages_path)
        self.setSpeedLeds(config)

    def closeSockets(self):
        self.saveInstrument()
        super(ProgControlHandler, self).closeSockets()
        nebio.osc_close()

    # Nebulae saves what it sends; /neb/save is for a program's own values.
    def saveInstrument(self):
        super(ProgControlHandler, self).saveInstrument()
        nebio.osc_send("/neb/save", 1)

    def sendControl(self, name, value):
        self.sendBound(name, value, full=True)

    def sendPath(self, path, value):
        nebio.osc_send(path, value)

    def enterProgramsMode(self):
        self.prev_control_mode = self.control_mode
        if self.modeChangeControl is not None:
            self.channeldict[self.modeChangeControl].setIgnoreNextButton()
        if self.control_mode == "secondary controls":
            self.resistSecondarySettings()
        for chn in self.channels:
            chn.muteCSound(True)
        nebio.osc_open(self.oscPort)
        self.control_mode = "programs"
        self.saveInstrument()

    def enterNormalMode(self):
        self.enterProgramsMode()

    # nebulae.py starts the handler once the program listens: everything goes
    # on the first pass, then only changes.
    def sendProgMessages(self, channels):
        for chn in channels:
            if self.sendsControl(chn.name):
                self.sendBound(chn.name, chn.getValue())
        self.sendPages()

    def updateAll(self):
        self.countUpdateAll()
        self.shiftReg.update()
        self.handleSourceHold()

        if self.control_mode == "secondary controls":
            for chn in self.channels + self.altchannels:
                chn.update()
            self.sendProgMessages(self.channels + self.altchannels)
            self.setInputLevel(self.altchanneldict["speed_alt"].getValue())
        elif self.control_mode == "instr selector":
            self.updateInstrSelector()
        else: # programs
            self.updateCvAssign()
            self.updateHolds()
            for chn in self.channels:
                if chn.name != "sourcegate":
                    chn.setIgnoreHID(self.buttonBlocked(chn.name))
                chn.update()
            self.sendProgMessages(self.channels)

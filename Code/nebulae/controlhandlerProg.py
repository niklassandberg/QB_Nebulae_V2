import nebconfig
import nebio
from controlhandlerEncoders import EncoderControlHandler

# Programs bank: every route of the .prog goes to the program as OSC.
class ProgControlHandler(EncoderControlHandler):

    RESERVED_PATHS = nebconfig.PROG_RESERVED_PATHS

    def __init__(self, *args, **kwargs):
        self.oscPort = kwargs.pop("oscPort")
        super(ProgControlHandler, self).__init__(*args, **kwargs)

    def closeSockets(self):
        self.saveInstrument()
        super(ProgControlHandler, self).closeSockets()
        nebio.osc_close()

    # Nebulae saves what it sends; /neb/save is for a program's own values.
    def saveInstrument(self):
        super(ProgControlHandler, self).saveInstrument()
        nebio.osc_send("/neb/save", 1)

    def sendPath(self, path, value):
        nebio.osc_send(path, value)

    def enterProgramsMode(self):
        nebio.osc_open(self.oscPort)
        self.enterEngineMode("programs")

    def enterNormalMode(self):
        self.enterProgramsMode()

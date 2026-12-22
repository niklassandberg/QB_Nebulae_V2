import nebio
from controlhandlerEncoders import EncoderControlHandler

# Programs bank: every route of the .prog goes to the program as OSC on its
# port. Base of the Pd bank too, whose engine is OSC on a port as well.
class ProgControlHandler(EncoderControlHandler):

    ENGINE_MODE = "programs"
    ENGINE_TARGET = "osc"

    def __init__(self, *args, **kwargs):
        self.oscPort = kwargs.pop("oscPort")
        super(ProgControlHandler, self).__init__(*args, **kwargs)

    def closeSockets(self):
        super(ProgControlHandler, self).closeSockets()
        nebio.osc_close()

    def sendPath(self, path, value):
        nebio.osc_send(path, value)

    def enterNormalMode(self):
        nebio.osc_open(self.oscPort)
        super(ProgControlHandler, self).enterNormalMode()

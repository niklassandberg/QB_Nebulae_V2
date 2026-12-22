from controlhandlerEncoders import EncoderControlHandler

# Puredata bank: OSC on its port, like a program; Pd is the engine, as sclang.
class PDControlHandler(EncoderControlHandler):

    ENGINE_MODE = "puredata"

    def enginePrefix(self):
        return "/pd"

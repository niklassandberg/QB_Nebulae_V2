from controlhandlerEncoders import EncoderControlHandler

# Programs bank: every route of the .prog goes to the program as OSC on its
# port.
class ProgControlHandler(EncoderControlHandler):

    ENGINE_MODE = "programs"

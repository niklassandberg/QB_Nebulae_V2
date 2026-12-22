from controlhandlerProg import ProgControlHandler

class PDControlHandler(ProgControlHandler):

    ENGINE_MODE = "puredata"

    def enginePrefix(self):
        return "/pd"

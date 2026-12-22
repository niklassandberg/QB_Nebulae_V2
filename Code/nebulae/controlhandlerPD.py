from controlhandlerProg import ProgControlHandler

# Pd listens for OSC here unless its block has an oscport entry:
# [netreceive -u -b 3000] -> [oscparse] -> [list trim] (pdconvert.py converts
# the old TCP patches).
PD_PORT = 3000

# Puredata bank: OSC on a port as the programs bank; the same nebconfig block
# (as comment boxes, nebconfig.py).
class PDControlHandler(ProgControlHandler):

    ENGINE_MODE = "puredata"

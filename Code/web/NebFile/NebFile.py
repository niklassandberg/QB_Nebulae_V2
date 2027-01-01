import os.path
import os

import cherrypy
import time
import glob
import json
import urllib
import socket
import subprocess
import threading
from cherrypy.lib import static
import sys

current_dir = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, current_dir)
import file_operations
import configsettings
import livemode
import sysmonitor

def get_immediate_subdirectories(dir) :
    return [name for name in os.listdir(dir)
            if os.path.isdir(os.path.join(dir, name))]

config = { '/':
        {
 		'tools.staticdir.on': True,
		'tools.staticdir.dir': current_dir + '/static/',
		'tools.staticdir.index': 'index.html',
		'tools.encode.on': True,
		'tools.encode.encoding': 'utf-8',
        }
}
#base = '/'
#name = 'File Manager'

class Root():

    def tester(self, name):
        return b"TESTdf"
        print ("cool")
    tester.exposed = True

    def media(self, fpath, cb):
        cherrypy.response.headers['Cache-Control'] = "no-cache, no-store, must-revalidate"
        cherrypy.response.headers['Pragma'] = "no-cache"
        cherrypy.response.headers['Expires'] = "0"
        src = file_operations.BASE_DIR + fpath
        return static.serve_file(src)
    media.exposed = True

    def download(self, fpath, cb):
        src = file_operations.BASE_DIR + fpath
        dl = open(src, 'rb').read()
        fname = os.path.basename(fpath)
        cherrypy.response.headers['content-type']        = 'application/octet-stream'
        cherrypy.response.headers['content-disposition'] = 'attachment; filename={}'.format(fname)
        return dl
    download.exposed = True

    def upload(self, dst, **fdata):
        upload = fdata['files[]']
        folder = dst
        filename = upload.filename
        size = 0
        filepath = file_operations.BASE_DIR + folder + '/' + filename 
        filepath = file_operations.check_and_inc_name(filepath)
        with open(filepath, 'wb') as newfile:
            while True:
                data = upload.file.read(8192)
                if not data:
                    break
                size += len(data)
                newfile.write(data)
        print ("saved file, size: " + str(size))
        # check if it was a zip, unzip and delete orig if so
        p, ext = os.path.splitext(filepath)
        #if ext == ".zip" :
            #print ("that was a zip, gonna unzip")
            #zip_path = filepath
            #zip_parent_folder =os.path.dirname(zip_path)
            #os.system("unzip -o \""+zip_path+"\" -d \""+zip_parent_folder+"\" -x '__MACOSX/*'")
            #os.remove(zip_path)
        
        cherrypy.response.headers['Content-Type'] = "application/json"
        return ('{"files":[{"name":"x","size":'+str(size)+',"url":"na","thumbnailUrl":"na","deleteUrl":"na","deleteType":"DELETE"}]}').encode('utf-8')
        
    upload.exposed = True
  
    def fmdata(self, **data):
        
        ret = ''
        if 'operation' in data :
            cherrypy.response.headers['Content-Type'] = "application/json"
            result = None
            if data['operation'] == 'set_base_dir' :
                result = file_operations.set_base_dir(data['path'])
            if data['operation'] == 'get_node' :
                result = file_operations.get_node(data['path'])
            if data['operation'] == 'create_node' :
                result = file_operations.create(data['path'], data['name'])
            if data['operation'] == 'rename_node' :
                result = file_operations.rename(data['path'], data['name'])
            if data['operation'] == 'delete_node' :
                result = file_operations.delete(data['path'])
            if data['operation'] == 'move_node' :
                result = file_operations.move(data['src'], data['dst'])
            if data['operation'] == 'copy_node' :
                result = file_operations.copy(data['src'], data['dst'])
            if data['operation'] == 'unzip_node' :
                result = file_operations.unzip(data['path'])
            if data['operation'] == 'download_node' :
                result = file_operations.download(data['path'])
            if data['operation'] == 'zip_node' :
                result = file_operations.zip(data['path'])
            if data['operation'] == 'mount_usb' :
                result = file_operations.mountUSB()
            if data['operation'] == 'unmount_usb' :
                result = file_operations.unmountUSB()
            if result is not None:
                return result.encode('utf-8') if isinstance(result, str) else result
              
        else :
            cherrypy.response.headers['Content-Type'] = "application/json"
            return b"no operation specified"

    fmdata.exposed = True

    def config(self):
        return static.serve_file(current_dir + '/static/config.html')
    config.exposed = True

    # pending: Nebulae has not taken the last saved change yet.
    def config_values(self):
        s = configsettings.ConfigSettings()
        values = {
            'wifi': 'on' if s.wifiOn else 'off',
            'web_server': 'on' if s.webServer else 'off',
            'power_regulator': s.powerRegulator,
            'no_pwm': 'on' if s.noPwm else 'off',
            'led_stagger': 'on' if s.ledStagger else 'off',
            'services_quiet': 'on' if s.servicesQuiet else 'off',
            'led_dim': s.ledDim,
            'nebio_scan_hz': s.nebioScanHz,
            'nebio_digital_hz': s.nebioDigitalHz,
            'nebio_adc_hz': s.nebioAdcHz,
            'nebio_fast_gpio': 'on' if s.nebioFastGpio else 'off',
            'gate_interrupts': 'on' if s.gateInterrupts else 'off',
            'buffer_16bit': 'on' if s.buffer16Bit else 'off',
            'run_as_jack': 'on' if s.runAsJack else 'off',
            'button_combo': s.buttonCombo,
            'selector_combo': s.selectorCombo,
            'buttons': configsettings.BUTTONS,
            'gate_holdoff_ms': s.gateHoldoffMs,
            'gate_holdoff_default': configsettings.GATE_HOLDOFF_DEFAULT_MS,
            'gate_holdoff_max': configsettings.GATE_HOLDOFF_MAX_MS,
            'pending': os.path.exists(configsettings.REQUEST_FILE),
            'nebio_defaults': configsettings.NEBIO_DEFAULTS,
            'effects': configsettings.SETTING_EFFECTS,
            'scan_hz_range': [configsettings.SCAN_HZ_MIN, configsettings.SCAN_HZ_MAX],
            'live_choices': {'live_period': livemode.PERIODS, 'live_periods': livemode.NPERIODS,
                             'live_rate': livemode.RATES, 'live_kernel': livemode.KERNELS,
                             'live_priority': [livemode.PRIORITY_MIN, livemode.PRIORITY_MAX],
                             'live_timeout': [livemode.TIMEOUT_MIN, livemode.TIMEOUT_MAX],
                             'live_fade': [livemode.FADE_MIN, livemode.FADE_MAX]},
            'live_kernel_missing': {k: livemode.kernelMissing(k) for k in livemode.KERNELS},
        }
        values.update(s.live)
        cherrypy.response.headers['Content-Type'] = "application/json"
        cherrypy.response.headers['Cache-Control'] = "no-cache, no-store, must-revalidate"
        return json.dumps(values).encode('utf-8')
    config_values.exposed = True

    # The config page's system monitor: read when asked, nothing runs in between.
    def config_status(self):
        cherrypy.response.headers['Content-Type'] = "application/json"
        cherrypy.response.headers['Cache-Control'] = "no-cache, no-store, must-revalidate"
        return json.dumps(sysmonitor.MONITOR.sample()).encode('utf-8')
    config_status.exposed = True

    def config_save(self, **data):
        cherrypy.response.headers['Content-Type'] = "application/json"
        if cherrypy.request.method != 'POST':
            cherrypy.response.status = 405
            return b'{"ok": false}'
        request = configsettings.writeRequest(data)
        if request.get('restart') == 'nebulae':
            threading.Thread(target=restart_if_jammed, daemon=True).start()
        return json.dumps({'ok': True, 'saved': sorted(request)}).encode('utf-8')
    config_save.exposed = True

    # started: changes with every start of Nebulae (a restart can take under
    # a second). forced: Nebulae did not take the restart itself, nothing was saved.
    def config_restart_status(self):
        cherrypy.response.headers['Content-Type'] = "application/json"
        cherrypy.response.headers['Cache-Control'] = "no-cache, no-store, must-revalidate"
        out = subprocess.run(['systemctl', 'show', 'nebulae.service', '-p', 'ActiveState',
                              '-p', 'ActiveEnterTimestampMonotonic'],
                             stdout=subprocess.PIPE, text=True).stdout
        props = dict(line.split('=', 1) for line in out.splitlines() if '=' in line)
        return json.dumps({'nebulae': props.get('ActiveState', ''),
                           'started': props.get('ActiveEnterTimestampMonotonic', ''),
                           'forced': restart_forced[0]}).encode('utf-8')
    config_restart_status.exposed = True


RESTART_WAIT_S = 5
restart_forced = [False]


# A jammed instrument can stop Nebulae's main loop, which then never takes
# the request: restart it from here, without saving.
def restart_if_jammed():
    restart_forced[0] = False
    time.sleep(RESTART_WAIT_S)
    if not os.path.exists(configsettings.REQUEST_FILE):
        return
    try:
        os.remove(configsettings.REQUEST_FILE)
    except OSError:
        return
    restart_forced[0] = True
    cherrypy.log("Nebulae did not take the restart in %d s: restarting it without saving" % RESTART_WAIT_S)
    subprocess.run(['systemctl', '--no-block', 'restart', 'nebulae.service'])

cherrypy.config.update({
    # IPv6 and IPv4: a direct cable has only IPv6 link-local (no DHCP).
    'server.socket_host': '::',
    'server.socket_port': 80,
    'tools.encode.on': True,
    'tools.encode.encoding': 'utf-8',
})
cherrypy.quickstart(Root(), config=config)


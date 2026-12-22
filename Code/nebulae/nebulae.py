# Main Nebulae Source File
import sys
import os
import shutil
import fatal
fatal.enabled = True  # before the imports below: configsettings reads its file on import
import ctcsound
import controlhandler as ch
import controlhandlerSC as chSC
import controlhandlerPD as chPD
import controlhandlerProg as chProg
import encoderpages
import conductor
import nebconfig
import pdconvert
import ui
import fileloader
import time
import socket
import struct
import logger
import neb_globals
import multiprocessing
import subprocess
import threading

import nebmixer
import nebio
import loopprofile
import kernelswitch
import textfile
from classlogger import ClassLogger
from configsettings import configSettings

# Csound's own handlers ignore SIGTERM: systemd would wait 90 s for SIGKILL.
ctcsound.csoundInitialize(ctcsound.CSOUNDINIT_NO_SIGNAL_HANDLER)

cfg_path = "/home/alarm/QB_Nebulae_V2/Code/config/"

ENGINE_HANDLERS = {"supercollider": chSC.SCControlHandler,
                   "puredata": chPD.PDControlHandler,
                   "programs": chProg.ProgControlHandler}

debug = False 
debug_controls = False

class Nebulae(object):

    def __init__(self):
        self.log = logger.NebLogger()
        self.classlog = ClassLogger.loggerSetup(self)
        try:
            if neb_globals.remount_fs is False:
                self.classlog.info("Nebulae is operating in \"Read/Write\" mode.")
                self.classlog.info("Filesystem will not be remounted during operation.")
                os.system("/home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh rw")
            self.classlog.info("Nebulae Initializing")
            self.instr_cfg = cfg_path + "bootinstr.txt"
            self.orc_handle = conductor.Conductor() # Initialize Audio File Tables and Csound Score/Orchestra
            self.kernel_switch = kernelswitch.KernelSwitch() # RT or normal kernel, as the instrument asks
            #self.currentInstr = "a_granularlooper"
            self.c = None
            self.pt = None 
            self.ui = None
            self.c_handle = None
            self.led_process = None
            self.engine_proc = None  # Pd or a program
            # Check the config file for last instr
            self.new_bank = None
            self.new_instr = None
            if os.path.isfile(self.instr_cfg) and os.path.getsize(self.instr_cfg) > 0:
                # Get bank/instr from factory
                self.classlog.info("Reading bootinstr.txt")
                for line in textfile.lines(self.instr_cfg):
                    templist = line.strip().split(',')
                    if templist[0] == 'bank':
                        self.new_bank = templist[1]
                    elif templist[0] == 'instr':
                        self.new_instr = templist[1]
            if self.new_bank not in nebconfig.INSTR_DIRS or not self.new_instr or \
                    not os.path.isfile(nebconfig.instrumentPath(self.new_bank, self.new_instr)):
                if self.new_bank is not None:
                    self.classlog.info("Boot instrument %s (%s) not found", self.new_instr, self.new_bank)
                self.new_bank, self.new_instr = self.firstInstrument()
            self.currentInstr = self.new_instr
            self.first_run = True
            nebmixer.disable()
            self.last_debug_print = time.time()
        except Exception as e:
            self.classlog.error("Error in __init__: %s", e)

    def firstInstrument(self):
        for bank in ("instr", "supercollider", "puredata", "programs"):
            folder, ext = nebconfig.INSTR_DIRS[bank]
            try:
                names = sorted(f[:-len(ext)] for f in os.listdir(folder)
                               if f.endswith(ext) and not f.startswith("."))
            except OSError:
                names = []
            if names:
                self.classlog.info("Starting %s (%s)", names[0], bank)
                return bank, names[0]
        folder = nebconfig.instrumentDir("instr")
        self.classlog.info("No instrument at all: adding the granular looper")
        os.makedirs(folder, exist_ok=True)
        shutil.copy2("/home/alarm/QB_Nebulae_V2/Code/instr/a_granularlooper.instr", folder)
        return "instr", "a_granularlooper"

    # At normal priority even SCHED_IDLE threads interrupt the performance
    # thread: dropouts on a Pi 3 while recording.
    def setRealtime(self, new_threads):
        prio = configSettings.csoundRtPriority
        if prio == 0:
            return
        if len(new_threads) != 1:
            self.classlog.warning("Csound thread not found (new threads: %s): normal priority",
                                  sorted(new_threads))
            return
        tid = int(new_threads.pop())
        try:
            os.sched_setscheduler(tid, os.SCHED_FIFO, os.sched_param(prio))
            self.classlog.info("Csound thread %d: real-time priority %d (SCHED_FIFO)", tid, prio)
        except OSError as e:
            self.classlog.error("Csound thread %d: no real-time priority: %s", tid, e)

    def getSysCores(self):
        try:
            return multiprocessing.cpu_count()
        except Exception as e:
            self.classlog.error("Error in getSysCores(): %s", e)
            return 1

    # Restarts the Pi into the kernel the instrument wants; waits for it.
    def kernelSwitch(self, instr, config):
        if not self.kernel_switch.switchFor(instr, config):
            return
        self.launch_bootled()
        time.sleep(60)
        self.classlog.error("No restart after 60 s: starting %s on this kernel", instr)
        self.kill_bootled()

    def startMark(self, step):
        now = time.monotonic()
        self.classlog.info("csound start: %s at %.3f s (+%.3f s)", step, now, now - self.start_mark)
        self.start_mark = now

    def watchScoreStart(self):
        def watch():
            marks = [(0.0, "score running (sample tables loaded)"), (1.0, "score time 1 s (instr 1 starts)")]
            end = time.monotonic() + 30
            while marks and time.monotonic() < end:
                if self.c.scoreTime() > marks[0][0]:
                    self.startMark(marks.pop(0)[1])
                time.sleep(0.005)
        threading.Thread(target=watch, daemon=True).start()

    def start(self, instr, instr_bank):
        try:
            self.start_mark = time.monotonic()
            self.startMark("begin")
            self.leave_jack()  # Csound opens the card itself
            self.classlog.info("Nebulae Starting")
            if self.currentInstr != self.new_instr:
                reset_settings_flag = True
            else:
                reset_settings_flag = False
            self.currentInstr = instr
            if self.c is None:
                self.c = ctcsound.Csound()
            self.log.spill_basic_info()
            floader = fileloader.FileLoader()
            floader.reload()
            self.startMark("files loaded from the stick")
            config = nebconfig.NebConfig.read("instr", instr)
            self.kernelSwitch(instr, config)
            self.orc_handle.generate_orc(instr, instr_bank, config)
            self.startMark("orchestra generated (%d files)" % self.orc_handle.numFiles())
            configData = self.orc_handle.getConfigDict()
            
            self.c.setOption("-iadc:hw:0,0")
            self.c.setOption("-odac:hw:0,0") 
            
            #self.c.setOption("-iadc") # FOR JACK!!!
            #self.c.setOption("-odac") # FOR JACK!!!
            
            if "-B" in configData:
                self.c.setOption("-B"+str(configData.get("-B")[0]))
            else:
                self.c.setOption("-B512") # Liberal Buffer

            #self.c.setOption("-j "+str(self.getSysCores())) # EXPERMENTAL, see if it works!!

            if "-b" in configData:
                self.c.setOption("-b"+str(configData.get("-b")[0]))
            self.c.setOption("--realtime")
            self.c.setOption("-+rtaudio=alsa") # Set option for Csound
            #self.c.setOption("-+rtaudio=jack") # FOR JACK!!!

            if debug is True:
                self.c.setOption("-m7")
            else:
                self.c.setOption("-m0")  # Set option for Csound
                self.c.setOption("-d")
            self.c.compileOrc(self.orc_handle.curOrc)     # Compile Orchestra from String
            self.startMark("compileOrc")
            self.c.readScore(self.orc_handle.curSco)     # Read in Score generated from notes
            self.startMark("readScore")
            self.c.start() # Start Csound
            self.startMark("start (global code incl. filepeak, audio card open)")
            self.c_handle = ch.ControlHandler(self.c, self.orc_handle.numFiles(), configData, self.new_instr, bank=self.new_bank) # Create handler for all csound comm.
            self.startMark("ControlHandler")
            self.loadUI()
            self.startMark("UI")
            threads = set(os.listdir("/proc/self/task"))
            self.pt = ctcsound.CsoundPerformanceThread(self.c.csound()) # Create CsoundPerformanceThread
            self.setRealtime(set(os.listdir("/proc/self/task")) - threads)
            self.c_handle.setCsoundPerformanceThread(self.pt)
            self.pt.play() # Begin Performing the Score in the perforamnce thread
            self.startMark("play")
            self.watchScoreStart()
            nebmixer.init()
            nebmixer.enable()
            self.c_handle.updateAll() # Update all values to ensure their at their initial state.
            if reset_settings_flag == True:
                self.classlog.info("Changing Instr File -- Resetting Secondary Settings")
                self.c_handle.restoreAltToDefault()
        except Exception as e:
            self.classlog.error("Error in start(): %s", e)

    def run(self):
        try:
            new_instr = None
            request = False
            if self.first_run == False:
                self.c_handle.restoreAltToDefault()
            profile = loopprofile.LoopProfile(self.classlog)
            while (self.pt.status() == 0): # Run a loop to poll for messages, and handle the UI.
                self.ui.update()
                self.c_handle.updateAll()
                profile.tick()
                if debug_controls == True:
                    if time.time() - self.last_debug_print > 0.25:
                        self.last_debug_print = time.time()
                        self.c_handle.printAllControls()
                request = self.ui.getReloadRequest()
                if request == True:
                    self.cleanup()
            nebmixer.disable()
            if request == True:
                self.first_run = False
                self.classlog.info("Received Reload Request from UI")
                self.classlog.info("index of new instr is: %s", str(self.c_handle.instr_sel_idx))
                self.new_instr = self.ui.getNewInstr()
                self.classlog.info("new instr: %s", self.new_instr)
                self.new_bank = self.c_handle.getInstrSelBank() 
                self.classlog.info("new bank: %s", self.new_bank)
                self.c.cleanup()
                self.ui.reload_flag = False
                self.classlog.info("Reloading %s from %s", self.new_instr, self.new_bank)
                # Store bank/instr to config
                self.writeBootInstr()
                # Get bank/instr from factory
                if self.new_bank not in ENGINE_HANDLERS:
                    self.c.reset()
                self.start_and_run(self.new_bank, self.new_instr)
            else:
                self.classlog.info("Run Loop Ending.")
                self.cleanup()
                self.classlog.info("Goodbye!")
                sys.exit()
        except Exception as e:
            self.classlog.error("Error in run(): %s", e)

    def cleanup(self):
        try:
            self.classlog.info("Cleaning Up")
            self.pt.stop()
            self.pt.join()
        except Exception as e:
            self.classlog.error("Error in cleanup(): %s", e)

    # The jack line lets startup.sh start jackd (and sclang scsynth) early.
    def writeBootInstr(self, jack=None):
        try:
            text = 'bank,' + self.new_bank + '\n' + 'instr,' + self.new_instr + '\n'
            if jack is not None:
                text += 'jack,%d-%d-%d\n' % jack
            try:
                if textfile.read(self.instr_cfg) == text:
                    return
            except OSError:
                pass
            if neb_globals.remount_fs is True:
                os.system("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh rw")
            with open(self.instr_cfg, 'w', encoding="utf-8") as f:
                self.classlog.debug("bootinstr: %s", text.replace('\n', ' '))
                f.write(text)
                #TODO: uncomment, maybe dead code. Do testing and see what happens. If working, remove. If now uncomment.
                #for line in f:
                #    templist = line.strip().split(',')
                #    if templist[0] == 'bank':
                #        self.new_bank = templist[1]
                #    elif templist[0] == 'instr':
                #        self.new_instr = templist[1] 
            if neb_globals.remount_fs is True:
                os.system("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh ro")
        except Exception as e:
            self.classlog.error("Could not write config file: %s", e)

    def wait_on_jack(self):
        pass #maybe take this and fill in of a old commit.

    # The stock rpi-proto driver plays only 48000 at the right speed; the
    # patched one (Resources/kernel/0002-*) runs all four.
    PROTO_VERSION_FILE = "/sys/module/snd_soc_rpi_proto/version"
    PROTO_RATES = (8000, 32000, 48000, 96000)

    def jackRates(self):
        try:
            with open(self.PROTO_VERSION_FILE) as f:
                if f.read().strip() == "nebulae-rates-1":
                    return self.PROTO_RATES
        except OSError:
            pass
        return (nebconfig.DEFAULT_SAMPLE_RATE,)

    # (period, periods, rate); the rate snapped to one the card runs.
    def jackSettings(self, instr, config):
        settings = []
        for read, default in ((config.blockSize, nebconfig.DEFAULT_BLOCK_SIZE),
                              (config.nPeriods, nebconfig.DEFAULT_NPERIODS),
                              (config.sampleRate, nebconfig.DEFAULT_SAMPLE_RATE)):
            try:
                settings.append(read())
            except ValueError as e:
                self.classlog.warning("%s: %s, using %d", instr, e, default)
                settings.append(default)
        rates = self.jackRates()
        wished = settings[2]
        settings[2] = min(rates, key=lambda r: (abs(r - wished), -r))
        if settings[2] != wished:
            self.classlog.warning("%s: -r %d is not possible on this card (%s): using %d",
                                  instr, wished, ", ".join(str(r) for r in rates), settings[2])
        return tuple(settings)

    @staticmethod
    def jackUnit(settings):
        return "jack@%d-%d-%d.service" % settings

    def runningJack(self):
        try:
            out = subprocess.run(["systemctl", "list-units", "--plain", "--no-legend",
                                  "--state=active", "jack@*.service"],
                                 stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                 universal_newlines=True).stdout
            for line in out.splitlines():
                unit = line.split()[0] if line.split() else ""
                if unit.startswith("jack@") and unit.endswith(".service"):
                    values = [int(v) for v in unit[len("jack@"):-len(".service")].split("-")]
                    defaults = [None, nebconfig.DEFAULT_NPERIODS, nebconfig.DEFAULT_SAMPLE_RATE]
                    return tuple(values[:3] + defaults[len(values):])
        except Exception as e:
            self.classlog.error("Error in runningJack(): %s", e)
        return None

    def start_jack(self, settings):
        try:
            running = self.runningJack()
            if running == settings:
                return
            if running is not None or os.system("pgrep jackd > /dev/null 2>&1") == 0:
                self.classlog.info("jackd %s -> %s: restarting jackd",
                                   self.jackUnit(running) if running else "running", self.jackUnit(settings))
                self.quit_scsynth()
                self.stop_jack()
                self.wait_for_jack_to_die()
            self.classlog.debug("starting %s", self.jackUnit(settings))
            os.system("systemctl start %s" % self.jackUnit(settings))
        except Exception as e:
            self.classlog.error("Error in start_jack(): %s", e)

    # A scsynth killed by jackd is never rebooted by sclang: the next SC
    # instrument would stay silent.
    def quit_scsynth(self):
        try:
            if subprocess.call(["pgrep", "-x", "scsynth"], stdout=subprocess.DEVNULL) != 0:
                return
            self.classlog.info("scsynth still runs on jackd: asking sclang to quit it")
            address = b"/sclang/quit\0\0\0\0"
            message = address + b",i\0\0" + struct.pack(">i", 0)
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            sock.sendto(message, ("127.0.0.1", 3010))
            sock.close()
            for _ in range(50):
                if subprocess.call(["pgrep", "-x", "scsynth"], stdout=subprocess.DEVNULL) != 0:
                    return
                time.sleep(0.1)
            self.classlog.warning("scsynth did not quit within 5 s")
        except Exception as e:
            self.classlog.error("Error in quit_scsynth(): %s", e)

    def stop_jack(self):
        os.system("systemctl stop 'jack@*.service'")

    def leave_jack(self):
        self.quit_scsynth()
        self.stop_jack()
        self.wait_for_jack_to_die()

    # Until jackd takes clients, not only runs: a Pd started earlier gives up
    # ("couldn't connect to server") and stays silent. jack_wait is in
    # jack-example-tools.
    def wait_for_jack_to_start(self, timeout=10):
        try:
            start = time.time()
            done = subprocess.call(["jack_wait", "-w", "-t", str(timeout)],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if done == 0:
                self.classlog.info("jackd takes clients after %.2f s", time.time() - start)
            else:
                self.classlog.error("jackd does not take clients after %d s", timeout)
        except Exception as e:
            self.classlog.error("Error in wait_for_jack_to_start(): %s", e)

    def wait_for_jack_to_die(self):
        try:
            count = 0
            while subprocess.call(
                "pgrep jackd", shell=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE
            ) == 0:
                count += 1
                if count > 10:
                    self.stop_jack()
                    raise TimeoutError("jackd did not die within 2 seconds")
                time.sleep(0.2)
                self.classlog.debug("jackd has not died yet...")
        except Exception as e:
            self.classlog.error("Error in wait_for_jack_to_die(): %s", e)

    # A bank on controlhandlerEncoders: the same steps for all of them; only
    # how the engine starts (start_bank_engine) is the bank's own.
    def start_engine(self, bank, name):
        try:
            self.log.spill_basic_info()
            self.launch_bootled()
            if self.c is not None:
                self.c.cleanup()  # Csound's instance is used up: start() makes a new one
                self.c = None
            self.currentInstr = name
            self.newInstr = name
            self.reloadKeeping(bank, name)
            self.orc_handle.refreshFileHandler()
            try:
                config = nebconfig.NebConfig.read(bank, name)
            except (OSError, ValueError) as e:
                self.classlog.warning("No nebconfig from %s: %s", name, e)
                config = nebconfig.NebConfig([])

            # sclang and its scsynth stay from one patch to the next, unless
            # the JACK settings change.
            reuse = bank == "supercollider" and isinstance(self.c_handle, chSC.SCControlHandler)
            self.kernelSwitch(name, config)
            jack = self.jackSettings(name, config)
            if reuse and self.runningJack() not in (None, jack):
                self.classlog.info("%s wants %s: restarting scsynth", name, self.jackUnit(jack))
                self.close_engine()
                reuse = False
            self.writeBootInstr(jack)
            if bank != "supercollider":
                self.quit_scsynth()
            self.start_jack(jack)
            self.wait_for_jack_to_start()

            if not reuse:
                configData = config.asDict()
                configData['output_period'] = [config.outputPeriod()]
                configData['holdwithtrigg_combos'] = config.holdWithTriggCombos()
                kwargs = {"bank": bank}
                if bank != "supercollider":
                    kwargs["oscPort"] = self.oscPort(bank, name, config)
                self.c_handle = ENGINE_HANDLERS[bank](None, self.orc_handle.numFiles(), configData,
                                                      self.new_instr, **kwargs)
            self.c_handle.setConfig(config, self.pagesPath(bank, name))
            self.c_handle.setCsoundPerformanceThread(None)
            self.c_handle.enterNormalMode()
            if self.c_handle.refused:
                self.classlog.error("%s not started: its nebconfig block uses %s, reserved for Nebulae",
                                    nebconfig.instrumentPath(bank, name), ", ".join(self.c_handle.refused))
            self.start_bank_engine(bank, name, config)
            self.c_handle.startRawEncoders()

            self.kill_bootled()
            if self.c_handle.refused:
                nebio.led_animation("error", "pulse")
            self.loadUI()
            self.c_handle.sendAll()
            self.c_handle.updateAll()
            nebmixer.init()
            nebmixer.enable()
        except Exception as e:
            self.classlog.error("Error in start_engine(%s): %s", bank, e)

    # The stick's copy of the instruments replaces the device's: the one just
    # chosen stays even when the stick no longer has it.
    def reloadKeeping(self, bank, name):
        path = nebconfig.instrumentPath(bank, name)
        floader = fileloader.FileLoader()
        kept = floader.copyFileInternaly(path, "/tmp/")
        self.kill_bootled()
        floader.reload()
        self.launch_bootled()
        if not os.path.exists(path):
            floader.copyFileInternaly(kept, nebconfig.instrumentDir(bank))

    def oscPort(self, bank, name, config):
        default = chPD.PD_PORT if bank == "puredata" else nebconfig.DEFAULT_OSC_PORT
        try:
            return config.oscPort(default)
        except ValueError as e:
            self.classlog.error("%s: %s", name, e)
            return default

    # sclang loads the patch (or frees the old one: refused); Pd and a program
    # are started, unless refused.
    def start_bank_engine(self, bank, name, config):
        path = nebconfig.instrumentPath(bank, name)
        if bank == "supercollider":
            self.c_handle.startScOscServer()
            self.c_handle.loadScSynth(path)
            return
        if self.c_handle.refused:
            return
        if bank == "puredata":
            cmd = "pd -jack -rt -callback -nogui -verbose".split() if debug else "pd -jack -rt -callback -nogui".split()
            for lib in ("else", "cyclone"):
                libDir = "/usr/lib/pd/extra/" + lib
                if os.path.isdir(libDir):
                    cmd += ["-path", libDir, "-lib", lib]
            cmd.append(pdconvert.forNebulae(path))
        else:
            program = config.run()
            if program is None:
                self.classlog.error("%s has no run entry: nothing started", path)
                return
            cmd = [program, "--port", str(self.c_handle.oscPort), path]
            if program.endswith(".sh"):
                cmd.insert(0, "sh")
            elif program.endswith(".py"):
                cmd.insert(0, "python3")
            elif os.path.isfile(program) and not os.access(program, os.X_OK):
                os.chmod(program, 0o755)
        self.classlog.info("Starting %s", " ".join(cmd))
        self.engine_proc = subprocess.Popen(cmd)
        self.wait_for_port(self.engine_proc, self.c_handle.oscPort, name)

    # Until Pd or the program listens on its OSC port: what is sent before is
    # lost (UDP), what comes after waits in the socket until it is read.
    def wait_for_port(self, proc, port, what, timeout=5.0):
        local = ":%04X" % port
        start = time.time()
        while time.time() - start < timeout:
            if proc.poll() is not None:
                self.classlog.error("%s exited during startup", what)
                return
            for path in ("/proc/net/udp", "/proc/net/udp6"):
                try:
                    with open(path) as f:
                        for line in f.readlines()[1:]:
                            fields = line.split()
                            if len(fields) > 1 and fields[1].endswith(local):
                                self.classlog.info("%s listening after %.2f s", what, time.time() - start)
                                return
                except OSError:
                    pass
            time.sleep(0.02)
        self.classlog.warning("%s not listening on port %d after %.1f s", what, port, timeout)

    def run_engine(self):
        try:
            request = False
            profile = loopprofile.LoopProfile(self.classlog)
            while(request != True):
                self.c_handle.updateAll()
                if debug_controls == True:
                    self.c_handle.printAllControls()
                self.ui.update()
                profile.tick()
                request = self.ui.getReloadRequest()
            nebmixer.disable()
            self.first_run = False
            self.classlog.info("Received Reload Request from UI")
            self.new_instr = self.ui.getNewInstr()
            self.new_bank = self.c_handle.getInstrSelBank()
            self.ui.reload_flag = False
            self.classlog.info("Reloading %s from %s", self.new_instr, self.new_bank)
            self.writeBootInstr()
            if not (self.new_bank == "supercollider" and isinstance(self.c_handle, chSC.SCControlHandler)):
                self.close_engine()
            self.start_and_run(self.new_bank, self.new_instr)
        except Exception as e:
            self.classlog.error("Error in run_engine(): %s", e)

    def close_engine(self):
        try:
            self.c_handle.closeSockets()
            if self.engine_proc is not None:
                self.classlog.info("Stopping %s", self.currentInstr)
                self.engine_proc.terminate()
                try:
                    self.engine_proc.wait(timeout=4.0)
                except subprocess.TimeoutExpired:
                    self.classlog.error("%s did not stop in time, killing it", self.currentInstr)
                    self.engine_proc.kill()
                    self.engine_proc.wait()
        except Exception as e:
            self.classlog.error("Error in close_engine(): %s", e)
        self.engine_proc = None

    def start_and_run(self, bank, instr):
        if bank in ENGINE_HANDLERS:
            self.start_engine(bank, instr)
            self.run_engine()
        else:
            self.start(instr, bank)
            self.run()

    def pagesPath(self, bank, name):
        return nebconfig.instrumentDir(bank) + name + encoderpages.PAGES_EXT

    def loadUI(self):
        try:
            self.classlog.info("Killing LED program")
            cmd = "pkill -1 -f /home/alarm/QB_Nebulae_V2/Code/nebulae/bootleds.py"
            os.system(cmd)
            if self.ui is None:
                configSettings.applyAtStart()
                self.ui = ui.UserInterface(self.c_handle)
            else:
                self.ui.controlhandler = self.c_handle
                self.ui.clearAllLEDs()
            self.c_handle.setInstrSelBank(self.new_bank)
            self.ui.setCurrentInstr(self.new_instr)
        except Exception as e:
            self.classlog.error("Error in loadUI(): %s", e)

    def launch_bootled(self):
        try:
            self.classlog.info("Starting loading LED animation")
            nebio.led_animation("loading", "rainbow")
        except Exception as e:
            self.classlog.error("Error in launch_bootled(): %s", e)

    def kill_bootled(self):
        try:
            self.classlog.info("Stopping loading LED animation")
            nebio.led_animation_stop()
        except Exception as e:
            self.classlog.error("Error in kill_bootled(): %s", e)

### NEBULAE ###
try:
    app = Nebulae()
    app.start_and_run(app.new_bank, app.new_instr)
except Exception:
    ClassLogger.logCrash("Unhandled error in main execution")
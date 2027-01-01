# The config settings, "key=value" lines in CONFIG_FILE:
#   power_regulator=off    off | yield | shell | nohlt (nohlt: the Pi restarts)
#   no_pwm=off             file and freeze LEDs without PWM
#   led_stagger=on
#   services_quiet=off
#   wifi=on
#   web_server=off         on: the web page (NebFile) also without Wi-Fi (over the cable)
#   led_dim=0.50
#   log_level=INFO         DEBUG, STATS, INFO .. CRITICAL (by hand)
#   nebio_scan_hz=1200, nebio_digital_hz=400, nebio_adc_hz=400,
#   nebio_fast_gpio=off    on: /dev/gpiomem instead of libgpiod (Pi 1-4)
#   csound_rt_priority=70  SCHED_FIFO 1-99, 0 = normal (by hand)
#   gate_interrupts=off    off: gates polled with a Schmitt trigger hold-off; on: interrupts
#   gate_holdoff_ms=5.0    0-100, only with gate_interrupts=off
#   run_as_jack=off        on: every engine through JACK (from the next start), off: on the card (ALSA)
#   buffer_16bit=off       the record buffer's WAV: off 32-bit float (as Csound has it), on 16-bit
#   button_combo=file,record  1-3 buttons pressed in this order and held: the input level,
#                          the alt reset and the instr selector (record, file, source, reset, freeze)
#   selector_combo=file,record,source  0-3 buttons pressed in this order: the instr selector at
#                          once; empty = none; not the same as button_combo
#   live_mode=off, live_period=32, live_periods=3, live_rate=48000, live_priority=75,
#   live_softmode=on, live_timeout=2000, live_kernel=rt,
#   live_keep_engines=off, live_fade=50,
#   live_fadein_timeout=4000 (by hand)               one JACK for all (livemode.py)
# A missing or invalid value keeps its default.

import os
import queue
import subprocess
import threading

import livemode
import textfile

CONFIG_FILE = "/home/alarm/QB_Nebulae_V2/Code/config/configsettings.txt"
SCRIPTS_DIR = "/home/alarm/QB_Nebulae_V2/Code/scripts/"
QUIET_SCRIPT = SCRIPTS_DIR + "quiet.sh"
WIFI_SCRIPT = SCRIPTS_DIR + "wifi.sh"

CMDLINE = "/boot/cmdline.txt"
# Changes from the web page (NebFile /config). Nebulae applies them: it owns
# the LEDs, the scripts and the restart, and a direct file write would be
# overwritten by its next save.
REQUEST_FILE = "/tmp/nebulae_config_request"

POWER_REGULATOR = ("off", "yield", "shell", "nohlt")
ON_OFF = ("no_pwm", "led_stagger", "services_quiet", "wifi", "gate_interrupts", "nebio_fast_gpio",
          "buffer_16bit", "web_server", "run_as_jack")
BUTTONS = ("record", "file", "source", "reset", "freeze")
BUTTON_COMBO_DEFAULT = "file,record"
SELECTOR_COMBO_DEFAULT = "file,record,source"
GATE_HOLDOFF_DEFAULT_MS = 5.0
GATE_HOLDOFF_MAX_MS = 100.0
# nebio's limits (inputs.cpp); digital and adc at most the scan rate.
SCAN_HZ_MIN, SCAN_HZ_MAX = 100, 2000
NEBIO_RATES = ("nebio_scan_hz", "nebio_digital_hz", "nebio_adc_hz")

# As often as the original firmware read the hardware.
NEBIO_DEFAULTS = {"nebio_scan_hz": 1200, "nebio_digital_hz": 400, "nebio_adc_hz": 400}

# When a changed setting takes effect, as Nebulae's config::EffectOf (a key
# not here: now). Live mode on/off and Run as JACK move every engine between
# JACK and the card, the running one too: Nebulae restarts. power_regulator
# restarts the Pi only to or from nohlt.
SETTING_EFFECTS = {
    "live_mode": "restart_nebulae",
    "run_as_jack": "restart_nebulae",
    "power_regulator": "reboot_pi",
    "live_period": "next_instrument",
    "live_periods": "next_instrument",
    "live_rate": "next_instrument",
    "live_priority": "next_instrument",
    "live_softmode": "next_instrument",
    "live_timeout": "next_instrument",
    "live_kernel": "next_instrument",
    "live_keep_engines": "next_instrument",
    "live_fade": "next_instrument",
    "live_fadein_timeout": "next_instrument",
}


def checkedRequest(values):
    """The valid settings of values (key: text), as setter arguments."""
    out = {}
    if values.get("power_regulator") in POWER_REGULATOR:
        out["power_regulator"] = values["power_regulator"]
    for key in ON_OFF:
        if values.get(key) in ("on", "off"):
            out[key] = values[key] == "on"
    try:
        out["led_dim"] = round(min(1.0, max(0.0, float(values["led_dim"]))), 2)
    except (KeyError, TypeError, ValueError):
        pass
    for key in NEBIO_RATES:
        try:
            out[key] = min(SCAN_HZ_MAX, max(1, int(values[key])))
        except (KeyError, TypeError, ValueError):
            pass
    holdoff = _holdoff(values.get("gate_holdoff_ms"))
    if holdoff is not None:
        out["gate_holdoff_ms"] = holdoff
    combo = parseButtonCombo(values.get("button_combo"))
    if combo is not None:
        out["button_combo"] = combo
    combo = parseSelectorCombo(values.get("selector_combo"))
    if combo is not None:
        out["selector_combo"] = combo
    out.update(livemode.checked(values))
    # Not a setting: save the instrument, then restart Nebulae.
    if values.get("restart") == "nebulae":
        out["restart"] = "nebulae"
    return out


def writeRequest(values):
    request = checkedRequest(values)
    # NebFile serves the page from a thread pool: a temp file of its own each.
    tmp = "%s.%d.%d.new" % (REQUEST_FILE, os.getpid(), threading.get_ident())
    with open(tmp, "w", encoding="utf-8") as f:
        for key, value in request.items():
            if isinstance(value, bool):
                value = "on" if value else "off"
            f.write("%s=%s\n" % (key, value))
    os.replace(tmp, REQUEST_FILE)
    return request


def takeRequest():
    # Claimed by a rename first: a request saved while this one is read stays
    # for the next call instead of being removed unread.
    taken = REQUEST_FILE + ".taken"
    try:
        os.replace(REQUEST_FILE, taken)
        text = textfile.read(taken)
        os.remove(taken)
    except OSError:
        return {}
    values = {}
    for line in text.splitlines():
        key, sep, value = line.partition("=")
        if sep:
            values[key.strip()] = value.strip()
    return checkedRequest(values)


def _kernelHasNohlt():
    try:
        with open("/proc/cmdline") as f:
            return "nohlt" in f.read().split()
    except OSError:
        return False
LOG_LEVELS = ("DEBUG", "STATS", "INFO", "WARNING", "ERROR", "CRITICAL")


def parseButtonCombo(text):
    """A button combination's text checked and tidied (" reset , file" -> "reset,file"):
    1-3 known buttons, none twice; None if not."""
    if not isinstance(text, str):
        return None
    names = [name.strip() for name in text.split(",")]
    if not 1 <= len(names) <= 3 or len(set(names)) != len(names):
        return None
    if any(name not in BUTTONS for name in names):
        return None
    return ",".join(names)


def parseSelectorCombo(text):
    """As parseButtonCombo, and empty (no combination) is valid too."""
    if isinstance(text, str) and not text.strip():
        return ""
    return parseButtonCombo(text)


def _holdoff(text):
    try:
        ms = float(text)
    except (TypeError, ValueError):
        return None
    if not 0.0 <= ms <= GATE_HOLDOFF_MAX_MS:
        return None
    return round(ms, 1)


def _rate(text, default):
    try:
        hz = int(text)
    except (TypeError, ValueError):
        return default
    return hz if 1 <= hz <= 10000 else default


class ConfigSettings(object):

    def __init__(self):
        self._powerRegulator = "off"
        self._noPwm = False
        self._ledStagger = True
        self._servicesQuiet = False
        self._wifiOn = False
        self._webServer = False
        self._ledDim = 1.0
        self._logLevel = "INFO"
        self._nebioScanHz = NEBIO_DEFAULTS["nebio_scan_hz"]
        self._nebioDigitalHz = NEBIO_DEFAULTS["nebio_digital_hz"]
        self._nebioAdcHz = NEBIO_DEFAULTS["nebio_adc_hz"]
        self._nebioFastGpio = False
        self._csoundRtPriority = 70  # below jackd's 75
        self._gateInterrupts = False
        self._buffer16Bit = False
        self._runAsJack = False
        self._live = livemode.read({})
        self._buttonCombo = BUTTON_COMBO_DEFAULT
        self._selectorCombo = SELECTOR_COMBO_DEFAULT
        self._gateHoldoffMs = GATE_HOLDOFF_DEFAULT_MS
        self._lock = threading.Lock()
        # The job thread (applyAtStart) and setPowerRegulator both sync it.
        self._cmdlineLock = threading.Lock()
        self._jobs = None
        self.load()

    def load(self):
        # No logging in here: classlogger reads logLevel before logging is set up.
        values = {}
        try:
            for line in textfile.lines(CONFIG_FILE):
                key, sep, value = line.strip().partition("=")
                if sep:
                    values[key.strip()] = value.strip()
        except FileNotFoundError:
            try:
                open(CONFIG_FILE, "a").close()
            except OSError:
                pass
        except OSError:
            pass
        with self._lock:
            if values.get("power_regulator") in POWER_REGULATOR:
                self._powerRegulator = values["power_regulator"]
            if values.get("no_pwm") in ("on", "off"):
                self._noPwm = values["no_pwm"] == "on"
            if values.get("led_stagger") in ("on", "off"):
                self._ledStagger = values["led_stagger"] == "on"
            if values.get("services_quiet") in ("on", "off"):
                self._servicesQuiet = values["services_quiet"] == "on"
            wifi = values.get("wifi")
            if wifi in ("on", "off"):
                self._wifiOn = wifi == "on"
            if values.get("web_server") in ("on", "off"):
                self._webServer = values["web_server"] == "on"
            try:
                self._ledDim = min(1.0, max(0.0, float(values["led_dim"])))
            except (KeyError, ValueError):
                pass
            level = values.get("log_level", "").upper()
            if level in LOG_LEVELS:
                self._logLevel = level
            self._nebioScanHz = _rate(values.get("nebio_scan_hz"), self._nebioScanHz)
            self._nebioDigitalHz = _rate(values.get("nebio_digital_hz"), self._nebioDigitalHz)
            self._nebioAdcHz = _rate(values.get("nebio_adc_hz"), self._nebioAdcHz)
            fast = values.get("nebio_fast_gpio")
            if fast in ("on", "off"):
                self._nebioFastGpio = fast == "on"
            gate = values.get("gate_interrupts")
            if gate in ("on", "off"):
                self._gateInterrupts = gate == "on"
            if values.get("buffer_16bit") in ("on", "off"):
                self._buffer16Bit = values["buffer_16bit"] == "on"
            if values.get("run_as_jack") in ("on", "off"):
                self._runAsJack = values["run_as_jack"] == "on"
            self._live = livemode.read(values)
            combo = parseButtonCombo(values.get("button_combo"))
            if combo is not None:
                self._buttonCombo = combo
            combo = parseSelectorCombo(values.get("selector_combo"))
            if combo is not None:
                self._selectorCombo = combo
            holdoff = _holdoff(values.get("gate_holdoff_ms"))
            if holdoff is not None:
                self._gateHoldoffMs = holdoff
            try:
                prio = int(values["csound_rt_priority"])
                if 0 <= prio <= 99:
                    self._csoundRtPriority = prio
            except (KeyError, ValueError):
                pass

    @property
    def powerRegulator(self):
        return self._powerRegulator

    @property
    def powerNeedsRestart(self):
        return self._wantNohlt() != _kernelHasNohlt()

    @property
    def noPwm(self):
        return self._noPwm

    @property
    def ledStagger(self):
        return self._ledStagger

    @property
    def servicesQuiet(self):
        return self._servicesQuiet

    @property
    def wifiOn(self):
        return self._wifiOn

    @property
    def webServer(self):
        return self._webServer

    @property
    def ledDim(self):
        return self._ledDim

    @property
    def logLevel(self):
        return self._logLevel

    @property
    def nebioScanHz(self):
        return self._nebioScanHz

    @property
    def nebioDigitalHz(self):
        return self._nebioDigitalHz

    @property
    def nebioAdcHz(self):
        return self._nebioAdcHz

    @property
    def nebioFastGpio(self):
        return self._nebioFastGpio

    @property
    def csoundRtPriority(self):
        return self._csoundRtPriority

    @property
    def gateInterrupts(self):
        return self._gateInterrupts

    @property
    def buffer16Bit(self):
        return self._buffer16Bit

    @property
    def runAsJack(self):
        return self._runAsJack

    @property
    def live(self):
        """The live_* settings, key: text (livemode.py)."""
        return dict(self._live)

    @property
    def buttonCombo(self):
        return self._buttonCombo

    @property
    def selectorCombo(self):
        return self._selectorCombo

    @property
    def gateHoldoffMs(self):
        return self._gateHoldoffMs

    # The system boots with Quiet mode and Wi-Fi off. Called after the first
    # instrument load: start_wifi.sh mounts the stick.
    def applyAtStart(self):
        if self._servicesQuiet:
            self._runInBackground([QUIET_SCRIPT, "services", "on"])
        if self._powerRegulator in ("yield", "shell"):
            self._runInBackground([QUIET_SCRIPT, "spin", self._powerRegulator])
        self._runInBackground(self._wifiCommand(self._wifiOn))
        self._runInBackground(self._syncCmdline)

    def _wifiCommand(self, on):
        if on:
            return [WIFI_SCRIPT, "on"]
        if self._webServer:
            return [WIFI_SCRIPT, "off", "web"]
        return [WIFI_SCRIPT, "off"]

    # Returns True when the Pi must restart (nohlt is read at boot).
    def setPowerRegulator(self, value):
        if value not in POWER_REGULATOR:
            raise ValueError("power_regulator %s, not %r" % ("|".join(POWER_REGULATOR), value))
        with self._lock:
            if value == self._powerRegulator:
                return False
            self._powerRegulator = value
            self._save()
        self._log().info("Power regulator: %s", value)
        self._syncCmdline()   # not in the background: a reboot may follow
        if self.powerNeedsRestart:
            return True
        self._runInBackground([QUIET_SCRIPT, "spin", value if value != "nohlt" else "off"])
        return False

    def setNoPwm(self, on):
        on = bool(on)
        with self._lock:
            if on == self._noPwm:
                return
            self._noPwm = on
            self._save()
        self._log().info("No PWM: %s", "on" if on else "off")

    def setLedStagger(self, on):
        on = bool(on)
        with self._lock:
            if on == self._ledStagger:
                return
            self._ledStagger = on
            self._save()
        self._log().info("LED stagger: %s", "on" if on else "off")

    def setServicesQuiet(self, on):
        on = bool(on)
        with self._lock:
            if on == self._servicesQuiet:
                return
            self._servicesQuiet = on
            self._save()
        self._log().info("Services no sounds: %s", "on" if on else "off")
        self._runInBackground([QUIET_SCRIPT, "services", "on" if on else "off"])

    def setWifiOn(self, on):
        on = bool(on)
        with self._lock:
            if on == self._wifiOn:
                return
            self._wifiOn = on
            self._save()
        self._log().info("Wi-Fi %s", "on" if on else "off")
        self._runInBackground(self._wifiCommand(on))

    # Wi-Fi on starts the web server anyway; Wi-Fi off stops it only when web_server is off.
    def setWebServer(self, on):
        on = bool(on)
        with self._lock:
            if on == self._webServer:
                return
            self._webServer = on
            self._save()
        self._log().info("Web server without Wi-Fi: %s", "on" if on else "off")
        if not self._wifiOn:
            self._runInBackground([WIFI_SCRIPT, "web", "on" if on else "off"])

    def setLedDim(self, value):
        value = round(min(1.0, max(0.0, float(value))), 2)
        with self._lock:
            if value == self._ledDim:
                return
            self._ledDim = value
            self._save()
        self._log().info("LED dim %.2f", value)

    def setNebioFastGpio(self, on):
        on = bool(on)
        with self._lock:
            if on == self._nebioFastGpio:
                return
            self._nebioFastGpio = on
            self._save()
        self._log().info("nebio fast GPIO: %s", "on" if on else "off")

    def setGateInterrupts(self, on):
        on = bool(on)
        with self._lock:
            if on == self._gateInterrupts:
                return
            self._gateInterrupts = on
            self._save()
        self._log().info("Gate interrupts: %s", "on" if on else "off (polled, hold-off)")

    def setGateHoldoffMs(self, ms):
        ms = _holdoff(ms)
        if ms is None:
            raise ValueError("gate_holdoff_ms 0-%g" % GATE_HOLDOFF_MAX_MS)
        with self._lock:
            if ms == self._gateHoldoffMs:
                return
            self._gateHoldoffMs = ms
            self._save()
        self._log().info("Gate hold-off %.1f ms", ms)

    # Missing ones keep their value. Returns the saved (scan, digital, adc).
    def setNebioRates(self, scan=None, digital=None, adc=None):
        with self._lock:
            scan = min(SCAN_HZ_MAX, max(SCAN_HZ_MIN, int(scan if scan is not None else self._nebioScanHz)))
            digital = min(scan, max(1, int(digital if digital is not None else self._nebioDigitalHz)))
            adc = min(scan, max(1, int(adc if adc is not None else self._nebioAdcHz)))
            rates = (scan, digital, adc)
            if rates != (self._nebioScanHz, self._nebioDigitalHz, self._nebioAdcHz):
                self._nebioScanHz, self._nebioDigitalHz, self._nebioAdcHz = rates
                self._save()
        self._log().info("nebio input rates (scan, digital, adc): %s", rates)
        return rates

    # Synced with its folder: else the rename reaches the SD card only after
    # up to 5 s, and a case switched off sooner keeps the old values.
    # Called with self._lock held.
    def _save(self):
        text = ("power_regulator=%s\n" % self._powerRegulator
                + "no_pwm=%s\n" % ("on" if self._noPwm else "off")
                + "led_stagger=%s\n" % ("on" if self._ledStagger else "off")
                + "services_quiet=%s\n" % ("on" if self._servicesQuiet else "off")
                + "wifi=%s\n" % ("on" if self._wifiOn else "off")
                + "web_server=%s\n" % ("on" if self._webServer else "off")
                + "led_dim=%.2f\n" % self._ledDim
                + "log_level=%s\n" % self._logLevel
                + "nebio_scan_hz=%d\n" % self._nebioScanHz
                + "nebio_digital_hz=%d\n" % self._nebioDigitalHz
                + "nebio_adc_hz=%d\n" % self._nebioAdcHz
                + "nebio_fast_gpio=%s\n" % ("on" if self._nebioFastGpio else "off")
                + "csound_rt_priority=%d\n" % self._csoundRtPriority
                + "gate_interrupts=%s\n" % ("on" if self._gateInterrupts else "off")
                + "gate_holdoff_ms=%.1f\n" % self._gateHoldoffMs
                + "buffer_16bit=%s\n" % ("on" if self._buffer16Bit else "off")
                + "run_as_jack=%s\n" % ("on" if self._runAsJack else "off")
                + "button_combo=%s\n" % self._buttonCombo
                + "selector_combo=%s\n" % self._selectorCombo
                + livemode.format(self._live))
        tmp = CONFIG_FILE + ".new"
        try:
            with open(tmp, "w", encoding="utf-8") as f:
                f.write(text)
                f.flush()
                os.fsync(f.fileno())
            os.replace(tmp, CONFIG_FILE)
            folder = os.open(os.path.dirname(CONFIG_FILE), os.O_RDONLY)
            try:
                os.fsync(folder)
            finally:
                os.close(folder)
        except OSError as e:
            self._log().error("Could not save %s: %s", CONFIG_FILE, e)

    # One thread: the scripts run in the order the settings were changed.
    def _runInBackground(self, command):
        if self._jobs is None:
            self._jobs = queue.Queue()
            threading.Thread(target=self._worker, name="configsettings", daemon=True).start()
        self._jobs.put(command)

    def _worker(self):
        while True:
            command = self._jobs.get()
            try:
                if callable(command):
                    command()
                else:
                    subprocess.run(["systemd-cat", "-t", "nebulae-config", "/bin/bash"] + command,
                                   stdin=subprocess.DEVNULL)
            except Exception as e:
                self._log().error("Could not run %s: %s", command, e)
            finally:
                self._jobs.task_done()

    def _wantNohlt(self):
        return self._powerRegulator == "nohlt"

    def _syncCmdline(self):
        with self._cmdlineLock:
            self._syncCmdlineLocked()

    def _syncCmdlineLocked(self):
        want = self._wantNohlt()
        words = textfile.read(CMDLINE).split()
        if ("nohlt" in words) == want:
            return
        words = [w for w in words if w != "nohlt"] + (["nohlt"] if want else [])
        tmp = CMDLINE + ".new"
        with open(tmp, "w", encoding="utf-8") as f:
            f.write(" ".join(words) + "\n")
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, CMDLINE)
        folder = os.open(os.path.dirname(CMDLINE), os.O_RDONLY)
        try:
            os.fsync(folder)
        finally:
            os.close(folder)
        self._log().info("%s nohlt in %s: active from the next restart",
                         "Added" if want else "Removed", CMDLINE)

    def waitUntilApplied(self):
        if self._jobs is not None:
            self._jobs.join()

    def _log(self):
        from classlogger import ClassLogger  # circular import
        return ClassLogger.loggerSetup(self)


configSettings = ConfigSettings()

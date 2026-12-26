# The system monitor on the config page: temperature, clock, CPU per part,
# dropouts, input clips, memory, disks, the running instrument. Read from
# /proc and /sys when the page asks (every few seconds, only while it is
# open), so Nebulae itself does not change and nothing runs without the page.

import os
import re
import subprocess
import threading

BOOTINSTR = "/home/alarm/QB_Nebulae_V2/Code/config/bootinstr.txt"
PROG_DIR = "/home/alarm/prog/"
STICK = "/mnt/memory"
CARD = "/proc/asound/card0"
TEMP = "/sys/class/thermal/thermal_zone0/temp"
CPUFREQ = "/sys/devices/system/cpu/cpu0/cpufreq/"


def _read(path, default=""):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return default


def _number(text, default=None):
    try:
        return float(text)
    except (TypeError, ValueError):
        return default


def _cpuTicks(statText):
    """utime + stime of a /proc/<pid>/stat or task stat line, and its
    real-time priority (fields 14, 15 and 40 after the command's name)."""
    fields = statText.rsplit(")", 1)[-1].split()
    try:
        return int(fields[11]) + int(fields[12]), int(fields[37])
    except (IndexError, ValueError):
        return 0, 0


def _processes():
    """pid -> (command name, command line) of every process."""
    out = {}
    for pid in os.listdir("/proc"):
        if not pid.isdigit():
            continue
        comm = _read("/proc/%s/comm" % pid).strip()
        cmdline = _read("/proc/%s/cmdline" % pid).replace("\0", " ").strip()
        if comm:
            out[int(pid)] = (comm, cmdline)
    return out


def _group(comm, cmdline):
    if comm == "nebulae":
        return "nebulae"
    if comm in ("sclang", "scsynth", "jackd"):
        return comm
    if comm == "pd" or cmdline.startswith("pd "):
        return "pd"
    if PROG_DIR in cmdline:
        return "program"
    return None


def _clipCount():
    """The card's input clip counter (both channels), None without it."""
    try:
        out = subprocess.run(["amixer", "-c", "0", "cget", "name=Input Clip Count"],
                             capture_output=True, text=True, timeout=2).stdout
    except (OSError, subprocess.TimeoutExpired):
        return None
    m = re.search(r": values=([\d,]+)", out)
    return sum(int(v) for v in m.group(1).split(",")) if m else None


def _triggerTimes():
    """Each running PCM's trigger time: it changes when the stream restarts,
    which is what an xrun does."""
    times = {}
    for pcm in ("pcm0p", "pcm0c"):
        status = _read("%s/%s/sub0/status" % (CARD, pcm))
        m = re.search(r"trigger_time:\s*([\d.]+)", status)
        if m:
            times[pcm] = m.group(1)
    return times


def _soundcard():
    """The card's playback settings as the running engine opened it (JACK or
    Csound), None when it is closed."""
    params = _read(CARD + "/pcm0p/sub0/hw_params")
    values = dict(re.findall(r"^(\w+): (\S+)", params, re.M))
    if "rate" not in values:
        return None
    rate, period = int(values["rate"]), int(values.get("period_size", 0))
    buffer = int(values.get("buffer_size", 0))
    owner = re.search(r"owner_pid\s*:\s*(\d+)", _read(CARD + "/pcm0p/sub0/status"))
    return {"rate": rate, "period": period, "periods": buffer // period if period else None,
            "format": values.get("format"), "latency_ms": round(1000.0 * buffer / rate, 1),
            "owner": _read("/proc/%s/comm" % owner.group(1)).strip() if owner else None}


def _jack(processes):
    """jackd's own settings from its command line, None when it does not run."""
    for comm, cmdline in processes.values():
        if comm != "jackd":
            continue
        option = lambda flag: (re.search(r"(?:^|\s)-%s\s*(\d+)" % flag, cmdline) or [None, None])[1]
        return {"period": option("p"), "periods": option("n"), "rate": option("r")}
    return None


def _undervoltage():
    """The Pi's low-voltage alarm (hwmon rpi_volt), None where there is none."""
    try:
        names = os.listdir("/sys/class/hwmon")
    except OSError:
        return None
    for name in names:
        base = "/sys/class/hwmon/" + name
        if _read(base + "/name").strip() == "rpi_volt":
            return _read(base + "/in0_lcrit_alarm").strip() == "1"
    return None


def _disk(path):
    try:
        st = os.statvfs(path)
    except OSError:
        return None
    return {"free_mb": st.f_bavail * st.f_frsize // 2**20, "total_mb": st.f_blocks * st.f_frsize // 2**20}


class Monitor:
    """Keeps the previous reading: CPU and counters are differences between
    two calls, so the first call has none."""

    def __init__(self):
        self._lock = threading.Lock()
        self._last = None  # (total ticks, idle ticks, {key: ticks})
        self._trigger = {}
        self._xruns = 0
        self._clips = None
        self._newClips = 0

    def _cpu(self, processes):
        line = _read("/proc/stat").split("\n", 1)[0].split()[1:]
        total = sum(int(v) for v in line)
        idle = int(line[3]) + int(line[4])
        parts = {}
        for pid, (comm, cmdline) in processes.items():
            group = _group(comm, cmdline)
            if group is None:
                continue
            if group == "nebulae":
                # Csound's audio thread runs inside Nebulae, with a real-time priority.
                try:
                    tids = os.listdir("/proc/%d/task" % pid)
                except OSError:
                    tids = []
                for tid in tids:
                    ticks, rt = _cpuTicks(_read("/proc/%d/task/%s/stat" % (pid, tid)))
                    key = "csound" if rt > 0 else "nebulae"
                    parts[key] = parts.get(key, 0) + ticks
            else:
                ticks, _ = _cpuTicks(_read("/proc/%d/stat" % pid))
                parts[group] = parts.get(group, 0) + ticks
        return total, idle, parts

    def sample(self):
        with self._lock:
            processes = _processes()
            total, idle, parts = self._cpu(processes)
            cores = os.cpu_count() or 1
            cpu = None
            if self._last:
                lastTotal, lastIdle, lastParts = self._last
                # % of one core, as top shows it; the same ticks as the total,
                # so the parts add up to what is used.
                span = max(total - lastTotal, 1)
                perCore = lambda ticks: round(100.0 * cores * ticks / span, 1)
                cpu = {key: perCore(parts.get(key, 0) - lastParts.get(key, 0))
                       for key in set(parts) | set(lastParts)}
                cpu = {k: v for k, v in cpu.items() if v >= 0}
                busy = (total - lastTotal) - (idle - lastIdle)
                used = 100.0 * cores * busy / max(total - lastTotal, 1)
                cpu["used"] = round(used, 1)
                cpu["rest"] = round(max(0.0, used - sum(v for k, v in cpu.items() if k != "used")), 1)
                cpu["free"] = round(100.0 * cores - used, 1)
            self._last = (total, idle, parts)

            trigger = _triggerTimes()
            for pcm, t in trigger.items():
                if pcm in self._trigger and self._trigger[pcm] != t:
                    self._xruns += 1
            self._trigger = trigger
            clips = _clipCount()
            if clips is not None and self._clips is not None and clips > self._clips:
                self._newClips += clips - self._clips
            self._clips = clips

            mem = dict(re.findall(r"^(\w+):\s+(\d+)", _read("/proc/meminfo"), re.M))
            temp = _number(_read(TEMP).strip())
            instr = dict(line.split(",", 1) for line in _read(BOOTINSTR).splitlines() if "," in line)
            return {
                "cores": cores,
                "cpu": cpu,
                "temp_c": round(temp / 1000.0, 1) if temp is not None else None,
                "mhz": int(_number(_read(CPUFREQ + "scaling_cur_freq"), 0) // 1000),
                "max_mhz": int(_number(_read(CPUFREQ + "cpuinfo_max_freq"), 0) // 1000),
                "undervoltage": _undervoltage(),
                "xruns": self._xruns,
                "clips": self._newClips,
                "mem_mb": int(mem.get("MemTotal", 0)) // 1024,
                "mem_free_mb": int(mem.get("MemAvailable", 0)) // 1024,
                "sd": _disk("/"),
                "stick": _disk(STICK) if os.path.ismount(STICK) else None,
                "uptime_s": int(_number(_read("/proc/uptime").split(" ")[0], 0)),
                "bank": instr.get("bank"),
                "instrument": instr.get("instr"),
                "rt_kernel": "PREEMPT_RT" in os.uname().version,
                "soundcard": _soundcard(),
                "jack": _jack(processes),
            }


MONITOR = Monitor()

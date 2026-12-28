# Live mode's settings (the live_* keys of configsettings.txt) for the web
# page: the same keys, values and checks as Nebulae's livemode.h/.cpp, which
# also translates the instruments. Off by default.

KEYS = ("live_mode", "live_period", "live_periods", "live_rate", "live_priority", "live_softmode",
        "live_timeout", "live_kernel", "live_keep_engines", "live_fade", "live_fadein_timeout")
PERIODS = (32, 64, 128, 256, 512, 1024)
NPERIODS = (2, 3, 4)
# The card's rates (the rpi-proto driver) that JACK is used at.
RATES = (48000, 96000)
KERNELS = ("rt", "normal")
PRIORITY_MIN, PRIORITY_MAX = 20, 95
TIMEOUT_MIN, TIMEOUT_MAX = 200, 10000
FADE_MIN, FADE_MAX = 0, 5000
# Set by hand only (no row on the page): kept when the page saves.
FADEIN_TIMEOUT_MIN, FADEIN_TIMEOUT_MAX = 0, 30000
DEFAULTS = {"live_mode": "off", "live_period": "32", "live_periods": "3", "live_rate": "48000",
            "live_priority": "75", "live_softmode": "on", "live_timeout": "2000",
            "live_kernel": "rt", "live_keep_engines": "off", "live_fade": "50",
            "live_fadein_timeout": "4000"}


# As Nebulae's kernelswitch.cpp: the RT kernel's image, how it shows.
RT_IMAGE = "/boot/kernel8-nebulae-rt.img"


def kernelMissing(kernel):
    """True: the Pi does not run kernel and could boot it (saving restarts it)."""
    import os
    rt = os.path.exists("/sys/kernel/realtime") or "PREEMPT_RT" in os.uname().version
    return (not rt and os.path.isfile(RT_IMAGE)) if kernel == "rt" else rt


def _whole(text):
    try:
        return int(str(text).strip())
    except (TypeError, ValueError):
        return None


def checked(values):
    """The valid live_* keys of values, as they are saved (all text)."""
    out = {}
    for key in ("live_mode", "live_softmode", "live_keep_engines"):
        if values.get(key) in ("on", "off"):
            out[key] = values[key]
    for key, choices in (("live_period", PERIODS), ("live_periods", NPERIODS), ("live_rate", RATES)):
        n = _whole(values.get(key))
        if n in choices:
            out[key] = str(n)
    for key, low, high in (("live_priority", PRIORITY_MIN, PRIORITY_MAX),
                           ("live_timeout", TIMEOUT_MIN, TIMEOUT_MAX),
                           ("live_fade", FADE_MIN, FADE_MAX),
                           ("live_fadein_timeout", FADEIN_TIMEOUT_MIN, FADEIN_TIMEOUT_MAX)):
        n = _whole(values.get(key))
        if n is not None and low <= n <= high:
            out[key] = str(n)
    if values.get("live_kernel") in KERNELS:
        out["live_kernel"] = values["live_kernel"]
    return out


def read(values, base=None):
    """The live settings: the valid ones of values over base (the defaults)."""
    out = dict(DEFAULTS if base is None else base)
    out.update(checked(values))
    return out


def format(settings):
    """The live_* lines of configsettings.txt."""
    return "".join("%s=%s\n" % (key, settings[key]) for key in KEYS)

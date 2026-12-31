#!/usr/bin/env python3
"""GPU Orbit (Linux): what this laptop has, and the choices the helper keeps (port of the Windows helper's Laptop.cs).

Read from the hardware; the model name only decides what can't be asked: which keyboards are white or have zones,
which charge limits G-Helper takes, which laptops have a dGPU's switches without a dGPU.
"Never worked here" means the laptop doesn't have it; "worked before, not now" is a fault. The seen list
(~/.local/share/gpu-orbit/laptop.json) tells them apart.

  laptop.py           print the device record (what the widget's settings card shows)

Device record: {"model", "gpu", "dgpu", "eco", "mux", "keyboard", "lights", "limits", "noLimit", "charger", "meter",
"fnLock", "tested", "canQueue", "helper", "ghelper", "os", "sim", "channel", "prefs", "signIn"}
  accent    the desktop's accent colour, "#rrggbb" or ""
  signIn    how polkit lets you in, in the order it asks: any of "face" (Howdy, Gaze), "finger" (fprintd, with a
            finger enrolled), "key" (a U2F key), then "password", always last. Read from polkit's PAM stack.
  keyboard  rgb: one colour for all keys. zones: four parts with a colour each. keys: a colour per key.
            white: one fixed colour, so no animations. firmware: colour set through ACPI (left alone). none.
  prefs     {"language": "" or a code, "appUpdates", "orbitUpdates"}: kept in setup.json, which the
            setup writes too
"""
import configparser, glob, json, os, re, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.expanduser("~/.local/share/gpu-orbit")
SEEN = os.path.join(DATA, "laptop.json")
CHOICES = os.path.join(DATA, "setup.json")
GH = os.path.expanduser("~/.config/ghelper/config.json")
A = "/sys/class/firmware-attributes/asus-armoury/attributes"
NB = "/sys/devices/platform/asus-nb-wmi"
LANGS = ("en", "de", "fr", "es", "pt", "zh-Hans", "zh-Hant", "ja", "tr")
PREFS = {"language": "", "appUpdates": True, "orbitUpdates": True, "syncDesktops": False, "panels": "", "screen": ""}
PANELS = ("", "manual", "smart", "smart-top", "smart-bottom", "smart-left", "smart-right", "top", "bottom", "left", "right", "all")      # panels.py; "" and manual: wherever they were put


def rd(path, default=""):
    try:
        with open(path) as f:
            return f.read().strip()
    except OSError:
        return default


def load(path, default):
    try:
        with open(path) as f:
            v = json.load(f)
        return v if isinstance(v, type(default)) else default
    except (OSError, ValueError):
        return default


def save(path, obj):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        json.dump(obj, f)
    os.replace(tmp, path)


def clean_model(s):
    """"ROG Zephyrus G14 GA403WR_GA403WR" -> without the repeat after the underscore."""
    i = s.rfind("_")
    return s[:i] if i > 0 else s


def sim_spec():
    import sim
    return sim.spec()


def model():
    s = sim_spec()
    return s["model"] if s else clean_model(rd("/sys/class/dmi/id/product_name"))


def is_(m, *parts):
    return any(p.lower() in m.lower() for p in parts)


# ---------------- what has worked here ----------------

_session = set()


def has(what, works):
    """works: it does right now, and that is remembered. Returns whether it ever did."""
    if what in _session:
        return True
    if sim_spec():
        return works
    seen = load(SEEN, {}).get("seen", [])
    if not works and what not in seen:
        return False
    _session.add(what)
    if what not in seen:
        save(SEEN, {"seen": sorted(seen + [what])})
    return True


# ---------------- the parts ----------------

def pci_name(vendor, device):
    """The card's name from the PCI id list (never from the card itself: reading it would wake a sleeping dGPU)."""
    v, d = vendor.replace("0x", "").lower(), device.replace("0x", "").lower()
    for ids in ("/usr/share/hwdata/pci.ids", "/usr/share/misc/pci.ids", "/usr/share/pci.ids"):
        try:
            f = open(ids, encoding="utf-8", errors="replace")
        except OSError:
            continue
        with f:
            vname = None
            for line in f:
                if line.startswith("#") or not line.strip():
                    continue
                if not line.startswith("\t"):
                    if vname is not None:
                        break
                    if line[:4].lower() == v:
                        vname = line[4:].strip()
                elif vname is not None and not line.startswith("\t\t") and line[1:5].lower() == d:
                    name = line[5:].strip()
                    m = re.search(r"\[(.+)\]", name)
                    if not m:
                        return name
                    inner = m.group(1)
                    brand = "NVIDIA " if v == "10de" else "AMD " if v == "1002" else ""
                    return brand + inner if brand and not inner.startswith(brand.strip()) else inner
    return ""


def dgpu():
    """(present now, name): an NVIDIA display controller, or of two, the one the firmware didn't start the screen
    with (in Ultimate the dGPU runs the screen, so boot_vga alone can't tell)."""
    cards = [d for d in sorted(glob.glob("/sys/bus/pci/devices/*")) if rd(d + "/class").startswith("0x03")]
    nv = [d for d in cards if rd(d + "/vendor") == "0x10de"]
    pick = nv[0] if nv else next((d for d in cards if rd(d + "/boot_vga") != "1"), None) if len(cards) > 1 else None
    if not pick:
        return False, ""
    return True, pci_name(rd(pick + "/vendor"), rd(pick + "/device"))


def attr(name):
    v = rd(A + "/" + name + "/current_value", None)
    return v if v is not None else rd(NB + "/" + name, None)


def gh_config():
    return load(GH, {})


def keyboard(m):
    s = sim_spec()
    if s:
        return s["keyboard"]
    if is_(m, "TUF", "TX Gaming", "TX Air", "Vivobook", "Zenbook", "ProArt", "ExpertBook", " V16", "ASUSLaptop"):
        return "firmware"
    found = bool(glob.glob("/sys/class/leds/*kbd_backlight*"))
    if not has("aura", found):
        return "none"
    g = gh_config()
    if is_(m, "GA401", "X13", "GZ301VIC", "GA502IU") or g.get("no_rgb") == 1:
        return "white"
    return {2: "zones", 3: "keys", 4: "rgb"}.get(g.get("backlight_type"), "zones" if is_(m, "Strix", "Scar", "G703G") else "rgb")


def lights_untried(kb, m):
    """Key animations nobody has tried on a real keyboard yet: zones, single keys and LampArrays. Off until asked for."""
    import lamps
    return kb in ("zones", "keys") or lamps.wanted(m)


def limits(m):
    """Where the charge-limit slider stops. G-Helper turns limits over 80 into 80 or 100 on these."""
    tuf = is_(m, "TUF", "TX Gaming", "TX Air")
    six = is_(m, "GU405", "GU606", "H760", "GA403", "GU605", "GA605", "GA503R") or (tuf and not is_(m, "FX507Z", "FA617", "FA607", "FX607"))
    return [80, 100] if six else list(range(40, 101, 5))


def battery_dir():
    for b in sorted(glob.glob("/sys/class/power_supply/BAT*")):
        return b
    return ""


def os_name():
    for line in rd("/etc/os-release").splitlines():
        if line.startswith("NAME="):
            return re.sub(r"[^\w .+-]", "", line[5:].strip().strip('"'))[:40]
    return "Linux"


def orbit_build():
    try:
        with open(os.path.join(HERE, "..", "..", "metadata.json")) as f:
            j = json.load(f)
        v, b = j["KPlugin"]["Version"], j.get("X-GPU-Orbit-Build", "")
        return v + (" build " + b if b else "")
    except (OSError, ValueError, KeyError):
        return ""


def channel():
    """dev: running from a clone of the repository (its builds come from there); beta or "" (normal): the package's."""
    try:
        with open(os.path.join(HERE, "..", "..", "metadata.json")) as f:
            return json.load(f).get("X-GPU-Orbit-Channel", "dev")
    except (OSError, ValueError):
        return "dev"


def prefs():
    c = load(CHOICES, {})
    out = dict(PREFS)
    for k in PREFS:
        if k in c and isinstance(c[k], type(PREFS[k])):
            out[k] = c[k]
    if "apps" in c and "appUpdates" not in c:          # the setup's own name for it
        out["appUpdates"] = bool(c["apps"])
    if out["language"] not in LANGS:
        out["language"] = ""
    return out


def set_pref(key, value):
    """From the settings card: language (a code, or "" for the system's), or a switch (1/0)."""
    if key not in PREFS:
        return False
    if key == "language":
        if value not in LANGS and value != "":
            return False
        v = value
    elif key == "screen":            # Smart's primary screen by its connector ("HDMI-A-1"); "" is Plasma's own
        if not re.fullmatch(r"[A-Za-z0-9_.:-]{0,40}", value):
            return False
        v = value
    elif key == "panels":
        if value not in PANELS:
            return False
        v = value
    else:
        v = value in ("1", "true", "on")
    c = load(CHOICES, {})
    c[key] = v
    if key == "appUpdates":
        c["apps"] = v
    save(CHOICES, c)
    return True


def record(battery=None, menu=None):
    m = model()
    s = sim_spec()
    if s:
        d = {k: s[k] for k in ("gpu", "dgpu", "eco", "mux", "charger", "meter", "fnLock")}
        lim = limits(m) if s["limitOk"] else []
    else:
        present, name = dgpu()
        eco = attr("dgpu_disable") is not None
        mux = attr("gpu_mux_mode") is not None
        # some have the switches and no dGPU: one has to have been there, or be off or running the screen
        dg = has("dgpu", present or attr("dgpu_disable") == "1" or attr("gpu_mux_mode") == "0")
        b = battery or {}
        d = {
            "gpu": name if dg else "",
            "dgpu": 1 if dg else 0,
            "eco": 1 if (dg and has("eco", eco)) else 0,
            "mux": 1 if (dg and has("mux", mux)) else 0,
            # charger type: USB-C and the barrel adapter told apart (seen once is enough)
            "charger": 1 if has("charger", b.get("source") in ("usbc", "adapter")) else (0 if b.get("present") is False else -1),
            "meter": 1 if has("meter", (b.get("draw", -1) or -1) >= 0) else -1,
            # G-Helper offers FN-Lock where the keyboard has it (fnesc.py follows Fn+Esc there)
            "fnLock": 1 if has("fnlock", any(i.get("label") == "FN-Lock" for i in (menu or {}).get("items", []))) else 0,
        }
        bat = battery_dir()
        lim = limits(m) if bat and os.path.exists(bat + "/charge_control_end_threshold") else []
    kb = keyboard(m)
    d.update({
        "model": m,
        "keyboard": kb,
        "lights": kb in ("rgb", "zones", "keys"),
        "lightsUntried": lights_untried(kb, m),
        "limits": lim,
        "noLimit": not lim,
        "battery": bool(s["battery"]) if s else bool(battery_dir()),
        "tested": is_(m, "GA403W"),
        "canQueue": bool(d["mux"]),
        "helper": orbit_build(),
        "ghelper": "",
        "ghInstalled": bool(s) or os.access("/opt/ghelper/ghelper", os.X_OK) or bool(shutil.which("ghelper")),
        "os": os_name(),
        "sim": s["name"] if s else "",
        "channel": channel(),
        "prefs": prefs(),
        "signIn": sign_in(),
        "accent": "" if s else accent(),
    })
    import desks, updates
    d["updates"] = updates.sources()
    d.update(desks.record())
    return d


def accent():
    """The desktop's accent colour (Plasma, GNOME 47 and later, any other that tells the settings portal) as "#rrggbb", or ""."""
    import desks
    if desks.now() == "plasma":              # what was picked, as it is: Plasma tells the portal a toned down one
        c = configparser.RawConfigParser(strict=False, interpolation=None, delimiters=("=",), comment_prefixes=("#",))
        c.optionxform = str
        try:
            c.read(os.path.join(os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config"), "kdeglobals"), encoding="utf-8")
            v = [int(x) for x in c.get("General", "AccentColor", fallback="").split(",")[:3]]
            if len(v) == 3 and all(0 <= x <= 255 for x in v):
                return "#%02x%02x%02x" % tuple(v)
        except (UnicodeDecodeError, configparser.Error, ValueError):
            pass
    try:
        from gi.repository import Gio, GLib
        v = Gio.bus_get_sync(Gio.BusType.SESSION).call_sync(
            "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "Read",
            GLib.Variant("(ss)", ("org.freedesktop.appearance", "accent-color")), None, Gio.DBusCallFlags.NONE, 1000, None).unpack()[0]
        if len(v) == 3 and all(0 <= x <= 1 for x in v):        # out of range: none chosen
            _accent[0] = "#%02x%02x%02x" % tuple(round(x * 255) for x in v)
        else:
            _accent[0] = ""
    except Exception:
        pass                                 # no answer: the last one stays
    return _accent[0]


_accent = [""]
PAM_DIRS = ("/etc/pam.d", "/usr/lib/pam.d", "/usr/share/pam.d")
FACE = ("pam_howdy", "pam_gaze")
_sign_in = [0.0, ["password"]]


def pam_auth_modules(service, depth=0):
    """The auth modules a PAM service runs, following include/substack (Fedora) and @include (Debian)."""
    if depth > 6:
        return []
    path = next((os.path.join(d, service) for d in PAM_DIRS if os.path.isfile(os.path.join(d, service))), None)
    if not path:
        return []
    out = []
    try:
        lines = open(path, errors="replace").read().splitlines()
    except OSError:
        return []
    for l in lines:
        w = l.split("#", 1)[0].split()
        if not w:
            continue
        if w[0] == "@include" and len(w) > 1:
            out += pam_auth_modules(w[1], depth + 1)
            continue
        if w[0].lstrip("-") != "auth" or len(w) < 3:
            continue
        if w[1] in ("include", "substack"):
            out += pam_auth_modules(w[2], depth + 1)
        else:
            # the control may be [bracketed words]; the module is the first word ending in .so
            mod = next((x for x in w[1:] if x.endswith(".so")), "")
            out.append(os.path.basename(mod)[:-3])
    return out


def sign_in():
    """How polkit lets you in (see signIn above). Checked again every 5 minutes."""
    if time.time() - _sign_in[0] < 300:
        return _sign_in[1]
    mods = pam_auth_modules("polkit-1")
    ways = []
    for m in mods:
        if m in FACE and "face" not in ways:
            ways.append("face")
        elif m == "pam_fprintd" and "finger" not in ways and fingers_enrolled():
            ways.append("finger")
        elif m == "pam_u2f" and "key" not in ways:
            ways.append("key")
    _sign_in[:] = [time.time(), ways + ["password"]]
    return _sign_in[1]


def fingers_enrolled():
    try:
        p = subprocess.run(["fprintd-list", os.environ.get("USER") or os.getlogin()], capture_output=True, text=True, timeout=4)
    except (OSError, subprocess.SubprocessError):
        return False
    return bool(re.search(r"^\s*-\s*#\d+:", p.stdout, re.M))


if __name__ == "__main__":
    print(json.dumps(record(), indent=1))

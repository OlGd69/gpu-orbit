#!/usr/bin/env python3
"""The desktops of this laptop (Plasma, GNOME, ...) and what Orbit looks like on each.

  known      setup.json's "desktops": the ones where Orbit has been set up or has shown its first-login page
  looks.json {"desks": {desk: look}, "recent": [desk, ...], "shared": look or absent}
             a look is the widget's own settings (LOOK below: the menu's layout and sizes, font, key lights)

All copies of the widget on one desktop look the same. Each desktop keeps its own settings (Plasma in the widget's config, the others in ~/.config/gpu-orbit/panel.json) and
reports them here. With "syncDesktops" on (laptop.py's prefs), `shared` is the one look they all take over.
The page itself is Orbit Setup's (--only here); the helper opens it once, at the first login to a desktop.
"""
import configparser, glob, json, os, re, threading

import laptop

LOOKS = os.path.join(laptop.DATA, "looks.json")
PLASMA = os.path.expanduser("~/.config/plasma-org.kde.plasma.desktop-appletsrc")
ID = "org.oliver.gpuorbit"
FONTS = os.path.realpath(os.path.expanduser("~/.local/share/fonts"))
LOOK = {"menuLayout": str, "font": str, "fontWeight": int, "addedFonts": list, "keyboardSync": bool, "dgpuKeyboard": bool, "scheme": str}
NAMES = {"plasma": "Plasma", "gnome": "GNOME", "x-cinnamon": "Cinnamon", "cinnamon": "Cinnamon", "xfce": "Xfce", "mate": "MATE",
         "budgie": "Budgie", "lxqt": "LXQt", "cosmic": "COSMIC", "hyprland": "Hyprland", "sway": "Sway", "niri": "niri"}
_lock = threading.RLock()


def key(names):
    """XDG_CURRENT_DESKTOP (or a session file's DesktopNames) as one short name; "" when there is none."""
    v = [x.strip().lower() for x in (names or "").replace(";", ":").split(":") if x.strip()]
    if "kde" in v:
        return "plasma"
    for x in v:                             # "ubuntu:GNOME", "Budgie:GNOME": the known one, and not GNOME if there is another
        if x in NAMES and x != "gnome":
            return "cinnamon" if x == "x-cinnamon" else x
    return "gnome" if "gnome" in v else v[-1] if v else ""


def now():
    return key(os.environ.get("XDG_CURRENT_DESKTOP"))


def name(desk):
    return NAMES.get(desk, desk.capitalize())


def installed(dirs=("/usr/share/wayland-sessions", "/usr/share/xsessions", "/usr/local/share/wayland-sessions")):
    """The desktops the login screen offers."""
    out = []
    for d in dirs:
        for f in sorted(glob.glob(os.path.join(d, "*.desktop"))):
            for line in laptop.rd(f).splitlines():
                if line.startswith("DesktopNames="):
                    k = key(line[13:])
                    if k and k not in out:
                        out.append(k)
                    break
    return out


def untried():
    m = laptop.model()
    return laptop.lights_untried(laptop.keyboard(m), m)


def plasma_look():
    """The widget's settings as Plasma saved them, or None when it is on no panel."""
    c = configparser.RawConfigParser(strict=False, interpolation=None, delimiters=("=",), comment_prefixes=("#",))
    c.optionxform = str
    try:
        with open(PLASMA, encoding="utf-8") as f:
            c.read_file(f)
    except (OSError, UnicodeDecodeError, configparser.Error):
        return None
    for s in c.sections():
        if c.get(s, "plugin", fallback="") != ID:
            continue
        g = s + "][Configuration][General"
        raw = dict(c.items(g)) if c.has_section(g) else {}
        # only what was changed is in the file: the rest has the defaults of main.xml
        v = {"menuLayout": raw.get("menuLayout", "").replace("\\\\", "\\"), "font": raw.get("font", "Google Sans Flex"),
             "addedFonts": [x for x in raw.get("addedFonts", "").split(",") if x],
             "keyboardSync": raw.get("keyboardSync", "true") == "true" and (raw.get("keyboardAsked") == "true" or not untried()),
             "dgpuKeyboard": raw.get("dgpuKeyboard", "true") == "true", "scheme": raw.get("scheme", "")}
        try:
            v["fontWeight"] = int(raw.get("fontWeight", 500))
        except ValueError:
            v["fontWeight"] = 500
        return clean(v)
    return None


def clean(v):
    """A look with every setting of the right kind, or None. Fonts only from where import_font puts them."""
    if not isinstance(v, dict):
        return None
    out = {}
    for k, kind in LOOK.items():
        x = v.get(k, "" if k == "scheme" else None)          # (a look from before there were schemes)
        if isinstance(x, bool) != (kind is bool) or not isinstance(x, kind):
            return None
        out[k] = x
    if len(out["menuLayout"]) > 8000 or len(out["font"]) > 200 or not 100 <= out["fontWeight"] <= 1000:
        return None
    if not re.fullmatch(r"(#[0-9a-f]{6})?", out["scheme"]):
        return None
    if out["menuLayout"]:
        try:
            if not isinstance(json.loads(out["menuLayout"]), dict):
                return None
        except ValueError:
            return None
    out["addedFonts"] = [f for f in out["addedFonts"] if isinstance(f, str) and os.path.realpath(f).startswith(FONTS + "/")][:50]
    return out


def syncing():
    return laptop.prefs()["syncDesktops"]


def report(look, desk=None):
    """The widget on this desktop says what its settings are now."""
    desk, look = desk or now(), clean(look)
    if not desk or look is None:
        return False
    with _lock:
        a = laptop.load(LOOKS, {})
        b = json.loads(json.dumps(a))
        b.setdefault("desks", {})[desk] = look
        b["recent"] = [desk] + [d for d in b.get("recent", []) if d != desk]
        if syncing():
            b["shared"] = look
        if b != a:
            laptop.save(LOOKS, b)
    return True


def others(desk=None):
    """The other desktops with a look to take over, the last used first."""
    desk = desk or now()
    a = laptop.load(LOOKS, {})
    out = [d for d in a.get("recent", []) if d != desk and clean(a.get("desks", {}).get(d))]
    if desk != "plasma" and "plasma" not in out and plasma_look():
        out.append("plasma")
    return out


def sync(on, source=""):
    """Sharing on or off. On, everyone gets `source`'s look (a desktop's name), or this desktop's own."""
    with _lock:
        a = laptop.load(LOOKS, {})
        if not on and shared():                 # each keeps what it shows now, not what it had before sharing
            a["desks"] = {d: a["shared"] for d in a.get("desks", {})}
            laptop.save(LOOKS, a)
        if on:
            desk = source or now()
            look = clean(a.get("desks", {}).get(desk)) or (plasma_look() if desk == "plasma" else None)
            if look is None:
                return False
            a["shared"] = look
            laptop.save(LOOKS, a)
        laptop.set_pref("syncDesktops", "1" if on else "0")
    return True


def look():
    """What every copy of the widget here takes over: the shared look, else this desktop's own (its copies are alike)."""
    return shared() or clean(laptop.load(LOOKS, {}).get("desks", {}).get(now()))


def shared():
    """The look every desktop has, while sharing is on."""
    return clean(laptop.load(LOOKS, {}).get("shared")) if syncing() else None


def known():
    v = laptop.load(laptop.CHOICES, {}).get("desktops")
    if isinstance(v, list):
        return [x for x in v if isinstance(x, str)]
    # set up before builds kept this list: Plasma when the widget is on a panel there, else wherever this is
    if plasma_look() is not None:
        return ["plasma"]
    return [now()] if now() else []


def mark(desk=None):
    """This desktop has had its page (or its setup)."""
    desk = desk or now()
    with _lock:
        v = known()
        c = laptop.load(laptop.CHOICES, {})
        c["desktops"] = v + [desk] if desk and desk not in v else v
        laptop.save(laptop.CHOICES, c)


def new_here():
    """Whether this desktop's page is still to be shown."""
    d = now()
    if not d or d in known() or not os.path.exists(laptop.CHOICES):
        return False
    if d == "plasma" and plasma_look() is not None:         # the widget is there already
        mark(d)
        return False
    return True


def record():
    """For the widget (device): which desktop this is, those Orbit is set up on, whether the laptop has more than one,
    and the shared look."""
    d, k = now(), known()
    return {"desktop": d, "desktops": [name(x) for x in k], "manyDesktops": len({x for x in [d] + installed() + k if x}) > 1,
            "look": look()}

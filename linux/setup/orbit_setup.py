#!/usr/bin/python3 -I
"""Orbit Setup for Linux: the same pages as the Windows setup (setup/ in the repo), in QML on PySide6.

Pages: Welcome (the O of Orbit is the live orbit; build; language), Permissions, Dual boot (only when Windows is on this
laptop), Install. Texts: strings.json, made from setup/Strings.cs by
`linux/orbit.sh strings`, plus strings-linux.json for what Linux says differently.

The package (gpu-orbit.spec) has already put every file in place, switched off. "Install" turns on what was chosen, for
this user: the helper's service, the widget in the panel, dual boot. Nothing is changed before that click. Root is asked
for once, and only when a step needs it (G-Helper or asusctl missing).

  orbit-setup                    the setup
  orbit-setup --remove           take Orbit out: this user's part, then the package (one password prompt)
  orbit-setup --page dual        open on that page
  orbit-setup --only dual        only that page and its Install (the settings card's "Set up": dual boot later)
Setup is a setup: once Orbit is installed its app-menu entry is hidden for this user, and Orbit is removed from
the widget's settings card ("Remove Orbit"), which opens --remove.
  orbit-setup --demo [again|single|auto]   reads and changes nothing; again: begun on Windows; single: no Windows here
Log: ~/.cache/gpu-orbit/setup.log
"""
import ast, json, os, re, shutil, subprocess, sys, threading, time

from PySide6.QtCore import QObject, Property, Signal, Slot, QUrl, QLocale, Qt
from PySide6.QtGui import QGuiApplication, QFontDatabase, QIcon
from PySide6.QtQml import QQmlApplicationEngine

HERE = os.path.dirname(os.path.abspath(__file__))
SHARE = os.environ.get("GPU_ORBIT_SHARE", os.path.dirname(HERE))           # /usr/share/gpu-orbit in the package
PLASMOID_ID = "org.oliver.gpuorbit"
DATA = os.path.expanduser("~/.local/share/gpu-orbit")
CACHE = os.path.expanduser("~/.cache/gpu-orbit")
DUAL = os.path.join(DATA, "dual-boot-linux.json")
CHOICES = os.path.join(DATA, "setup.json")
LOG = os.path.join(CACHE, "setup.log")


def log(*a):
    os.makedirs(CACHE, exist_ok=True)
    with open(LOG, "a") as f:
        f.write(time.strftime("%F %T ") + " ".join(str(x) for x in a) + "\n")


def load(path, default):
    try:
        with open(path) as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def save(path, obj):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        json.dump(obj, f)
    os.replace(tmp, path)


def run(cmd, timeout=60):
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
        return r.returncode, (r.stdout + r.stderr).strip()
    except (OSError, subprocess.SubprocessError) as e:
        return -1, str(e)


def plasmoid_dir():
    """The widget's files: the user's own copy (a development install) or the package's."""
    for d in (os.path.expanduser(f"~/.local/share/plasma/plasmoids/{PLASMOID_ID}"), f"/usr/share/plasma/plasmoids/{PLASMOID_ID}"):
        if os.path.isfile(os.path.join(d, "metadata.json")):
            return d
    return ""


def code_dir():
    d = plasmoid_dir()
    return os.path.join(d, "contents", "code") if d else ""


def build_name():
    m = load(os.path.join(plasmoid_dir(), "metadata.json"), {}) if plasmoid_dir() else {}
    v = (m.get("KPlugin") or {}).get("Version", "")
    b = int(m.get("X-GPU-Orbit-Build", 1) or 1)
    return v + (f" build {b}" if b > 1 else "")


def os_name():
    try:
        for line in open("/etc/os-release"):
            if line.startswith("NAME="):
                return re.sub(r"[^A-Za-z0-9 .+-]", "", line[5:].strip().strip('"'))[:40].strip() or "Linux"
    except OSError:
        pass
    return "Linux"


def system_language(codes):
    """The row of the system's language (as the widget's Lang.js, of), English when there are no words for it."""
    name = QLocale.system().name().replace("_", "-")
    base = name.split("-")[0]
    if base == "zh":
        base = "zh-Hant" if re.search("Hant|(TW|HK|MO)$", name) else "zh-Hans"
    return codes.index(base) if base in codes else 0


def desktop():
    d = (os.environ.get("XDG_CURRENT_DESKTOP") or "").upper()
    return "plasma" if "KDE" in d else "gnome" if "GNOME" in d else "other"


ENTRY = "org.oliver.gpuorbit.setup.desktop"

# The panels, for the setup's choice: id, edge, screen (0 is the main one), whether it holds the system tray and the
# clock, how many spacers, and whether something in it already stretches (a task manager).
PANELS_JS = """
var ps = panels(), r = [];
for (var i = 0; i < ps.length; i++) {
    var ws = ps[i].widgets(), tray = false, clock = false, spacers = 0, stretch = false;
    for (var j = 0; j < ws.length; j++) {
        var t = ws[j].type;
        if (t == "org.kde.plasma.systemtray") tray = true;
        if (t == "org.kde.plasma.digitalclock") clock = true;
        if (t == "org.kde.plasma.panelspacer") spacers++;
        if (t == "org.kde.plasma.icontasks" || t == "org.kde.plasma.taskmanager") stretch = true;
    }
    r.push({id: ps[i].id, loc: ps[i].location, screen: ps[i].screen, tray: tray, clock: clock, spacers: spacers, stretch: stretch});
}
print(JSON.stringify(r));
"""

def hide_entry(hide):
    """Setup is a setup: once Orbit is installed, its app-menu entry is hidden for this user (a copy of the package's
    entry marked NoDisplay in ~/.local/share/applications); removing Orbit takes the copy away again."""
    mine = os.path.join(os.path.expanduser("~/.local/share/applications"), ENTRY)
    try:
        if not hide:
            if os.path.exists(mine):
                os.remove(mine)
            return
        system = next((p for p in ("/usr/share/applications/" + ENTRY, "/usr/local/share/applications/" + ENTRY) if os.path.exists(p)), "")
        if not system:                                   # a copy from the repository has no entry to hide
            return
        lines = [l for l in open(system).read().splitlines() if not l.startswith(("NoDisplay=", "Hidden="))]
        os.makedirs(os.path.dirname(mine), exist_ok=True)
        with open(mine, "w") as f:
            f.write("\n".join(lines + ["NoDisplay=true", "# Written by Orbit Setup once Orbit was installed. Remove Orbit (its settings card) deletes it."]) + "\n")
    except OSError as e:
        log("app-menu entry:", repr(e))


GNOME_EXT = "gpu-orbit@oliver.github.io"
TOP_BAR = ("start", "clock", "tray", "end")         # the places in GNOME's top bar (the extension moves the button)


def top_bar_place(place):
    """Tells orbit-panel (it may have been started a moment ago) where in GNOME's top bar the button goes."""
    rc, out = -1, ""
    for _ in range(12 if place in TOP_BAR else 0):
        rc, out = run(["gdbus", "call", "--session", "-d", "org.oliver.GpuOrbit.Panel", "-o", "/org/oliver/GpuOrbit/Panel",
                       "-m", "org.oliver.GpuOrbit.Panel.SetPlace", place], 10)
        if rc == 0:
            break
        time.sleep(0.7)
    log("top bar:", place, rc, out[-200:])


def desks():
    """The widget's own module about the desktops of this laptop (desks.py)."""
    if code_dir() not in sys.path:
        sys.path.insert(0, code_dir())
    import desks as d
    return d


def add_widget(panel, place):
    place = place if place in ("start", "middle", "end", "tray", "clock") else "tray"
    desks()                                             # the widget's own modules are importable from here on
    import panels
    rc, out = plasma_script(panels.ADD_JS % (int(panel or -1), place, PLASMOID_ID))
    log("widget:", rc, out)


def bitlocker():
    """Whether a drive here is BitLocker (udev's answer, through lsblk: no root)."""
    rc, out = run(["lsblk", "-rno", "FSTYPE"], 10)
    return rc == 0 and "BitLocker" in out.split()
PANEL_ENTRY = os.path.expanduser("~/.config/autostart/gpu-orbit-panel.desktop")


def panel_command():
    """How to start orbit-panel (the tray route): the packaged command, or the copy next to this setup."""
    exe = shutil.which("orbit-panel")
    if exe:
        return [exe]
    return ["/usr/bin/python3", "-I", os.path.join(SHARE, "panel", "orbit_panel.py")]


def gnome_list(key, want):
    """GNOME's own list of extensions, with ours in it (want) or not. (rc, what it says now)"""
    rc, out = run(["gsettings", "get", "org.gnome.shell", key], 20)
    if rc:
        return rc, out
    try:
        now = [str(x) for x in ast.literal_eval(out.replace("@as", "", 1).strip())]
    except (ValueError, SyntaxError, TypeError):
        return 1, "unreadable: " + out[-200:]
    if (GNOME_EXT in now) != want:
        now = now + [GNOME_EXT] if want else [x for x in now if x != GNOME_EXT]
        rc, out = run(["gsettings", "set", "org.gnome.shell", key, str(now) if now else "[]"], 20)
        if rc:
            return rc, out
    return 0, str(now)


def gnome_extension(on):
    """Turns the extension on or off. gnome-extensions only does it for one that the running shell has found, so not right
    after a first install, nor outside GNOME: there it goes into the shell's settings, which count from the next login."""
    if not shutil.which("gnome-extensions"):
        return 0, "no GNOME here"
    rc, out = run(["gnome-extensions", "enable" if on else "disable", GNOME_EXT], 20)
    a = gnome_list("enabled-extensions", on)
    b = gnome_list("disabled-extensions", False)
    return a[0] or b[0], f"{rc} {out[-160:]} | enabled: {a[1][-300:]}"


def panel_route(on, now=True):
    """Outside Plasma: Orbit in the tray or GNOME's top bar, from login (an autostart entry that starts it as its own user
    unit, so Remove can stop it), and now. Not in a Plasma session (NotShowIn=KDE), where the widget is in the panel: from
    there the entry is only written (now=False), for the other desktops this user may log in to."""
    unit = ["systemd-run", "--user", "--quiet", "--collect", "--unit=gpu-orbit-panel"] + \
           [f"--setenv={v}" for v in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "XDG_CURRENT_DESKTOP",
                                       "XDG_SESSION_TYPE", "DBUS_SESSION_BUS_ADDRESS")]
    run(["systemctl", "--user", "stop", "gpu-orbit-panel.service"], 20)
    if not on:
        if os.path.exists(PANEL_ENTRY):
            os.remove(PANEL_ENTRY)
        return 0, ""
    cmd = unit + panel_command() + ["tray"]
    os.makedirs(os.path.dirname(PANEL_ENTRY), exist_ok=True)
    with open(PANEL_ENTRY, "w") as f:
        f.write("[Desktop Entry]\nType=Application\nName=GPU Orbit\nComment=GPU Orbit in the tray\n"
                "Icon=org.oliver.gpuorbit\nExec=" + " ".join(cmd) + "\nNotShowIn=KDE;\nNoDisplay=true\n"
                "X-GNOME-Autostart-enabled=true\n")
    return run(cmd, 20) if now else (0, "for other desktops, from login")


def asusctl_installable():
    """Whether ROOT_PARTS has a source for asusctl here: Fedora's COPR, openSUSE, Arch."""
    return bool(shutil.which("dnf") or shutil.which("zypper") or shutil.which("pacman"))


# Run as root (pkexec): $1 installs G-Helper, $2 asusctl. G-Helper comes with its own installer, the one of its latest
# release; it is told who the user is as sudo would. 41 and 42 say which of the two failed.
ROOT_PARTS = r"""
pm=; for p in dnf zypper pacman apt-get; do command -v $p >/dev/null && { pm=$p; break; }; done
if [ -n "$1" ]; then
    echo "@orbit ghelper run"
    user=$(id -nu "$PKEXEC_UID") || exit 41
    if ! command -v curl >/dev/null && ! command -v wget >/dev/null; then
        case $pm in
            dnf) dnf -y install curl ;; zypper) zypper -n install curl ;; pacman) pacman -S --noconfirm curl ;;
            apt-get) apt-get -y install curl || { apt-get update && apt-get -y install curl; } ;;
        esac
    fi
    d=$(mktemp -d) || exit 41
    trap 'rm -rf "$d"' EXIT
    python3 -I - "$d/install.sh" <<'PY' || exit 41
import re, sys, urllib.request
repo = "utajum/g-helper-linux"
tag = urllib.request.urlopen(f"https://github.com/{repo}/releases/latest", timeout=30).geturl().rsplit("/", 1)[-1]
if not re.fullmatch(r"v\d+(\.\d+)+", tag):
    sys.exit("no release: " + tag)
text = urllib.request.urlopen(f"https://raw.githubusercontent.com/{repo}/{tag}/install/install.sh", timeout=30).read()
if not text.startswith(b"#!"):
    sys.exit("not a script")
open(sys.argv[1], "wb").write(text)
print("G-Helper", tag)
PY
    SUDO_USER=$user TERM=dumb bash "$d/install.sh" </dev/null || exit 41
    [ -x /opt/ghelper/ghelper ] || exit 41
    echo "@orbit ghelper ok"
fi
if [ -n "$2" ]; then
    echo "@orbit asusctl run"
    case $pm in
        dnf) dnf -y copr enable lukenukem/asus-linux && dnf -y install asusctl ;;
        zypper) zypper -n install asusctl ;;
        pacman) pacman -S --noconfirm asusctl ;;
        *) false ;;
    esac && systemctl enable --now asusd || exit 42
    echo "@orbit asusctl ok"
fi
"""


def remove_package():
    """(rc, output) of removing the gpu-orbit package with the system's package manager; (None, "") when it isn't installed
    as a package (a copy from the repository)."""
    if shutil.which("rpm") and run(["rpm", "-q", "gpu-orbit"], 20)[0] == 0:
        cmd = ["dnf", "-y", "remove", "gpu-orbit"] if shutil.which("dnf") else ["zypper", "-n", "remove", "gpu-orbit"]
    elif shutil.which("dpkg-query") and run(["dpkg-query", "-W", "gpu-orbit"], 20)[0] == 0:
        cmd = ["apt-get", "-y", "remove", "gpu-orbit"]
    elif shutil.which("pacman") and run(["pacman", "-Q", "gpu-orbit"], 20)[0] == 0:
        cmd = ["pacman", "-R", "--noconfirm", "gpu-orbit"]
    else:
        return None, ""
    rc, out = run(["pkexec"] + cmd, 600)
    log("remove package:", rc, out[-600:])
    return rc, out


def plasma_script(js):
    rc, out = run(["gdbus", "call", "--session", "-d", "org.kde.plasmashell", "-o", "/PlasmaShell",
                   "-m", "org.kde.PlasmaShell.evaluateScript", js], 20)
    m = re.match(r"\('(.*)',\)$", out, re.S)
    return rc, (m.group(1) if m else out)


def widget_on_panel():
    rc, out = plasma_script("var r=[]; panels().forEach(function(p){p.widgets().forEach(function(w){r.push(w.type)})}); print(r.join(','))")
    return rc == 0 and PLASMOID_ID in out.split(",")


# ---------------------------------------------------------------- the EFI partition (gpu-orbit-esp, root, socket activated)
def esp_ask(linux=None, confirmed=False):
    import socket
    req = {} if linux is None else {"linux": linux}
    if confirmed:
        req["confirmed"] = True
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as c:
            c.settimeout(25)
            c.connect("/run/gpu-orbit-esp.sock")
            c.sendall((json.dumps(req) + "\n").encode())
            raw = b""
            while not raw.endswith(b"\n"):
                chunk = c.recv(65536)
                if not chunk:
                    break
                raw += chunk
        return json.loads(raw.decode() or "{}")
    except (OSError, ValueError) as e:
        return {"error": str(e)}


def ours_for_windows():
    """linux.json's content: the helper's own code builds it (shared.py), so it is the same object either way."""
    sys.path.insert(0, code_dir())
    import shared
    return shared.Shared().ours()


def arrive(c):
    """The first-login page's choices: where Orbit goes on this desktop, and the same menu as on the other or its own."""
    log("first login here:", json.dumps(c), desktop())
    try:
        if desktop() == "plasma":
            if not widget_on_panel():
                add_widget(c.get("panel"), c.get("place"))
        elif desktop() == "gnome":
            log("gnome extension:", *gnome_extension(True))
            top_bar_place(c.get("place"))
        if c.get("asked"):                              # without another desktop's menu to take over there was no question
            import urllib.request
            url = "http://127.0.0.1:47239/set?syncDesktops=" + ("1&from=" + str(c.get("from", "")) if c.get("sync") else "0")
            with urllib.request.urlopen(url, timeout=10) as r:
                log("same menu:", r.read().decode()[:100])
    except Exception as e:
        log("first login here:", repr(e))


class Setup(QObject):
    changed = Signal()
    told = Signal(str, str)          # part key, state: run | ok | fail
    ended = Signal(str, str)         # "" or an error key, its argument
    dualChanged = Signal()
    addYourselfChanged = Signal()

    def __init__(self, demo, remove):
        super().__init__()
        self.addYourself = False         # Plasma didn't take the widget: the last page says how to add it
        self._panels = []                # [{id, loc, screen, tray}], the best first
        self._demo = demo
        self._remove = remove
        self._strings = load(os.path.join(HERE, "strings.json"), {"codes": ["en"], "names": ["English"], "t": {}})
        extra = load(os.path.join(HERE, "strings-linux.json"), {})
        self._strings["t"].update(extra)
        codes = self._strings["codes"]
        saved = load(CHOICES, {}).get("language", "")
        self._lang = codes.index(saved) if saved in codes else system_language(codes)
        self._dual = {"windows": False, "other": "", "mine": "", "name": "Windows", "waiting": False, "wants": False,
                      "locked": False}
        self._parts = []
        self.look()

    # ---- texts
    @Property(bool, constant=True)
    def savedApps(self):
        """The app updates choice made at the last install (the setup's own name for it), for --only."""
        c = load(CHOICES, {})
        return bool(c.get("appUpdates", c.get("apps", False)))

    @Property("QVariantList", notify=changed)
    def panels(self):
        return self._panels

    @Property(bool, notify=addYourselfChanged)
    def addWidgetYourself(self):
        return self.addYourself

    @Property(bool, notify=addYourselfChanged)
    def relogin(self):
        return getattr(self, "_relogin", False)

    @Property(bool, notify=addYourselfChanged)
    def reloginGhelper(self):
        return getattr(self, "_relogin_ghelper", False)

    @Property("QVariantList", notify=changed)
    def languages(self):
        return self._strings["names"]

    @Property(int, notify=changed)
    def lang(self):
        return self._lang

    @Property(str, notify=changed)
    def langCode(self):
        return self._strings["codes"][self._lang]

    @Slot(int)
    def setLang(self, n):
        self._lang = n
        self._langPicked = True             # saved as this user's language only when picked here
        self.changed.emit()

    @Slot(str, result=str)
    def t(self, key):
        row = self._strings["t"].get(key)
        if not row:
            return key
        return row[self._lang] if self._lang < len(row) and row[self._lang] else row[0]

    @Property(str, constant=True)
    def build(self):
        return ("Orbit Dev " if os.path.expanduser("~") in plasmoid_dir() else "Orbit ") + build_name()

    @Property(str, constant=True)
    def demo(self):
        return self._demo

    @Property(bool, constant=True)
    def removing(self):
        return self._remove

    @Property(str, constant=True)
    def desktopKind(self):
        return desktop()

    # ---- what is here
    def look(self):
        asus = "ASUS" in (open("/sys/class/dmi/id/sys_vendor").read().upper() if os.path.exists("/sys/class/dmi/id/sys_vendor") else "")
        self._asus = asus or bool(self._demo)
        gh = os.path.exists("/opt/ghelper/ghelper") or bool(shutil.which("ghelper"))
        asusctl = shutil.which("asusctl")
        av = run(["asusctl", "--version"], 5)[1].split("\n")[0].split()[-1] if asusctl else ""
        on_panel = widget_on_panel() if desktop() == "plasma" and not self._demo else False
        # the panels to choose from, the likeliest first (the main screen's, with the system tray)
        if self._demo:
            ps = [{"id": 1, "loc": "bottom", "screen": 0, "tray": False, "clock": False, "spacers": 0, "stretch": True},
                  {"id": 2, "loc": "top", "screen": 0, "tray": True, "clock": True, "spacers": 2, "stretch": False},
                  {"id": 3, "loc": "left", "screen": 1, "tray": True, "clock": True, "spacers": 1, "stretch": False}]
        elif desktop() == "plasma":
            try:
                ps = json.loads(plasma_script(PANELS_JS)[1])
            except ValueError:
                ps = []
        elif desktop() == "gnome":              # one bar, always at the top of the main screen
            ps = [{"id": -1, "loc": "top", "screen": 0, "places": list(TOP_BAR)}]
        else:
            ps = []
        self._panels = sorted(ps, key=lambda p: -((2 if p.get("tray") else 0) + (1 if p.get("screen") == 0 else 0)))
        self._parts = [
            {"key": "ghelper", "name": "G-Helper", "state": "here" if gh else "get", "version": ""},
            # where the system can't install asusctl (Debian, Ubuntu), Orbit writes to the keyboard and battery itself (backend.py)
            {"key": "asusctl", "name": "asusctl", "state": "here" if asusctl else "get" if asusctl_installable() else "l.asusctl.direct",
             "version": av if re.match(r"^[\d.]+$", av or "") else ""},
            {"key": "orbit", "name": "Orbit", "state": "included", "version": build_name()},
        ]
        if self._demo:
            self._parts[0]["state"] = self._parts[1]["state"] = "here"
            if os.environ.get("ORBIT_SETUP_DEMO_GET") == "1":          # the demo without G-Helper and asusctl
                self._parts[0]["state"] = self._parts[1]["state"] = "get"
            if os.environ.get("ORBIT_SETUP_DEMO_DIRECT") == "1":       # the demo as Debian or Ubuntu see it
                self._parts[1]["state"] = "l.asusctl.direct"
        # dual boot
        d = self._dual
        if self._demo:
            d.update(windows=self._demo != "single", other="installed" if self._demo == "again" else "", mine="",
                     name="Windows 11" if self._demo == "again" else "Windows", waiting=False,
                     locked=os.environ.get("ORBIT_SETUP_DEMO_LOCKED") == "1")
        else:
            a = esp_ask()
            w = a.get("windows") or {}
            d["windows"] = bool(a.get("esp")) and not a.get("error")
            d["other"] = w.get("state", "") if w.get("state") in ("started", "installed") else ""
            d["name"] = w.get("os") or "Windows"
            note = load(DUAL, {})
            d["mine"] = note.get("state", "") if note.get("state") in ("started", "installed") else ""
            d["wants"] = note.get("wants") is True
            d["waiting"] = os.path.exists("/etc/ghelper/pending-gpu-mode")
            # Linux makes EFI/Orbit only if Windows hasn't, and only once Windows is known to be fully shut down; with
            # BitLocker that can't be read, so the dual boot page asks (gpu-orbit-esp.py takes the answer as "confirmed")
            d["locked"] = d["other"] == "" and d["mine"] == "" and bitlocker()
            log(f"look: ASUS {asus}, desktop {desktop()}, widget on a panel {on_panel}, EFI {a.get('esp') or a.get('error')}, "
                f"Windows {d['other'] or 'nothing'}, ours {d['mine'] or 'nothing'}")
        self.changed.emit()
        self.dualChanged.emit()

    @Property(bool, notify=changed)
    def asus(self):
        return self._asus

    @Property("QVariantList", notify=changed)
    def parts(self):
        return self._parts

    @Property("QVariantMap", notify=dualChanged)
    def dual(self):
        return self._dual

    # ---- the first login to another desktop (--only here; the widget's helper opens it once)
    @Property("QVariantMap", constant=True)
    def here(self):
        """This desktop's name, and the one whose menu it can take over."""
        try:
            d = desks()
            o = d.others()
            now = d.now()
            return {"name": d.name(now) if now else "", "from": o[0] if o else "", "fromName": d.name(o[0]) if o else ""}
        except Exception as e:
            log("desktops:", repr(e))
            return {"name": "", "from": "", "fromName": ""}

    @Slot()
    def seen(self):
        if not self._demo:
            desks().mark()

    @Slot("QVariantMap")
    def arrive(self, c):
        if not self._demo:          # not a daemon thread: it ends even when the window has closed already
            threading.Thread(target=arrive, args=(dict(c),)).start()

    # ---- installing
    @Slot("QVariantMap")
    def install(self, c):
        threading.Thread(target=self._install, args=(dict(c),), daemon=True).start()

    def _install(self, c):
        lang = self._strings["codes"][self._lang]
        log("install:", json.dumps(c), "language", lang)
        if self._demo:
            for k in ("ghelper", "asusctl", "orbit"):
                self.told.emit(k, "run"); time.sleep(1.4); self.told.emit(k, "ok")
            self._relogin_ghelper = os.environ.get("ORBIT_SETUP_DEMO_GET") == "1"
            self._relogin = self._relogin_ghelper or os.environ.get("ORBIT_SETUP_DEMO_RELOGIN") == "1"    # as after a first install on GNOME
            self.addYourselfChanged.emit()
            return self.ended.emit("", "")
        too = bool(c.get("linuxToo")) and self._dual["windows"]
        try:
            # dual boot begins: Windows sees "started" even if something below fails
            if too:
                save(DUAL, {"state": "started", "wants": True})
                err = self._tell_windows(bool(c.get("confirmed")))
                if err:
                    return self.ended.emit("l.err.efi", err)
            # root, once, only for what is missing
            get = [p["key"] for p in self._parts if p["state"] == "get"]
            for k in ("ghelper", "asusctl"):
                if k not in get:
                    self.told.emit(k, "ok")
            if get:
                self.told.emit(get[0], "run")
                err = self._root_parts("ghelper" in get, "asusctl" in get)
                if err:
                    return self.ended.emit(err, "")
            if "ghelper" in get:            # its installer put the user in the input group, which counts from the next login
                self._relogin = self._relogin_ghelper = True
                self.addYourselfChanged.emit()
            # Orbit for this user: the helper, the widget, the choices
            self.told.emit("orbit", "run")
            # into what is there: the settings card keeps its own choices in the same file
            kept = load(CHOICES, {})
            if getattr(self, "_langPicked", False):
                kept["language"] = lang                 # otherwise what was there ("" = the system's) stays
            kept.update({"apps": bool(c.get("apps")), "appUpdates": bool(c.get("apps")), "at": time.time()})
            save(CHOICES, kept)
            inst = os.path.join(code_dir(), "install-autostart.sh")
            rc, out = run(["/bin/bash", inst], 60)
            log("helper:", rc, out[-400:])
            if not self._helper_answers():
                self.told.emit("orbit", "fail")
                return self.ended.emit("err.helper", "")
            # every desktop here gets its own part, whichever this runs on: Plasma the widget, GNOME the top bar, others the tray
            rc, out = panel_route(True, desktop() != "plasma")
            log("tray:", rc, out[-300:])
            if desktop() != "gnome":
                log("gnome extension, for a GNOME session:", *gnome_extension(True))
            if desktop() == "gnome":
                # GNOME finds an extension installed since login only at the next login: say so on the last page
                rc, out = gnome_extension(True)
                rc2, info = run(["gnome-extensions", "info", GNOME_EXT], 20)
                log("gnome extension:", rc, out, info[-200:])
                self._relogin = "ghelper" in get or not re.search(r"\bACTIVE\b", info)
                self.addYourselfChanged.emit()
                top_bar_place(c.get("place"))
            if desktop() == "plasma" and not widget_on_panel():
                add_widget(c.get("panel"), c.get("place"))
                time.sleep(2)
                self.addYourself = not widget_on_panel()       # Install still ends well: the last page says how to add it
                self.addYourselfChanged.emit()
            self.told.emit("orbit", "ok")
            if too:
                save(DUAL, {"state": "installed", "wants": True})
                err = self._tell_windows(bool(c.get("confirmed")))
                if err:
                    return self.ended.emit("l.err.efi", err)
                self._dual["mine"] = "installed"
                self.dualChanged.emit()
            elif self._dual["windows"] and os.path.exists(DUAL):
                save(DUAL, {"state": "installed", "wants": False})
            hide_entry(True)
            try:
                desks().mark()                          # no first-login page on the desktop this was installed from
            except Exception as e:
                log("desktops:", repr(e))
            log("install: done")
            self.ended.emit("", "")
        except Exception as e:                          # anything unforeseen ends as "Setup failed", with the details in the log
            import traceback
            log("install failed:", traceback.format_exc())
            self.ended.emit("err.admin", "")

    def _tell_windows(self, confirmed):
        a = esp_ask(ours_for_windows(), confirmed)
        log("EFI partition:", a.get("error") or "written", "| Windows:", (a.get("windows") or {}).get("state", "nothing"))
        return a.get("error", "")

    def _helper_answers(self):
        import urllib.request
        for _ in range(20):
            try:
                with urllib.request.urlopen("http://127.0.0.1:47239/seen", timeout=2):
                    return True
            except Exception:
                time.sleep(0.5)
        return False

    def _root_parts(self, ghelper, asusctl):
        """The one password prompt: what is missing of G-Helper and asusctl. "" when all went well, or the text that says what didn't."""
        try:
            p = subprocess.Popen(["pkexec", "/bin/sh", "-c", ROOT_PARTS, "sh", "1" if ghelper else "", "1" if asusctl else ""],
                                 stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        except OSError as e:
            log("parts:", repr(e))
            return "err.admin"
        stop = threading.Timer(1800, p.kill)
        stop.start()
        out = []
        for line in p.stdout:
            m = re.match(r"@orbit (ghelper|asusctl) (run|ok)$", line.strip())
            if m:
                self.told.emit(*m.groups())
            else:
                out.append(line)
        rc = p.wait()
        stop.cancel()
        log("parts:", rc, "".join(out)[-3000:])
        if rc == 0:
            return ""
        if rc in (126, 127):
            return "err.declined"
        self.told.emit("asusctl" if rc == 42 else "ghelper", "fail")
        return "l.err.asusctl" if rc == 42 else "l.err.ghelper"

    # ---- removing (this user's part; the package itself goes with the package manager)
    @Slot(bool)
    def remove(self, keep):
        threading.Thread(target=self._removeNow, args=(keep,), daemon=True).start()

    def _removeNow(self, keep):
        log("remove: keep settings", keep)
        if self._demo:
            time.sleep(2); return self.ended.emit("", "")
        try:
            self._removeSteps(keep)
        except Exception:                               # anything unforeseen ends as failed, with the details in the log
            import traceback
            log("remove failed:", traceback.format_exc())
            self.ended.emit("l.err.package", "")

    def _removeSteps(self, keep):
        # The widget goes last of this user's parts: the settings card that opened this setup is in it. (The widget
        # starts the setup as its own systemd unit, so taking the widget away can't stop it either.)
        run(["systemctl", "--user", "disable", "--now", "gpu-orbit-helper.service"], 30)
        unit = os.path.expanduser("~/.config/systemd/user/gpu-orbit-helper.service")
        if os.path.exists(unit):
            os.remove(unit)
            run(["systemctl", "--user", "daemon-reload"], 30)
        if os.path.exists(DUAL):                         # Windows hears that Orbit left: ours is emptied
            note = load(DUAL, {})
            if note.get("state"):
                esp_ask({"wants": False})
            os.remove(DUAL)
        if not keep:
            shutil.rmtree(DATA, ignore_errors=True)
        hide_entry(False)
        panel_route(False)
        gnome_extension(False)
        if desktop() == "plasma":
            rc, out = plasma_script(f"panels().forEach(function(p){{p.widgets().forEach(function(w){{ if (w.type=='{PLASMOID_ID}') w.remove(); }})}})")
            log("widget: removed", rc, out)
        log("remove: this user's part done")
        # then the package, if Orbit came as one: the same password prompt as any other package change
        rc, out = remove_package()
        if rc not in (0, None):
            return self.ended.emit("err.declined" if rc in (126, 127) else "l.err.package", "")
        self.ended.emit("", "")

    @Slot()
    def openLog(self):
        subprocess.Popen(["xdg-open", LOG])


def main():
    args = sys.argv[1:]
    demo = ""
    if "--demo" in args:
        i = args.index("--demo")
        demo = args[i + 1] if i + 1 < len(args) and not args[i + 1].startswith("-") else "on"
    app = QGuiApplication(sys.argv)
    app.setApplicationName("Orbit Setup")
    app.setDesktopFileName("org.oliver.gpuorbit.setup")
    for f in ("GoogleSansFlex.ttf", "MaterialSymbolsRounded.ttf"):
        for d in (os.path.join(SHARE, "fonts"), os.path.join(HERE, "..", "..", "fonts"), os.path.expanduser("~/.local/share/fonts")):
            if os.path.exists(os.path.join(d, f)):
                QFontDatabase.addApplicationFont(os.path.join(d, f))
                break
    s = Setup(demo, "--remove" in args)
    eng = QQmlApplicationEngine()
    eng.rootContext().setContextProperty("setup", s)
    eng.rootContext().setContextProperty("autoPlay", demo == "auto" or "--auto" in args)
    # --page dual: opens on that page (the widget's settings card, to set up dual boot later); GPU_ORBIT_PAGE does the same for tests
    page = args[args.index("--page") + 1] if "--page" in args and args.index("--page") + 1 < len(args) else os.environ.get("GPU_ORBIT_PAGE", "")
    eng.rootContext().setContextProperty("startPage", page)
    # --only dual: that page and its Install alone (the settings card's "Set up"), with this user's saved choices
    eng.rootContext().setContextProperty("onlyPage", args[args.index("--only") + 1] if "--only" in args and args.index("--only") + 1 < len(args) else "")
    eng.warnings.connect(lambda ws: [log("qml:", w.toString()) for w in ws])      # in the setup log, for a report
    eng.load(QUrl.fromLocalFile(os.path.join(HERE, "qml", "Main.qml")))
    if not eng.rootObjects():
        sys.exit(1)
    # test hook: GPU_ORBIT_SHOT="file.png:ms[,file2.png:ms2...]" saves pictures of the window, then quits
    shots = os.environ.get("GPU_ORBIT_SHOT", "")
    if shots:
        from PySide6.QtCore import QTimer
        from PySide6.QtQuick import QQuickWindow
        win = eng.rootObjects()[0]
        qw = win if isinstance(win, QQuickWindow) else None

        def shot(f):
            (qw or win).grabWindow().save(f) if qw else None
        last = 0
        for part in shots.split(","):
            f, ms = part.rsplit(":", 1)
            last = max(last, int(ms))
            QTimer.singleShot(int(ms), lambda f=f: shot(f))
        QTimer.singleShot(last + 300, app.quit)
    sys.exit(app.exec())


if __name__ == "__main__":
    main()

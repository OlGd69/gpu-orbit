#!/usr/bin/env python3
"""GPU Orbit helper (Fedora): the one background process behind the widget.

Runs as the user (systemd user unit gpu-orbit-helper.service, written by install-autostart.sh) and does
all the widget's polling once, however many copies of the widget are on screen:
  - state      every 0.5 s: the |-separated line the widget's handle() reads (21 fields, below)
  - battery    every 2 s:   battery.py's reading
  - menu       every 5 s:   G-Helper's tray menu (ghmenu.py), sooner when asked
  - check      every 0.5 s: a running update check's progress (updates.py writes it)
  - widget     every 5 s: a newer build of the widget in the repo clone to offer (updates.py widget)
  - shared     with each battery reading: battery history, charging speeds and the charge limit shared
               with the Windows side through C: (shared.py)
  - Fn+Esc     listens on the keyboard's ASUS hotkey report and toggles G-Helper's FN-Lock (fnesc.py)
  - device     every 5 s: what this laptop has and the choices kept here (laptop.py): the settings card
  A simulated laptop (sim.py, `linux/orbit.sh simulate <name>`) stands in for this one in all of these, and
  nothing is shared with Windows meanwhile.

The widget reads these over HTTP on 127.0.0.1:PORT (QML's XMLHttpRequest; no process per reading):
  GET /poll?since=N   waits (up to 25 s) until the readings change after N, then
                      {"seq", "state", "battery", "menu", "check", "shared", "widget", "device"}
  GET /set?language=de | appUpdates=1 | orbitUpdates=0 | syncDesktops=1[&from=plasma] | panels=smart
  GET /look?v={...}  the widget's own settings on this desktop (desks.py)
  GET /test?what=menu|settings|edit|orrery  dev channel: toggles the menu, its settings card, edit mode; plays the orrery (where they open, without a click)
  GET /dual?wants=0|1    sharing with Windows off or on, once dual boot is set up here (the settings card's switch)
                      a choice from the settings card (kept in setup.json, which the setup writes too)
  GET /font?file=URL  a font file from the settings card: checked, copied to ~/.local/share/fonts/gpu-orbit
                      -> {"family", "weight"} or {"error"}
  GET /diagnostics    a text about this laptop and the readings, for the settings card's "Copy diagnostics"
  GET /refresh?what=menu|all
                      read now instead of at the next tick (after a click, a retry)
  POST /script {"do": "pick|load|save|run|stop|log|remove|icon|unicon", ...}   the user's own buttons (scripts.py); only from a program
                      of this user, with the header "X-GPU-Orbit: widget"
Nothing here changes a setting of the laptop or G-Helper: /set changes only GPU Orbit's own choices. Bound to 127.0.0.1 only.

  helper.py           run the service
  helper.py state     print one state line (the widget's fallback while the service isn't running)

State line fields:
gfxMode|dgpuStatus|pendAction|pendMode|platformProfile|muxCur|confMode|dgpuDisable|pendingReboot|ghGpuMode|
ghLatchThisBoot|kbdBrightness|ghScheduled|ghMuxNext|nvOnBus|rescanReady|fnLock|ghRunning|ghConfig|
ecoLogoutReady|ecoLogoutResult
"""
import glob, json, os, re, subprocess, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
PORT = 47239
RUN = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "gpu-orbit")
A = "/sys/class/firmware-attributes/asus-armoury/attributes"
NB = "/sys/devices/platform/asus-nb-wmi"
GH = os.path.expanduser("~/.config/ghelper/config.json")


def rd(path, default=""):
    try:
        with open(path) as f:
            return f.read().rstrip("\n")
    except OSError:
        return default


def cfg_value(text, key, chars):
    """What `sed -n 's/.*"key"[^"]*"\\([chars]*\\)".*/\\1/p' | head -n1` gives (first line, last match on it)."""
    rx = re.compile(r'.*"' + key + r'"[^"]*"([' + chars + r']*)"')
    for line in text.splitlines():
        m = rx.match(line)
        if m:
            return m.group(1)
    return ""



UNIT_DIRS = ("/etc/systemd/system", "/usr/lib/systemd/system", "/lib/systemd/system")
LIBEXEC_DIRS = ("/usr/libexec/gpu-orbit", "/usr/lib/gpu-orbit", "/usr/local/lib/gpu-orbit")


def unit_file(name):
    """Where a system unit is installed (the package's, or a copy from before it), or ""."""
    return next((os.path.join(d, name) for d in UNIT_DIRS if os.path.isfile(os.path.join(d, name))), "")


def eco_logout_unit():
    """The unit to start for the Eco logout: the package's gpu-orbit-eco-logout@<you>.service, or the copy from before
    it, or ""."""
    if unit_file("gpu-orbit-eco-logout@.service"):
        import pwd
        return "gpu-orbit-eco-logout@%s.service" % pwd.getpwuid(os.getuid()).pw_name
    return "gpu-orbit-eco-logout.service" if unit_file("gpu-orbit-eco-logout.service") else ""


def eco_logout_script():
    return any(os.path.isfile(os.path.join(d, "gpu-orbit-eco-logout.sh")) for d in LIBEXEC_DIRS)

def ghelper_running():
    for c in glob.glob("/proc/[0-9]*/comm"):
        if rd(c) == "ghelper":
            return True
    return False


def mux_next(lt, mux):
    """The MUX value the firmware will boot with after a MUX write this boot (G-Helper skips writes the
    other way, so its config can name a mode the firmware won't boot): the last real write in the journal.
    Cached until G-Helper's config changes (re-read for 5 s after a change: the log line can land late)."""
    # G-Helper clears its latch when Eco or Standard is picked, but not the write: the firmware still has it pending
    if lt != "1" and mux != "0" and rd(A + "/pending_reboot") != "1":
        return ""
    c = os.path.join(RUN, "muxnext")
    try:
        gm = os.path.getmtime(GH)
    except OSError:
        gm = 0
    try:
        if os.path.getmtime(c) > gm and time.time() - gm > 5:
            return rd(c)
    except OSError:
        pass
    try:
        out = subprocess.run(["journalctl", "--user", "-b", "-t", "ghelper", "-t", "gpu-orbit", "-o", "cat",
                              "--no-pager"], capture_output=True, text=True, timeout=10).stdout
    except (OSError, subprocess.SubprocessError):
        out = ""
    mn = ""
    for line in out.splitlines():
        m = re.search(r"gpu_mux_mode/current_value\) = ([01])$", line)
        if m:
            mn = m.group(1)
    os.makedirs(RUN, exist_ok=True)
    with open(c, "w") as f:
        f.write(mn)
    return mn


def state_line():
    import sim
    if sim.name():
        return sim.state_line()
    # dGPU power state from the kernel ("off" when the card is off the bus)
    st = "off"
    nv = "0"
    for d in sorted(glob.glob("/sys/bus/pci/devices/*")):
        if rd(d + "/vendor") != "0x10de":
            continue
        nv = "1"
        if rd(d + "/class").startswith("0x03") and st == "off":
            st = rd(d + "/power/runtime_status")
    have_gh = os.path.isfile(GH)
    g = pa = pm = ""
    if not have_gh:            # supergfxd only matters without G-Helper
        def sg(flag):
            try:
                return subprocess.run(["supergfxctl", flag], capture_output=True, text=True, timeout=3).stdout.strip()
            except (OSError, subprocess.SubprocessError):
                return ""
        g, pa, pm = sg("-g"), sg("-p"), sg("-P")
    pp = rd("/sys/firmware/acpi/platform_profile")
    mux = rd(A + "/gpu_mux_mode/current_value", None)
    if mux is None:
        mux = rd(NB + "/gpu_mux_mode")
    conf = cfg_value(rd("/etc/supergfxd.conf"), "mode", "A-Za-z")
    dd = rd(A + "/dgpu_disable/current_value", None)
    if dd is None:
        dd = rd(NB + "/dgpu_disable")
    pr = rd(A + "/pending_reboot")
    ghtext = rd(GH)
    gh = cfg_value(ghtext, "gpu_mode", "A-Za-z")
    latch = cfg_value(ghtext, "mux_zero_latched_boot_id", "0-9a-f-")
    lt = "1" if latch and latch == rd("/proc/sys/kernel/random/boot_id") else "0"
    kb = rd("/sys/class/leds/asus::kbd_backlight/brightness")
    sched = re.sub(r"\s", "", rd("/etc/ghelper/pending-gpu-mode"))
    mn = mux_next(lt, mux)
    rs = "1" if unit_file("gpu-orbit-pci-rescan.service") else "0"
    fl = rd(os.path.join(RUN, "fnlock"))
    run = "1" if ghelper_running() else "0"
    cfg = "1" if os.access(GH, os.R_OK) and '"gpu_mode"' in ghtext else "0"
    # can a logout apply Eco? "ok", or why not
    if not eco_logout_unit():
        el = "unit"
    elif not eco_logout_script():
        el = "script"
    elif not os.access("/usr/local/lib/ghelper/gpu-helper", os.X_OK):
        el = "helper"
    elif mux == "0":
        el = "ultimate"
    elif sched and not (os.path.isfile("/etc/udev/rules.d/50-ghelper-remove-dgpu.rules")
                        and os.path.isfile("/etc/modprobe.d/ghelper-gpu-block.conf")):
        el = "block"
    else:
        el = "ok"
    er = rd("/run/gpu-orbit-eco-logout.result").replace("|", "/")
    return "|".join([g, st, pa, pm, pp, mux, conf, dd, pr, gh, lt, kb, sched, mn, nv, rs, fl, run, cfg,
                     el, er])


def widget_offer():
    """The widget's own update: the repo clone's newer build (dev, updates.py widget) or a GitHub release (packaged
    builds, releases.py): {"have", "new" (or ""), "result", "release"}."""
    import laptop, releases, sim, updates
    if laptop.channel() != "dev":
        return releases.offer(laptop.prefs()["orbitUpdates"] and not sim.name())
    src = updates.widget_source()
    new, have = updates.widget_build(src), updates.widget_build(updates.INSTALLED)
    return {"have": updates.build_name(have) if have else "",
            "new": updates.build_name(new) if new and have and new > have else "",
            "result": updates.load(updates.WIDGET_RESULT, None)}


class Hub:
    def __init__(self):
        self.cv = threading.Condition()
        self.seq = 0
        self.data = {"state": "", "battery": None, "menu": None, "check": None, "shared": None, "widget": None,
                     "device": None, "copies": None, "scripts": None}
        self.copies = {}                 # id -> [screen, polls waiting now, when the last one ended, edge, screen's name]
        self.last_poll = 0.0             # when a widget last asked for readings (the widget update's check)
        self.want = set()

    def put(self, key, value):
        with self.cv:
            if self.data.get(key) != value:
                self.data[key] = value
                self.seq += 1
                self.cv.notify_all()

    def copy(self, cid, screen, by, edge="", name=""):
        """A copy of the widget starts (+1) or ends (-1) a poll, or is gone (0). One of them leads: it alone drives the
        keyboard and writes what G-Helper skipped. That is the one on the lowest screen, then the lowest id (the oldest).
        all: [id, screen, edge, screen's name] of each, for which of them to show (main.qml)."""
        with self.cv:
            now = time.monotonic()
            if by == 0:
                self.copies.pop(cid, None)
            elif by > 0 or cid in self.copies:           # (the last answer to one that is gone doesn't bring it back)
                c = self.copies.setdefault(cid, [screen, 0, now, edge, name])
                c[:] = [screen, max(0, c[1] + by), now, edge, name]
            self.copies = {k: v for k, v in self.copies.items() if v[1] or now - v[2] < 5}
            order = sorted(self.copies, key=lambda k: (self.copies[k][0] < 0, self.copies[k][0], k))
            v = {"lead": order[0] if order else "", "n": len(order),
                 "all": [[k, self.copies[k][0], self.copies[k][3], self.copies[k][4]] for k in order]}
        self.put("copies", v)

    def snapshot(self, since, wait):
        with self.cv:
            if self.seq <= since:
                self.cv.wait_for(lambda: self.seq > since, timeout=wait)
            return dict(self.data, seq=self.seq)

    def ask(self, what):
        with self.cv:
            self.want |= {"menu", "battery", "state"} if what == "all" else {what}
            self.cv.notify_all()


HUB = Hub()
SHARE = [None]          # the sharing object, for /dual
OWN = [None]            # the user's own buttons (scripts.py), for /script


def log(*a):
    print(*a, flush=True)


def poller():
    import battery, cooling, ghmenu, laptop, shared, sim
    share = shared.Shared()
    SHARE[0] = share
    nxt = {"state": 0.0, "battery": 0.0, "menu": 0.0}
    every = {"state": 0.5, "battery": 2.0, "menu": 5.0}
    fails = {}
    last_battery = [None]
    while True:
        now = time.monotonic()
        with HUB.cv:
            asked, HUB.want = HUB.want, set()
        for k in ("state", "battery", "menu"):
            if now < nxt[k] and k not in asked:
                continue
            nxt[k] = now + every[k]
            try:
                if k == "state":
                    v = state_line()
                    if not sim.name():
                        try:
                            share.gpu_tick(v, v.split("|")[17] == "1")
                            v += "|" + ("quiet" if share.gpu_quiet else "")
                        except Exception as e:
                            log("sharing the GPU mode failed:", repr(e))
                            v += "|"
                        v += "|" + cooling.FAULT[0]
                    else:
                        v += "||" + sim.cooling()
                    # a running update check's progress (updates.py writes it; gone when it's done)
                    try:
                        with open(os.path.join(RUN, "updates-check-progress.json")) as f:
                            c = json.load(f)
                        if time.time() - c.get("t", 0) > 600:
                            c = None            # left behind by a check that died
                    except (OSError, ValueError):
                        c = None
                    HUB.put("check", c)
                elif k == "battery":
                    if sim.name():
                        v = sim.battery()
                        HUB.put("battery", v)
                        HUB.put("shared", None)  # nothing simulated goes to Windows
                        fails.pop(k, None)
                        continue
                    v = battery.reading()
                    last_battery[0] = v
                    try:
                        s = HUB.data["state"].split("|")            # the graphics card's fan has to answer only while the card is on
                        cooling.poll(len(s) > 14 and s[14] == "1" and s[7] != "1", log)
                    except Exception as e:
                        log("cooling:", repr(e))
                    if "battery" in asked:
                        share.next_try = 0       # asked to read again: try the Windows disk at once too
                    try:
                        share.tick(v)            # the Windows side: history, speeds, the charge limit (off: shared.py says so)
                    except Exception as e:
                        log("sharing with Windows failed:", repr(e))
                    HUB.put("shared", share.status)
                else:
                    v = ghmenu.listing()
                    try:
                        HUB.put("widget", widget_offer())
                    except Exception as e:
                        log("widget offer:", repr(e))
                    try:
                        HUB.put("device", laptop.record(sim.battery() if sim.name() else last_battery[0], v))
                    except Exception as e:
                        log("device record:", repr(e))
                fails.pop(k, None)
            except Exception as e:             # a reading that fails shows as failed, never stops the rest
                if k not in fails:
                    log(k, "reading failed:", repr(e))
                fails[k] = True
                v = None if k != "state" else ""
            HUB.put(k, v)
        with HUB.cv:
            HUB.cv.wait_for(lambda: HUB.want, timeout=max(0.05, min(nxt.values()) - time.monotonic()))


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def reply(self, obj):
        body = json.dumps(obj).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        try:
            self.end_headers()
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass                     # the widget went away mid-poll (Plasma restarting): nothing to tell

    def do_POST(self):
        """/script: the user's own buttons. They run things, so only the widget may ask: a program of this very user (looked up
        from the connection, as others on the laptop reach this port too), and no web page (those can't send the header)."""
        try:
            n = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            n = -1
        if self.path != "/script" or self.headers.get("X-GPU-Orbit") != "widget" or self.headers.get("Origin") or not 0 < n <= 65536 \
                or not same_user(self.client_address[1], self.server.server_address[1]):
            return self.send_error(403)
        try:
            q = json.loads(self.rfile.read(n))
            out = OWN[0].ask(q) if OWN[0] and isinstance(q, dict) else {"error": "Couldn\u2019t add it"}
        except Exception as e:
            log("scripts:", repr(e))
            out = {"error": "Couldn\u2019t add it"}
        self.reply(out)

    def do_GET(self):
        u = urlparse(self.path)
        q = parse_qs(u.query, keep_blank_values=True)      # language= is "the same as the system"
        if u.path == "/seen":
            self.reply({"lastPoll": HUB.last_poll})
        elif u.path == "/poll":
            HUB.last_poll = time.time()
            try:
                since = int(q.get("since", ["-1"])[0])
            except ValueError:
                since = -1
            cid = q.get("id", [""])[0][:40]
            try:
                screen = max(-1, int(q.get("screen", ["0"])[0]))    # -1: its screen is unplugged
            except ValueError:
                screen = 0
            edge, on = q.get("edge", [""])[0][:10], q.get("on", [""])[0][:40]
            if cid:
                HUB.copy(cid, screen, 1, edge, on)
            try:
                out = HUB.snapshot(since, 25)
            finally:
                if cid:
                    HUB.copy(cid, screen, -1, edge, on)
            self.reply(out)
        elif u.path == "/set":
            import laptop
            import desks
            # sharing the look between desktops also says whose look it is (from=plasma: that one's, else this one's)
            src = q.pop("from", [""])[0]
            ok = all(desks.sync(v[0] in ("1", "true", "on"), src) if k == "syncDesktops" else laptop.set_pref(k, v[0])
                     for k, v in q.items()) and bool(q)
            HUB.ask("menu")                      # the device record carries the choices: read it again now
            self.reply({"ok": ok})
        elif u.path == "/gone":                  # panels.py took this copy out
            HUB.copy(q.get("id", [""])[0][:40], 0, 0)
            self.reply({"ok": True})
        elif u.path == "/look":                  # the widget's own settings on this desktop (desks.py)
            import desks
            try:
                ok = desks.report(json.loads(q.get("v", [""])[0]))
            except ValueError:
                ok = False
            HUB.ask("menu")
            self.reply({"ok": ok})
        elif u.path == "/dual":
            ok = SHARE[0] is not None and SHARE[0].set_wants(q.get("wants", ["1"])[0] in ("1", "true", "on"))
            HUB.ask("battery")                   # the next reading sends it to Windows
            self.reply({"ok": bool(ok)})
        elif u.path == "/font":
            self.reply(import_font(q.get("file", [""])[0]))
        elif u.path == "/diagnostics":
            self.reply({"text": diagnostics()})
        elif u.path == "/test":
            # testing on the dev channel only (the widget ignores it on the others): open or close the menu without a click
            HUB.put("test", {"menu": time.time(), "what": q.get("what", ["menu"])[0]})
            self.reply({"ok": True})
        elif u.path == "/refresh":
            what = q.get("what", ["all"])[0]
            if what in ("menu", "battery", "state", "all"):
                HUB.ask(what)
            self.reply({"ok": True})
        else:
            self.send_error(404)


def same_user(port, to):
    """Does the other end of a connection from 127.0.0.1:port belong to this user? (the kernel's own table)"""
    try:
        with open("/proc/net/tcp") as f:
            for line in f.readlines()[1:]:
                c = line.split()
                if c[1] == f"0100007F:{port:04X}" and c[2] == f"0100007F:{to:04X}":
                    return int(c[7]) == os.getuid()
    except (OSError, ValueError, IndexError):
        pass
    return False


def import_font(url):
    """A font file for the label and menu: said back as its family and weight, or why it can't be used."""
    import shutil
    from urllib.parse import unquote
    path = unquote(url[7:]) if url.startswith("file://") else url
    try:
        size = os.path.getsize(path)
    except OSError:
        return {"error": "Couldn\u2019t use that font"}
    if size > 30 * 1024 * 1024:
        return {"error": "That file is too big"}
    try:
        out = subprocess.run(["fc-scan", "--format", "%{family[0]}|%{weight}\n", path], capture_output=True,
                             text=True, timeout=10).stdout.splitlines()
    except (OSError, subprocess.SubprocessError):
        out = []
    if not out or not out[0].split("|")[0]:
        return {"error": "That file isn\u2019t a font"}
    family, w = out[0].split("|", 1)
    # fontconfig's weights: 80 regular, 100 medium, 180 semibold, 200 bold
    try:
        fw = float(w.strip("[]").split()[0])
    except (ValueError, IndexError):
        fw = 80
    weight = 700 if fw >= 195 else 600 if fw >= 170 else 500 if fw >= 95 else 400
    dest = os.path.expanduser("~/.local/share/fonts/gpu-orbit")
    try:
        os.makedirs(dest, exist_ok=True)
        shutil.copyfile(path, os.path.join(dest, os.path.basename(path)))
        subprocess.run(["fc-cache", "-f", dest], capture_output=True, timeout=30)
    except (OSError, subprocess.SubprocessError):
        return {"error": "Couldn\u2019t use that font"}
    log("font imported:", family, weight)
    return {"family": family, "weight": weight, "file": os.path.join(dest, os.path.basename(path))}


def diagnostics():
    """What someone helping would ask for first: the laptop, the versions and the latest readings."""
    import cooling, platform
    d = HUB.data
    dev = d.get("device") or {}
    lines = ["GPU Orbit " + dev.get("helper", "") + (" (" + dev["channel"] + ")" if dev.get("channel") else ""),
             "Laptop: " + dev.get("model", "") + (" (simulated: " + dev["sim"] + ")" if dev.get("sim") else ""),
             "System: " + dev.get("os", "") + ", kernel " + platform.release(),
             "Desktop: " + os.environ.get("XDG_CURRENT_DESKTOP", "") + " " + os.environ.get("KDE_SESSION_VERSION", ""),
             "Device: " + json.dumps({k: v for k, v in dev.items() if k not in ("prefs",)}),
             "Choices: " + json.dumps(dev.get("prefs", {})),
             "State: " + str(d.get("state")),
             "Cooling: EC %s, fans %s %s, processor %s" % cooling.readings(),
             "Own buttons: " + (OWN[0].summary() if OWN[0] else "none"),
             "Battery: " + json.dumps(d.get("battery")),
             "Menu: " + ", ".join(i["label"] for i in ((d.get("menu") or {}).get("items") or []) if not i.get("sep")),
             "Shared: " + json.dumps(d.get("shared"))]
    return "\n".join(lines)


def release_checker():
    """Once a day, for the packaged builds with Orbit updates on (releases.py)."""
    import laptop, releases, sim
    time.sleep(180)
    while True:
        wait = 24 * 3600
        try:
            if laptop.channel() != "dev" and laptop.prefs()["orbitUpdates"] and not sim.name() and releases.due():
                releases.check()
                HUB.ask("menu")
        except Exception as e:
            log("release check failed:", repr(e))
            wait = 3600
        time.sleep(min(wait, 3600))


def fn_listener():
    import fnesc
    while True:
        try:
            fnesc.main(lambda: HUB.ask("state"))
        except Exception as e:
            log("Fn+Esc listener stopped:", repr(e))
            time.sleep(5)


def first_login():
    """Orbit Setup's page for a desktop it hasn't been on (where it goes, the same menu or not): once, after login."""
    import desks, laptop, sim
    time.sleep(8)                            # the panel first
    try:
        if sim.name() or not desks.new_here():
            return
        import shutil
        exe = shutil.which("orbit-setup")
        dev = os.path.expanduser("~/dev/ASUSOrbit/linux/setup/orbit_setup.py")
        if os.path.exists(dev) and (not exe or laptop.channel() == "dev"):
            exe = None                       # a dev copy opens the repository's
        elif not exe:
            return
        env = [f"--setenv={v}" for v in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "XDG_CURRENT_DESKTOP", "XDG_SESSION_TYPE")
               if os.environ.get(v)]
        cmd = ["systemd-run", "--user", "--collect", "--quiet"] + env + ([exe] if exe else ["/usr/bin/python3", "-I", dev]) + ["--only", "here"]
        rc = subprocess.run(cmd, capture_output=True, text=True, timeout=20)
        log(f"first login to {desks.now()}: its page", "opened" if rc.returncode == 0 else rc.stderr.strip())
    except Exception as e:
        log("first login page:", repr(e))


def main():
    ThreadingHTTPServer.daemon_threads = True
    ThreadingHTTPServer.allow_reuse_address = True
    srv = ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
    import scripts
    OWN[0] = scripts.Scripts(lambda v: HUB.put("scripts", v))
    HUB.put("scripts", OWN[0].latest())
    threading.Thread(target=poller, daemon=True, name="poller").start()
    threading.Thread(target=fn_listener, daemon=True, name="fnesc").start()
    threading.Thread(target=release_checker, daemon=True, name="releases").start()
    threading.Thread(target=first_login, daemon=True, name="desktop").start()
    log(f"serving on 127.0.0.1:{PORT}")
    srv.serve_forever()


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "state":
        print(state_line())
    else:
        main()

#!/usr/bin/env python3
"""What GPU Orbit shares with its Windows side, through a folder on the Windows disk (C:).

Windows can't read Fedora's disk, so the shared files live on C: in
Users/<user>/AppData/Local/gpu-orbit/ (Windows helper: LimitSync.cs and FedoraBattery.cs). Each system writes only its own files there and reads the other's:
  Windows writes battery-history.json, battery-curve.json      (we only read them)
  we write       battery-history-fedora.json, battery-curve-fedora.json (Windows only reads them)
  both write     charge-limit.json {"limit": 40..100, "rev": n, "by": "windows"|"fedora"}

Runs inside the helper (helper.py), on the same thread as battery.py's reading, so nothing here races
battery.py over its files. Never waits on the disk and never fails the rest: without C: everything
works as before, and a limit changed meanwhile is written once C: is back.

Writes go only to a read-write mount (checked each time), to a temporary file next to the target, then a
rename. C: is mounted from fstab (ntfs-3g, nofail); ntfs-3g won't
mount C: read-write while Windows is hibernated or left it unclean, so sharing pauses then.
"""
import glob, json, os, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.expanduser("~/.local/share/gpu-orbit")
HISTORY = os.path.join(DATA, "battery-history.json")
CURVE = os.path.join(DATA, "battery-curve.json")
MINE = os.path.join(DATA, "shared.json")          # {"limitRev", "limit", "unsent", "unsentSince", "gpu", "gpuRev", "gpuGh"}
DUAL = os.path.join(DATA, "dual-boot-linux.json")  # the installer's note: {"state": "started"|"installed", "wants": bool}
ESP_SOCK = "/run/gpu-orbit-esp.sock"
GHELPER = os.path.expanduser("~/.config/ghelper/config.json")
EXPORT_EVERY = 600


def log(*a):
    print("shared:", *a, flush=True)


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


def ntfs_mounts():
    """(mount point, read-write) of every NTFS mount."""
    out = []
    try:
        with open("/proc/self/mounts") as f:
            for line in f:
                dev, mnt, fs, opts = line.split()[:4]
                if fs in ("fuseblk", "ntfs", "ntfs3") and dev.startswith("/dev/"):
                    out.append((mnt.replace("\\040", " "), "rw" in opts.split(",")))
    except OSError:
        pass
    return out


def folder():
    """(path of the shared folder, writable) or (None, False)."""
    for mnt, rw in ntfs_mounts():
        for d in sorted(glob.glob(os.path.join(mnt, "Users", "*", "AppData", "Local", "gpu-orbit"))):
            if os.path.exists(os.path.join(d, "charge-limit.json")) or os.path.exists(os.path.join(d, "battery-history.json")):
                return d, rw and os.access(d, os.W_OK)
    return None, False


def write_there(d, name, obj):
    tmp = os.path.join(d, name + ".fedora-tmp")
    with open(tmp, "w") as f:
        json.dump(obj, f, separators=(",", ":"))
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, os.path.join(d, name))


def os_name():
    """The distribution's own name (NAME in os-release), as Windows shows it: letters, digits, space and . + -."""
    import re
    try:
        for line in open("/etc/os-release"):
            if line.startswith("NAME="):
                n = re.sub(r"[^A-Za-z0-9 .+-]", "", line[5:].strip().strip('"'))[:40].strip()
                return n or "Linux"
    except OSError:
        pass
    return "Linux"


def orbit_version():
    m = load(os.path.join(HERE, "..", "..", "metadata.json"), {})
    return (m.get("KPlugin") or {}).get("Version", "0.0")


class Shared:
    def __init__(self):
        self.mine = load(MINE, {})
        self.imported = False          # this login's import from Windows done
        self.exported = {}             # name -> what we last wrote
        self.next_export = 0.0
        self.next_try = 0.0
        self.applying = False          # limit.py running for a limit taken over from Windows
        self.applied = None            # (limit, rev) taken over: the next reading showing it isn't our change
        self.status = {"ok": False, "unsent": False}
        self.esp_busy = self.esp_seen = self.esp_in_use = False
        self.esp_at = self.esp_changed = 0.0
        self.esp_told, self.esp_quick, self.esp_err = None, None, ""
        self.esp_windows, self.esp_status = None, None
        self.esp_limit_rev = 0
        self.esp_old = False
        import gpusync
        self.gpu = gpusync.GpuSync(self.mine, self.keep, log)
        self.gpu_auto, self.gpu_mtime = False, None
        self.gpu_from = time.monotonic()

    def keep(self):
        try:
            save(MINE, self.mine)
        except OSError:
            pass

    # ------------------------------------------------------------ battery history and speeds
    def import_battery(self, d):
        win = load(os.path.join(d, "battery-history.json"), {})
        conv = {}
        for src, buckets in ((load(os.path.join(d, "battery-curve.json"), {}).get("Charge")) or {}).items():
            for pct, b in (buckets or {}).items():
                try:
                    conv.setdefault(src, {})[pct] = [float(b["W"]), int(b["N"])]
                except (KeyError, TypeError, ValueError):
                    continue
        self.merge(win, conv)

    def merge(self, win, wcharge):
        """Windows' battery history and charging speeds into ours. win: {"YYYY-MM-DD": mWh, "design": mWh};
        wcharge: {"adapter"|"usbc": {"62": [W, N]}}."""
        hist = load(HISTORY, {})
        design = hist.get("design") or win.get("design") or 0
        added = 0
        for k, v in win.items():
            if k == "design" or k in hist or not isinstance(v, (int, float)):
                continue
            if design and not (0.2 * design <= v <= 1.3 * design):
                continue
            hist[k] = v
            added += 1
        if added:
            save(HISTORY, hist)
        curve = load(CURVE, {"charge": {}, "discharge": 0.0})
        took = 0
        for src, buckets in (wcharge or {}).items():
            mineb = curve.setdefault("charge", {}).setdefault(src, {})
            for pct, b in (buckets or {}).items():
                try:
                    w, n = float(b[0]), int(b[1])
                except (IndexError, TypeError, ValueError):
                    continue
                have = mineb.get(pct)
                if have and have[1] >= 3:
                    continue                       # learned here: ours stands
                mineb[pct] = [w, min(n, 10)]       # lightly learned, so our own readings soon take over
                took += 1
        if took:
            save(CURVE, curve)
        log(f"from Windows: {added} days of capacity, {took} charging speeds")

    def export_battery(self, d, now):
        if now < self.next_export:
            return
        self.next_export = now + EXPORT_EVERY
        for name, src in (("battery-history-fedora.json", HISTORY), ("battery-curve-fedora.json", CURVE)):
            obj = load(src, None)
            if obj is None or self.exported.get(name) == obj:
                continue
            write_there(d, name, obj)
            self.exported[name] = obj

    # ------------------------------------------------------------ the charge limit
    def take_over(self, d, cur):
        f = load(os.path.join(d, "charge-limit.json"), {})
        self.take_limit(f.get("limit"), f.get("rev"), cur)

    def take_limit(self, lim, rev, cur):
        """Windows' limit, if its rev is newer than the last one in force here."""
        try:
            lim, rev = int(lim), int(rev)
        except (TypeError, ValueError):
            return
        if not 40 <= lim <= 100 or rev <= self.mine.get("limitRev", 0):
            return
        if lim == cur:
            self.mine.update(limitRev=rev, limit=cur)
            self.keep()
            return
        # apply it the usual way (asusd + G-Helper's charge_limit); keep the rev only once it's in force
        self.applying = True
        self.applied = (lim, rev, time.monotonic() + 40)

        def go():
            try:
                r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "limit.py"), str(lim)],
                                   capture_output=True, text=True, timeout=30)
                out = (r.stdout or r.stderr).strip()
            except (OSError, subprocess.SubprocessError) as e:
                out = f"failed {lim} {e}"
            log(f"limit {lim} from Windows (rev {rev}):", out)
            if out.startswith("ok"):
                self.mine.update(limitRev=rev, limit=lim)
                self.keep()
                # the battery may still read the old limit for a moment: that isn't a change made here
                self.applied = (lim, rev, time.monotonic() + 10)
            else:
                self.applied = None
            self.applying = False
        threading.Thread(target=go, daemon=True).start()

    def send_limit(self, d, rw, lim):
        """Our limit changed: tell Windows (rev one past the highest seen)."""
        if d and rw:
            f = load(os.path.join(d, "charge-limit.json"), {})
            try:
                frev = int(f.get("rev", 0))
            except (TypeError, ValueError):
                frev = 0
            rev = max(frev, self.mine.get("limitRev", 0)) + 1
            try:
                write_there(d, "charge-limit.json", {"limit": lim, "rev": rev, "by": "fedora"})
                self.mine.update(limitRev=rev, limit=lim, unsent=False, unsentSince=0)
                self.keep()
                log(f"limit {lim} sent to Windows (rev {rev})")
                return
            except OSError as e:
                log("can't write the limit:", e)
        if not self.mine.get("unsent"):
            self.mine.update(unsent=True, unsentSince=time.time())
        self.mine["limit"] = lim
        self.keep()

    # ------------------------------------------------------------ the EFI partition (replaces C:)
    # A root service writes EFI/Orbit/linux.json and reads windows.json (system/gpu-orbit-esp.py, through
    # /run/gpu-orbit-esp.sock). Until the installer has begun dual boot setup (DUAL, its note) we only read:
    # nothing is written to the EFI partition before that. Once Windows answers there, C: is no longer used.
    def esp_ask(self, linux=None, wait=20):
        """One request; the answer dict, or {"error": ...}. Called in a thread: never holds up the poller."""
        import socket
        req = {} if linux is None else {"linux": linux}
        try:
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as c:
                c.settimeout(wait)
                c.connect(ESP_SOCK)
                c.sendall((json.dumps(req, separators=(",", ":")) + "\n").encode())
                raw = b""
                while not raw.endswith(b"\n"):
                    chunk = c.recv(65536)
                    if not chunk:
                        break
                    raw += chunk
            return json.loads(raw.decode() or "{}")
        except (OSError, ValueError) as e:
            return {"error": str(e)}

    def ours(self):
        """What linux.json says (the fields Windows takes; see Share.cs)."""
        note = load(DUAL, {})
        o = {"os": os_name(), "wants": note.get("wants") is True, "orbit": orbit_version()}
        if note.get("state") in ("started", "installed"):
            o["state"] = note["state"]
        if note and note.get("wants") is False:        # sharing switched off: Windows hears only that
            return o
        if isinstance(self.mine.get("limit"), int) and 40 <= self.mine["limit"] <= 100:
            o["limit"], o["rev"] = self.mine["limit"], int(self.mine.get("limitRev", 0))
        if self.mine.get("gpu") in ("eco", "hybrid") and self.gpu.rev() > 0:
            o["gpu"], o["gpuRev"] = self.mine["gpu"], self.gpu.rev()
        o["history"] = {k: int(v) for k, v in load(HISTORY, {}).items() if isinstance(v, (int, float))}
        ch = load(CURVE, {}).get("charge") or {}
        o["charge"] = {src: {p: [round(b[0], 2), int(b[1])] for p, b in (ch.get(src) or {}).items()
                             if isinstance(b, list) and len(b) == 2} for src in ("adapter", "usbc")}
        return o

    def esp_due(self, now):
        """What to write now (our object), or None. The GPU mode at once (a restart may follow), the limit and the setup's
        state within seconds, the rest every 30 min."""
        if not os.path.exists(DUAL):
            return None
        o = self.ours()
        if o == self.esp_told:
            self.esp_changed = 0.0
            return None
        resting = self.esp_err and now - self.esp_at < 30      # it just failed: not again at once
        if self.esp_told is not None and not resting and (o.get("gpu"), o.get("gpuRev")) != (self.esp_told.get("gpu"), self.esp_told.get("gpuRev")):
            return o
        quick = (o.get("limit"), o.get("rev"), o.get("state"), o.get("wants"))
        if quick != self.esp_quick:
            if not self.esp_changed:
                self.esp_changed = now
            return o if now - self.esp_changed >= 5 else None
        return o if now - self.esp_at >= 1800 else None

    def esp_tick(self, now):
        """Every battery reading while the root service is installed. True while the EFI route is in use."""
        if self.esp_busy:
            return self.esp_in_use
        want = self.esp_due(now)
        if want is None and self.esp_seen and now - self.esp_at < 1800:
            return self.esp_in_use
        self.esp_busy = True

        def go():
            try:
                a = self.esp_ask(want)
                self.esp_at = time.monotonic()
                err = a.get("error") or ""
                w = a.get("windows")
                self.esp_status = {"ok": not err, "error": err, "esp": a.get("esp", ""),
                                   "windows": {k: w.get(k) for k in ("os", "state", "wants", "orbit")} if w else None,
                                   "linux": {k: (a.get("linux") or {}).get(k) for k in ("state", "wants")} if a.get("linux") else None}
                if err:
                    if err != self.esp_err:
                        log("EFI partition:", err)
                    self.esp_err = err
                    return
                self.esp_err = ""
                if want is not None:
                    self.esp_told, self.esp_changed = want, 0.0
                    self.esp_quick = (want.get("limit"), want.get("rev"), want.get("state"), want.get("wants"))
                    log(f"EFI partition: told Windows (limit {want.get('limit')}, rev {want.get('rev')}, GPU mode {want.get('gpu', 'none')}, "
                        f"change {want.get('gpuRev', 0)}, {want.get('state', 'no setup state')})")
                    if "gpu" in want and a.get("knows") != "gpu" and not self.esp_old:
                        self.esp_old = True
                        log("EFI partition: the root service is from an older Orbit and leaves the GPU mode out: update the package")
                if w:
                    if not self.esp_in_use:
                        log(f"EFI partition: Windows is there ({w.get('os', '?')} {w.get('state', '')}); C: is no longer used")
                        self.merge(w.get("history") or {}, w.get("charge") or {})
                    self.esp_in_use = True
                    self.esp_windows = w
                self.esp_seen = True
            finally:
                self.esp_busy = False
        threading.Thread(target=go, daemon=True).start()
        return self.esp_in_use

    def gpu_tick(self, state, ghelper):
        """Every state reading (0.5 s): the GPU mode picked last, for Windows and from it (gpusync.py). state: helper.py's line."""
        import gpusync
        self.gpu_quiet = False
        if not os.path.exists(ESP_SOCK) or not os.path.exists(DUAL):
            return
        p = state.split("|")
        if len(p) < 15 or p[5] not in ("0", "1"):
            return                                       # no MUX reading: not a laptop this can judge
        now = time.monotonic()
        try:
            m = os.stat(GHELPER).st_mtime_ns
            if m != self.gpu_mtime:
                with open(GHELPER) as f:
                    j = json.load(f)
                self.gpu_auto = j.get("gpu_auto") in (1, "1", True) or str(j.get("gpu_mode")).lower() == "optimized"
                self.gpu_mtime = m
        except (OSError, ValueError, AttributeError):
            return
        sharing = load(DUAL, {}).get("wants", True) is not False
        w = self.esp_windows or {}
        theirs = (w["gpu"], w["gpuRev"]) if sharing and w.get("gpu") in ("eco", "hybrid") and isinstance(w.get("gpuRev"), int) else None
        settled = self.esp_seen or bool(self.esp_err) or now - self.gpu_from > 60
        before = (self.mine.get("gpu"), self.mine.get("gpuRev"))
        ask = self.gpu.tick(gpusync.running(p[5], p[7], p[14] == "1"), gpusync.mode_of(p[9]), p[12] in ("eco", "1"), p[13],
                            self.gpu_auto, ghelper, settled, theirs, now)
        self.gpu_quiet = self.gpu.quiet
        if ask:
            threading.Thread(target=self.gpu_ask, args=(ask,), daemon=True).start()
        due = self.esp_told is not None and sharing and (self.mine.get("gpu") or None, self.gpu.rev() if self.mine.get("gpu") else None) \
            != (self.esp_told.get("gpu"), self.esp_told.get("gpuRev"))
        if (before != (self.mine.get("gpu"), self.mine.get("gpuRev")) or due) and now - self.gpu_sent >= 2:
            self.gpu_sent = now
            self.esp_tick(now)                           # not with the next battery reading: a restart may be seconds away

    gpu_sent = 0.0
    gpu_quiet = False              # said to the widget with the state: no word about G-Helper's scheduled Eco for now

    def gpu_ask(self, mode):
        """G-Helper's own menu entry for the mode, as a click in our menu."""
        start = "GPU: Eco" if mode == "eco" else "GPU: Standard"
        try:
            tool = [sys.executable, os.path.join(HERE, "ghmenu.py")]
            r = subprocess.run(tool + ["list"], capture_output=True, text=True, timeout=15)
            it = next((i for i in json.loads(r.stdout).get("items", []) if i.get("label", "").startswith(start)), None)
            if not it:
                log(f"G-Helper's menu has no '{start}' yet")
                return
            subprocess.run(tool + ["click", str(it["id"]), it["label"]], capture_output=True, text=True, timeout=15)
        except (OSError, ValueError, subprocess.SubprocessError) as e:
            log("asking G-Helper:", e)

    def settling(self, cur):
        """A limit taken over from Windows is landing: readings until it shows (at most 10 s) aren't ours to send."""
        if not self.applied:
            return False
        if cur == self.applied[0] or time.monotonic() > self.applied[2]:
            self.applied = None
            return cur is not None and cur == self.mine.get("limit")
        return True

    def esp_limit(self, cur, once):
        """The charge limit over the EFI partition: Windows' newer rev is applied, ours goes out with the next write."""
        if not isinstance(cur, int) or once or self.applying:
            return
        w = self.esp_windows or {}
        wrev = w.get("rev") if isinstance(w.get("rev"), int) else 0
        if wrev > self.esp_limit_rev:
            self.esp_limit_rev = wrev
            if wrev > self.mine.get("limitRev", 0):
                self.take_limit(w.get("limit"), wrev, cur)
                return
        if self.settling(cur):
            return
        if "limit" not in self.mine:
            self.mine["limit"] = cur
            self.keep()
        if cur != self.mine.get("limit"):
            rev = max(wrev, self.mine.get("limitRev", 0)) + 1
            self.mine.update(limit=cur, limitRev=rev)
            self.keep()
            log(f"limit {cur} for Windows (rev {rev}), written with the next exchange")

    # ------------------------------------------------------------ every battery reading (2 s)
    def set_wants(self, on):
        """The settings card's switch: sharing with Windows on or off, once dual boot is set up here. False if it isn't."""
        note = load(DUAL, {})
        if note.get("state") != "installed":
            return False
        note["wants"] = bool(on)
        save(DUAL, note)
        self.next_try = 0                               # the C: route, if that's the one, at the next reading
        return True

    def dual(self):
        """For the menu's amber line: the installer's note and what Windows' file says (None: not read yet)."""
        note = load(DUAL, {})
        w = (self.esp_status or {}).get("windows") if isinstance(getattr(self, "esp_status", None), dict) else None
        return {"wants": bool(note.get("wants")), "state": note.get("state", ""),
                "windows": (w or {}).get("state", "") if w is not None else ("" if self.esp_seen else None),
                "windowsOff": (w or {}).get("wants") is False}

    def tick(self, bat):
        now = time.monotonic()
        try:
            self.tick_routes(bat, now)
        finally:
            if isinstance(self.status, dict):
                self.status["dual"] = self.dual()

    def tick_routes(self, bat, now):
        cur = bat.get("limit") if isinstance(bat, dict) else None
        once = bool(bat.get("once")) if isinstance(bat, dict) else False
        # sharing follows the dual boot choice (the settings card's switch, the setup): no note at all means it was set
        # up before the setup existed, and keeps going
        sharing = load(DUAL, {}).get("wants", True) is not False
        if os.path.exists(ESP_SOCK) and self.esp_tick(now):
            if sharing:                                 # off: ours still goes out (it says so), Windows' limit isn't taken
                self.esp_limit(cur, once)
            self.status = {"ok": not self.esp_err, "unsent": False, "unsentSince": 0, "route": "efi",
                           "efi": self.esp_status, "off": not sharing}
            return
        if not sharing:
            self.status = {"ok": True, "unsent": False, "unsentSince": 0, "route": None, "off": True}
            return
        if now < self.next_try and not (isinstance(cur, int) and cur != self.mine.get("limit") and not once):
            return
        self.next_try = now + 60
        d, rw = folder()
        self.status = {"ok": bool(d and rw), "unsent": bool(self.mine.get("unsent")),
                       "unsentSince": self.mine.get("unsentSince", 0)}
        if not d:
            return
        try:
            if not self.imported:
                self.imported = True
                self.import_battery(d)
                if isinstance(cur, int) and not once:
                    self.take_over(d, cur)
            if rw:
                self.export_battery(d, now)
        except OSError as e:
            log("disk:", e)
        if not isinstance(cur, int) or once or self.applying:
            return
        if self.settling(cur):
            return
        if "limit" not in self.mine:
            self.mine["limit"] = cur               # first run: what's in force now is the starting point
            self.keep()
        if cur != self.mine.get("limit") or self.mine.get("unsent"):
            self.send_limit(d, rw, cur)
            self.status["unsent"] = bool(self.mine.get("unsent"))

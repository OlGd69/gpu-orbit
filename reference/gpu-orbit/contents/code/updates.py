#!/usr/bin/env python3
"""GPU Orbit: software updates for the menu's Updates tile.

  updates.py check [refresh]
                      counts what can be updated, as one JSON line:
                      {"system", "security", "flatpak", "apps", "held", "erase", "checked", "error"}
                      system   = what `dnf5 upgrade` would install, from a dry run as the user
                                 (--assumeno: no root, nothing changes). Repo metadata refreshed every 6 h,
                                 or when asked ("refresh": the tile's click). PackageKit's cache lags dnf's.
                      held     = packages dnf would skip (broken dependencies or conflicts)
                      erase    = packages an update would have to remove to get past a conflict
                                 (dry run with --allowerasing): needs your approval in the menu
                      flatpak  = flatpak remote-ls --updates (every installation)
                      apps     = AppImages bauh tracks with a newer version in its database
                      (bauh has no command line to update them: the tile offers to open bauh)
  updates.py run [erase]
                      installs system updates, then Flatpak updates, writing progress to
                      $XDG_RUNTIME_DIR/gpu-orbit/updates.json. Started by the widget through
                      `systemd-run --user` so it outlives a plasmashell restart, and exits when done.
                      System updates go through `pkexec /usr/local/bin/dnf upgrade -y --refresh` (plus
                      --allowerasing once approved): polkit asks
                      first (Gaze face check, then the password), and the dnf wrapper takes snapper
                      pre/post snapshots.
  updates.py open     where dnf isn't the package manager: the system's own update window (Orbit installs only through dnf)
  updates.py outside  whether that updater is working now, for the tile
  updates.py status   the progress file, or {"phase": "idle"}; plus "stuck": {"pid", "kver"} when a kernel
                      update has made no progress for 3 min while akmods' nested `dnf install` of the new
                      NVIDIA module waits for our dnf's rpm lock (a deadlock: it never clears by itself)
  updates.py widget   install the newer widget build from the repo clone (see widget_update)
  updates.py unstick PID KVER
                      pkexec: keep stopping akmods' nested `dnf install /tmp/akmods.*` (one per kmod) until our
                      dnf has finished, then `akmods --force --kernels KVER` builds and installs
                      the module. Started through systemd-run --user.

Progress file: {"phase": auth | system | flatpak | done | failed | cancelled | approval,
                "frac": 0..1 over the whole job, "done", "total", "step": download | install,
                "left": seconds to go rounded to what the guess is worth (coarse()), -1 when it can't be relied on,
                "system", "flatpak", "reboot", "error", "t"}
"""
import json
import math
import os
import re
import shutil
import sqlite3
import subprocess
import sys
import threading
import time

RUN = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "gpu-orbit")
PROG = os.path.join(RUN, "updates.json")
CACHE = os.path.expanduser("~/.cache/gpu-orbit")
STATE = os.path.join(CACHE, "updates-check.json")
LOG = os.path.join(CACHE, "updates.log")
TIMES = os.path.expanduser("~/.local/share/gpu-orbit/updates-times.json")   # how fast past runs went


UNITS = {"B": 1, "KiB": 1024, "MiB": 1024 ** 2, "GiB": 1024 ** 3, "TiB": 1024 ** 4,
         "kB": 1000, "KB": 1000, "MB": 1000 ** 2, "GB": 1000 ** 3}


def size_bytes(num, unit):
    try:
        return float(num) * UNITS.get(unit, 1)
    except ValueError:
        return 0.0


def coarse(sec):
    """Only as fine as the guess is good: 0 under a minute, then minutes, 5 minutes from 10, quarters of an
    hour from an hour; -1 stays -1 (can't be relied on). Same steps as the Windows helper."""
    if sec < 0:
        return -1
    if sec < 50:
        return 0
    step = 60 if sec < 570 else 300 if sec < 3450 else 900
    return int(round(sec / step)) * step
DNF = "/usr/local/bin/dnf" if os.access("/usr/local/bin/dnf", os.X_OK) else "/usr/bin/dnf5"
REFRESH_EVERY = 6 * 3600


def save(path, obj):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        json.dump(obj, f)
    os.replace(tmp, path)


def load(path, default):
    try:
        with open(path) as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def run(cmd, timeout=120, merge=False):
    try:
        p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT if merge else subprocess.PIPE,
                           text=True, timeout=timeout, env=dict(os.environ, LC_ALL="C"))
        return p.returncode, p.stdout
    except (OSError, subprocess.TimeoutExpired):
        return -1, ""


# ---------------------------------------------------------------- check
# Progress of a check, for the tile (the helper serves it): {"frac": 0..1, "step", "t"}; gone when done.
# Nearly all of a forced check is dnf refreshing its repositories, one output line per repository as it
# finishes, so the bar fills by repositories loaded (against how many there were last time), then steps
# through the quick parts.
CHECKP = os.path.join(RUN, "updates-check-progress.json")


def check_progress(frac, step):
    try:
        save(CHECKP, {"frac": round(min(max(frac, 0.0), 1.0), 3), "step": step, "t": time.time()})
    except OSError:
        pass


def run_lines(cmd, timeout, on_line):
    """run() with stderr merged, handing each output line to on_line as it comes."""
    try:
        p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1,
                             env=dict(os.environ, LC_ALL="C"))
    except OSError:
        return -1, ""
    out = []
    t_end = time.monotonic() + timeout
    for raw in p.stdout:
        for line in raw.replace("\r", "\n").splitlines():
            out.append(line)
            on_line(line)
        if time.monotonic() > t_end:
            p.kill()
            break
    try:
        rc = p.wait(timeout=10)
    except subprocess.TimeoutExpired:
        p.kill()
        rc = -1
    return rc, "\n".join(out) + "\n"


ROUTINE = re.compile(r"^(kernel(-\S+)?|kmod-\S+-\d+\.\d+\.\d+-\d+\.fc\d+\.\S+)$")


def dnf_sections(out):
    """Package names per table section of a dnf5 transaction ("Upgrading:", "Removing dependent packages:"...)
    and the summary counts."""
    sec, cur, summary = {}, None, {}
    in_summary = False
    for line in out.splitlines():
        if line.startswith("Transaction Summary"):
            in_summary = True
            continue
        if in_summary:
            m = re.match(r"^\s+(\w[\w ]*?):\s+(\d+) packages?", line)
            if m:
                summary[m.group(1).strip()] = int(m.group(2))
            continue
        m = re.match(r"^([A-Z][A-Za-z ]+):\s*$", line)
        if m:
            cur = m.group(1)
            sec.setdefault(cur, [])
            continue
        if cur and re.match(r"^ \S", line):
            sec[cur].append(line.split()[0])
        elif not line.strip():
            cur = None
    return sec, summary


def dry_run(extra, refresh, st=None, lo=0.0, hi=0.0):
    """The dry run; with st, reports progress from lo to hi: repositories loaded (most of it), then dnf's answer."""
    flags = ["--refresh"] if refresh else ["-C"]
    cmd = ["dnf5", "upgrade", "--assumeno"] + flags + extra
    if st is None:
        return run(cmd, 600, merge=True)
    want = max(int(st.get("repos", 0)), 1) if st.get("repos") else 12
    # dnf fetches the repositories in parallel, so their lines tend to come together at the end: the fill also
    # follows the clock against how long loading took last time (up to 85 % of this part until it's done),
    # and repositories reported done can only push it further
    usual = float(st.get("load_secs", 0)) or (6.0 if refresh else 1.0)
    seen = {"n": 0, "block": False, "done": False, "frac": lo, "t0": time.monotonic()}

    def put(f, step):
        if f >= seen["frac"]:
            seen["frac"] = f
            check_progress(f, step)

    def line(l):
        if l.startswith("Updating and loading repositories"):
            seen["block"] = True
        elif seen["block"] and re.match(r"^ \S.*\|", l):
            seen["n"] += 1
            put(lo + (hi - lo) * 0.9 * min(1.0, seen["n"] / want), "repos")
        elif l.startswith("Repositories loaded"):
            seen["block"] = False
            seen["done"] = True
            if seen["n"]:
                st["repos"] = seen["n"]
            secs = time.monotonic() - seen["t0"]
            st["load_secs"] = round((usual + secs) / 2, 2) if st.get("load_secs") else round(secs, 2)
            put(lo + (hi - lo) * 0.9, "packages")

    def clock():
        while not seen["done"] and not seen.get("stop"):
            el = time.monotonic() - seen["t0"]
            # eased so a slow refresh keeps creeping instead of parking at the cap
            put(lo + (hi - lo) * 0.9 * 0.85 * (1 - math.exp(-1.4 * el / usual)), "repos" if refresh else "packages")
            time.sleep(0.25)
    put(lo, "repos" if refresh else "packages")
    th = threading.Thread(target=clock, daemon=True)
    th.start()
    try:
        return run_lines(cmd, 600, line)
    finally:
        seen["stop"] = True


def manager():
    """What installs the system's packages here: dnf | apt | pacman | zypper, or "" (not one we can ask)."""
    for name, exe in (("dnf", "dnf5"), ("apt", "apt-get"), ("pacman", "pacman"), ("zypper", "zypper")):
        if shutil.which(exe):
            return name
    return ""


def sources():
    """Where updates come from, by name (the settings card)."""
    return [x for x in (manager(), "Flatpak" if shutil.which("flatpak") else "") if x]


def updater():
    """The system's own update window: the command, or None."""
    for c in (["update-manager"], ["gnome-software", "--mode=updates"], ["plasma-discover", "--mode", "update"]):
        if shutil.which(c[0]):
            return c
    return None


def outside():
    """The system's own updater, where Orbit doesn't install: {"busy": it is working now, "stamp": when packages last changed,
    "reboot": the system asks for one}. Reads only."""
    m = manager()
    busy = False
    if m == "apt":
        held = set()
        try:
            held = {l.split()[5].split(":")[-1] for l in open("/proc/locks") if len(l.split()) > 5 and "->" not in l}
        except OSError:
            pass
        for f in ("/var/lib/dpkg/lock-frontend", "/var/lib/dpkg/lock", "/var/cache/apt/archives/lock"):
            try:
                busy = busy or str(os.stat(f).st_ino) in held
            except OSError:
                pass
    elif m == "pacman":
        busy = os.path.exists("/var/lib/pacman/db.lck")
    elif m == "zypper":
        try:
            busy = os.path.exists("/proc/" + (open("/run/zypp.pid").read().strip() or "none"))
        except OSError:
            pass
    stamp = 0
    for f in {"apt": ["/var/lib/dpkg/status"], "pacman": ["/var/lib/pacman/local"],
              "zypper": ["/usr/lib/sysimage/rpm/rpmdb.sqlite", "/usr/lib/sysimage/rpm/Packages.db", "/var/lib/rpm"]}.get(m, []):
        try:
            stamp = max(stamp, os.stat(f).st_mtime)
        except OSError:
            pass
    return {"busy": busy, "stamp": stamp, "reboot": os.path.exists("/run/reboot-required")}


def other_updates(m):
    """(count, security, text) where it isn't dnf. Only asks: apt and zypper from the lists the system refreshes itself, pacman's
    checkupdates (where it's installed) from a copy of its own. (-1, ...) when it can't."""
    check_progress(0.3, "packages")
    if m == "apt":
        rc, out = run(["apt-get", "-s", "-o", "Debug::NoLocking=true", "--with-new-pkgs", "upgrade"], 120)
        new = [l for l in out.splitlines() if l.startswith("Inst ")]
        return (-1, 0, out) if rc else (len(new), sum("-security" in l or "Debian-Security" in l for l in new), out)
    if m == "pacman":                                     # 2: nothing to update
        fresh = shutil.which("checkupdates")
        rc, out = run(["checkupdates"] if fresh else ["pacman", "-Qu"], 300)
        return (-1, 0, out) if rc not in ((0, 2) if fresh else (0, 1)) else (len([l for l in out.splitlines() if " -> " in l]), 0, out)
    rc, out = run(["zypper", "--non-interactive", "--no-refresh", "list-updates"], 300)
    return (-1, 0, out) if rc else (len([l for l in out.splitlines() if l.startswith("v ")]), 0, out)


def system_updates(st, force):
    """(count, security, held, erase, text) from dnf dry runs as the user, or (-1, ...) when dnf can't."""
    refresh = force or time.time() - st.get("refreshed", 0) > REFRESH_EVERY
    rc, out = dry_run([], refresh, st, 0.02, 0.85)
    if "Repositories loaded" not in out:
        if refresh:
            return -1, 0, [], [], out
        rc, out = dry_run([], True, st, 0.02, 0.85)         # no usable cache yet
        refresh = True
        if "Repositories loaded" not in out:
            return -1, 0, [], [], out
    if refresh:
        st["refreshed"] = time.time()
    text = out
    sec, summary = dnf_sections(out)
    count = summary.get("Upgrading", 0) + summary.get("Installing", 0) + summary.get("Downgrading", 0)
    held = []
    for k, v in sec.items():
        if k.startswith("Skipping packages"):
            held += v
    erase = []
    if "Problem" in out or "--allowerasing" in out:
        # dnf refuses as it is: what would --allowerasing take away (beyond the routine old kernels)?
        check_progress(0.86, "approval")
        rc2, out2 = dry_run(["--allowerasing"], False)
        text += "\n--- with --allowerasing ---\n" + out2
        s2, sum2 = dnf_sections(out2)
        count = max(count, sum2.get("Upgrading", 0) + sum2.get("Installing", 0) + sum2.get("Downgrading", 0))
        for k in ("Removing", "Removing dependent packages"):
            erase += [n for n in s2.get(k, []) if not ROUTINE.match(n)]
        if not erase and not held:
            held = ["(see details)"]
    secn = 0
    check_progress(0.9, "security")
    rc3, adv = run(["dnf5", "advisory", "list", "--security", "--updates", "-C"], 120)
    if rc3 == 0:
        secn = len({l.split()[3] for l in adv.splitlines() if len(l.split()) >= 4 and "security" in l.split()[1:2]})
    return count, secn, sorted(set(held)), sorted(set(erase)), text


def flatpak_updates():
    rc, out = run(["flatpak", "remote-ls", "--updates", "--columns=application"], 120)
    if rc != 0:
        return -1
    return len([l for l in out.splitlines() if l.strip()])


def bauh_apps():
    base = os.path.expanduser("~/.local/share/bauh/appimage/installed")
    db = os.path.expanduser("~/.cache/bauh/appimage/apps.db")
    if not os.path.isdir(base) or not os.path.exists(db):
        return 0
    try:
        con = sqlite3.connect(f"file:{db}?mode=ro", uri=True)
    except sqlite3.Error:
        return 0
    n = 0
    for d in os.listdir(base):
        info = load(os.path.join(base, d, "data.json"), {})
        if not info or info.get("imported") or not info.get("name"):
            continue                          # imported AppImages have no source to update from
        try:
            row = con.execute("select version from apps where lower(name)=lower(?)", (info["name"],)).fetchone()
        except sqlite3.Error:
            row = None
        if row and row[0] and row[0] != info.get("version"):
            n += 1
    return n


DETAILS = os.path.join(CACHE, "updates-check.txt")


def check(force=False):
    st = load(STATE, {})
    m = manager()
    if m == "dnf":
        sysn, sec, held, erase, text = system_updates(st, force)
    else:
        (sysn, sec, text), held, erase = other_updates(m) if m else (-1, 0, ""), [], []
    try:
        os.makedirs(CACHE, exist_ok=True)
        with open(DETAILS, "w") as f:
            f.write(time.strftime("%F %T") + f" {m} (only asked, nothing changed)\n\n" + text)
    except OSError:
        pass
    check_progress(0.95, "flatpak")
    fp = flatpak_updates() if shutil.which("flatpak") else 0
    check_progress(0.99, "apps")
    apps = bauh_apps()
    err = []
    if sysn < 0:
        err.append("system")
    if fp < 0:
        err.append("flatpak")
    out = {"system": max(sysn, 0), "security": sec, "flatpak": max(fp, 0), "apps": apps,
           "opens": "" if m in ("dnf", "") else "window" if updater() else "list", "held": held, "erase": erase, "checked": int(time.time()), "error": err}
    st.update(out)
    save(STATE, st)
    try:
        os.remove(CHECKP)
    except OSError:
        pass
    print(json.dumps(out))


# ---------------------------------------------------------------- run
class Job:
    def __init__(self, nsys, nfp):
        self.nsys, self.nfp = max(nsys, 0), max(nfp, 0)
        self.p = {"phase": "auth" if self.nsys > 0 else "flatpak", "frac": 0.0, "done": 0, "total": 0, "step": "",
                  "system": self.nsys, "flatpak": self.nfp, "reboot": False, "error": "", "t": time.time()}
        self.nothing = False         # dnf ran and had nothing to install
        self.sys_frac = 0.0
        self.fp_frac = 0.0
        self.last = 0.0
        # time left: what past runs took (learned), and this run's clocks. Nothing counts before dnf runs,
        # so time at the password prompt isn't in it
        self.times = load(TIMES, {})
        self.need = -1.0             # bytes dnf says it will download (-1 not known yet)
        self.got = 0.0               # bytes of the packages downloaded so far
        self.t_dl = None             # when the download started
        self.dl_secs = 0.0
        self.t_inst = None           # when the transaction started
        self.inst_secs = 0.0
        self.t_fp = None             # Flatpak: when it started, and when its current ref started
        self.t_ref = None
        self.fp_refs = 0
        self.p["left"] = -1
        self.told, self.told_at, self.more = -1, 0.0, None      # the time left shown last, and a longer one waiting its 3 s
        self.lock = threading.RLock()

    def settle(self, left):
        """A longer time left shows only once it has lasted 3 s (a slow moment isn't one); a shorter one at once."""
        now = time.monotonic()
        if self.told >= 0 and left > self.told:
            if self.more is None:
                self.more = now
            if now - self.more < 3:
                return self.told
        self.more, self.told = None, left
        return left

    def within(self):
        """How much of its usual time the current Flatpak has had (0..0.95), or half when none was ever timed."""
        per = self.times.get("fp_ref")
        if not per or not self.t_ref:
            return 0.5
        return min(0.95, (time.monotonic() - self.t_ref) / per)

    def beat(self, stop):
        """Between two lines of output the bar and the time left go on too."""
        while not stop.wait(1):
            with self.lock:
                if self.p["phase"] == "flatpak":
                    self.write(True)

    def weights(self):
        # the bar fills across the whole job, each part weighted by its package count
        s = self.nsys if self.nsys > 0 else 1
        f = self.nfp if self.nfp > 0 else (0 if self.nsys > 0 else 1)
        return s, f

    def left(self):
        """Seconds to go, or -1 when it can't be relied on: a part still to come has never been timed, the
        download size isn't known yet, or a part is running well past its usual pace (a slow mirror, dracut).
        Never a guess."""
        now = time.monotonic()
        tm = self.times
        ph = self.p["phase"]
        if ph not in ("system", "flatpak"):
            return -1
        sec = 0.0
        if self.nsys > 0 and ph == "system":
            if self.t_inst is None:                                   # downloading (or loading repos)
                bps = tm.get("dl_bps")
                if not bps or self.need < 0:
                    return -1
                el = now - self.t_dl if self.t_dl else 0.0
                if el > 10 and self.got / el < bps / 1.5:               # far slower than usual
                    return -1
                sec += max(self.need - self.got, 0) / bps
                per = tm.get("inst_per_pkg")
                if not per:
                    return -1
                sec += per * self.nsys
            else:                                                      # the transaction
                per = tm.get("inst_per_pkg")
                if not per:
                    return -1
                usual = per * self.nsys
                el = now - self.t_inst
                if el > usual * 1.5 + 30:
                    return -1
                sec += max(usual - el, 0)
        if self.nfp > 0:
            per = tm.get("fp_ref")
            if not per:
                return -1
            if ph == "flatpak":
                todo = max(self.p["total"] - self.p["done"], 0)
                el = now - self.t_ref if self.t_ref else 0.0
                if el > per * 1.5 + 15:
                    return -1
                sec += todo * per + max(per - el, 0)
            else:
                sec += self.nfp * per
        return coarse(sec)

    def learn(self):
        """After a successful run: how fast each part went, averaged with the last run (as on Windows)."""
        tm = dict(self.times)

        def avg(key, v):
            tm[key] = round((tm[key] + v) / 2, 3) if tm.get(key) else round(v, 3)
        if self.dl_secs > 2 and self.got > 1024 ** 2:
            avg("dl_bps", self.got / self.dl_secs)
        if self.inst_secs > 0 and self.nsys > 0:
            avg("inst_per_pkg", self.inst_secs / self.nsys)
        if self.t_fp is not None and self.fp_refs > 0:
            avg("fp_ref", (time.monotonic() - self.t_fp) / self.fp_refs)
        try:
            save(TIMES, tm)
        except OSError:
            pass

    def write(self, force=False):
        with self.lock:
            self.put(force)

    def put(self, force):
        s, f = self.weights()
        self.p["left"] = self.settle(self.left())
        if self.p["phase"] == "flatpak" and self.fp_frac < 1 and self.p["done"] > 0:
            self.fp_frac = (self.p["done"] - 1 + self.within()) / max(1, self.p["total"])
        self.p["frac"] = max(self.p["frac"], round((s * self.sys_frac + f * self.fp_frac) / max(1, s + f), 4))      # never back
        self.p["t"] = time.time()
        now = time.monotonic()
        if force or now - self.last > 0.25:
            save(PROG, self.p)
            self.last = now

    def stream(self, cmd, log, on_line):
        p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1,
                             env=dict(os.environ, LC_ALL="C"))
        for raw in p.stdout:
            for line in raw.replace("\r", "\n").splitlines():
                log.write(line + "\n")
                on_line(line)
        log.flush()
        return p.wait()

    def system(self, log, erase=False):
        # dnf5 without a terminal: "[ n/N] <package> ... 100% |" while downloading, then after
        # "Running transaction" the same counter over the transaction's steps
        state = {"step": "download", "seen": False}

        def line(l):
            if not state["seen"] and l.strip():
                state["seen"] = True          # dnf runs: polkit let us in
                self.p["phase"] = "system"
                self.write(True)
            m = re.search(r"Need to download ([\d.]+)\s*([KMGT]?i?B)", l)
            if m:
                self.need = size_bytes(m.group(1), m.group(2))
                self.t_dl = time.monotonic()
            if "Running transaction" in l:
                state["step"] = "install"
                now = time.monotonic()
                if self.t_dl is not None:
                    self.dl_secs = now - self.t_dl
                self.t_inst = now
            m = re.match(r"^\[\s*(\d+)\s*/\s*(\d+)\s*\]", l)
            if m:
                k, n = int(m.group(1)), int(m.group(2))
                self.p["done"], self.p["total"], self.p["step"] = k, n, state["step"]
                if state["step"] == "download":
                    ms = re.search(r"\|\s*([\d.]+)\s*([KMGT]?i?B)\s*\|\s*\d+m\d+s\s*$", l)
                    if ms:
                        self.got += size_bytes(ms.group(1), ms.group(2))
                part = k / max(1, n)
                self.sys_frac = 0.3 * part if state["step"] == "download" else 0.3 + 0.7 * part
                self.write()

        state["out"] = []
        def keep(l):
            state["out"].append(l)
            line(l)
        cmd = ["pkexec", DNF, "upgrade", "-y", "--refresh"] + (["--allowerasing"] if erase else [])
        rc = self.stream(cmd, log, keep)
        if rc in (126, 127) and not state["seen"]:
            return "cancelled"
        if rc != 0:
            text = "\n".join(state["out"])
            if not erase and ("Problem" in text or "--allowerasing" in text):
                return "approval"            # a conflict dnf won't settle by itself: the menu asks
            return "failed"
        if self.t_inst is not None:
            self.inst_secs = time.monotonic() - self.t_inst
        # a mirror behind the one the check asked has nothing new yet
        self.nothing = "Nothing to do" in "\n".join(state["out"]) and self.t_inst is None
        self.sys_frac = 1.0
        self.write(True)
        return "ok"

    def flatpak(self, log):
        self.p["phase"] = "flatpak"
        self.p["done"], self.p["total"], self.p["step"] = 0, self.nfp, "install"
        self.t_fp = self.t_ref = time.monotonic()
        self.write(True)

        # without a terminal flatpak prints one "Updating app/<id>/<arch>/<branch>" (or "Installing
        # runtime/...") line per ref as it starts it, with no counter: count them against the total
        # (new runtimes can push past it, so the total grows with them)
        def line(l):
            m = re.search(r"\b(?:Updating|Installing)\s+(\d+)/(\d+)", l)
            if m:
                k, n = int(m.group(1)), int(m.group(2))
            elif re.match(r"^(Updating|Installing) (app|runtime)/", l):
                k = self.p["done"] + 1
                n = max(self.p["total"], k)
            else:
                return
            if k != self.p["done"]:
                self.t_ref = time.monotonic()
                self.fp_refs = max(self.fp_refs, k)
            with self.lock:
                self.p["done"], self.p["total"] = k, n
                self.write()

        stop = threading.Event()
        threading.Thread(target=self.beat, args=(stop,), daemon=True).start()
        try:
            rc = self.stream(["flatpak", "update", "-y", "--noninteractive"], log, line)
        finally:
            stop.set()
        if rc != 0:
            return "failed"
        self.fp_frac = 1.0
        self.write(True)
        return "ok"


def needs_reboot():
    """Only what dnf can't put live (kernel, glibc, systemd...), by its own words: it ends with 1 for a reboot and for an error
    alike, such as no cached lists for this user."""
    for cached in (["-C"], []):
        _, out = run(["dnf5", "needs-restarting", "-r"] + cached, 60)
        if "Reboot is required" in out:
            return True
        if "Reboot should not be necessary" in out:
            return False
    return False


def run_updates(erase=False):
    st = load(STATE, {})
    job = Job(st.get("system", 0) if manager() == "dnf" else 0, st.get("flatpak", 0))
    job.write(True)
    os.makedirs(CACHE, exist_ok=True)
    with open(LOG, "w", buffering=1) as log:          # line by line: readable while it runs
        log.write(time.strftime("%F %T") + f" updates: system {job.nsys}, flatpak {job.nfp}\n")
        res, where = "ok", ""
        if job.nsys > 0:
            res, where = job.system(log, erase), "system"
        else:
            job.p["phase"] = "system"
        if res == "ok" and job.nfp > 0:
            res, where = job.flatpak(log), "flatpak"
        if res == "ok":
            job.learn()
            job.p["nothing"] = job.nothing and job.nfp == 0
            job.p["reboot"] = job.nsys > 0 and not job.nothing and needs_reboot()
            job.p["phase"] = "done"
            job.sys_frac = job.fp_frac = 1.0
        else:
            job.p["phase"] = res
            job.p["error"] = where if res == "failed" else ""
        log.write(time.strftime("%F %T") + f" result: {job.p['phase']} reboot={job.p['reboot']}\n")
    job.write(True)
    # counts afterwards, for the tile
    try:
        check_quiet()
    except Exception:
        pass


def check_quiet():
    st = load(STATE, {})
    save(STATE, st)
    import io
    import contextlib
    with contextlib.redirect_stdout(io.StringIO()):
        check()


# ---------------------------------------------------------------- the widget's own update
# As on Windows (WidgetUpdate.cs): the widget's source in the repo clone holds a newer build than the installed
# widget -> the helper offers it, a click installs it here. Builds: metadata.json "X-GPU-Orbit-Build" counts builds
# of the same version (the version moves only when Windows and Fedora match). No root.
#   updates.py widget   package the source, keep the installed copy, install, restart Plasma, and if no widget
#                       has asked the helper for readings 60 s later, put the old one back. Result in WIDGET_RESULT.
SOURCE_FILE = os.path.expanduser("~/.config/gpu-orbit/source")     # optional: another path to the source
INSTALLED = os.path.expanduser("~/.local/share/plasma/plasmoids/org.oliver.gpuorbit")
WIDGET_RESULT = os.path.join(CACHE, "widget-update.json")
HELPER_URL = "http://127.0.0.1:47239"


def widget_source():
    try:
        p = open(SOURCE_FILE).read().strip()
    except OSError:
        p = os.path.expanduser("~/dev/ASUSOrbit/reference/gpu-orbit")
    return p if os.path.isfile(os.path.join(p, "metadata.json")) else None


def widget_build(d):
    """(version tuple, build) of the widget at d, or None."""
    m = load(os.path.join(d, "metadata.json"), None) if d else None
    if not m:
        return None
    try:
        v = tuple(int(x) for x in m["KPlugin"]["Version"].split("."))
        return v, int(m.get("X-GPU-Orbit-Build", 1))
    except (KeyError, ValueError, AttributeError):
        return None


def build_name(b):
    return ".".join(map(str, b[0])) + (f" build {b[1]}" if b[1] > 1 else "")


def pack(src, out):
    import zipfile
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for top in ("metadata.json", "contents"):
            path = os.path.join(src, top)
            if os.path.isfile(path):
                z.write(path, top)
                continue
            for root, dirs, files in os.walk(path):
                dirs[:] = [d for d in dirs if d != "__pycache__"]
                for f in files:
                    full = os.path.join(root, f)
                    z.write(full, os.path.relpath(full, src))


def helper_last_poll():
    import urllib.request
    try:
        with urllib.request.urlopen(HELPER_URL + "/seen", timeout=3) as r:
            return float(json.load(r).get("lastPoll", 0))
    except Exception:
        return 0.0


def widget_update():
    src = widget_source()
    new, have = widget_build(src), widget_build(INSTALLED)
    res = {"t": time.time(), "from": build_name(have) if have else "", "to": build_name(new) if new else ""}

    def done(result, why=""):
        res.update(result=result, why=why, t=time.time())
        save(WIDGET_RESULT, res)
        subprocess.run(["logger", "-t", "gpu-orbit", f"widget update {res['from']} -> {res['to']}: {result} {why}"])
        print(json.dumps(res))
    if not new or (have and new <= have):
        return done("failed", "nothing newer to install")
    os.makedirs(CACHE, exist_ok=True)
    nxt, prev = os.path.join(CACHE, "widget-next.plasmoid"), os.path.join(CACHE, "widget-previous.plasmoid")
    pack(src, nxt)
    pack(INSTALLED, prev)                      # to go back to
    save(WIDGET_RESULT, dict(res, result="installing"))
    rc, out = run(["kpackagetool6", "-t", "Plasma/Applet", "-u", nxt], 60, merge=True)
    if rc != 0:
        return done("failed", "kpackagetool6: " + out.strip().splitlines()[-1] if out.strip() else "kpackagetool6 failed")
    t0 = time.time()
    run(["systemctl", "--user", "restart", "plasma-plasmashell"], 60)
    # the new widget is up once it asks the helper for readings (the helper may restart too: its code can change)
    for _ in range(60):
        time.sleep(1)
        if helper_last_poll() > t0 + 2:
            return done("ok")
    run(["kpackagetool6", "-t", "Plasma/Applet", "-u", prev], 60, merge=True)
    run(["systemctl", "--user", "restart", "plasma-plasmashell"], 60)
    done("failed", "the new widget didn't come up: the old one is back")


def akmods_waiter():
    """The nested `dnf5 ... install ... /tmp/akmods.*/kmod-<name>-<kver>-...rpm`, if one is running."""
    for pid in os.listdir("/proc"):
        if not pid.isdigit():
            continue
        try:
            cmd = open(f"/proc/{pid}/cmdline", "rb").read().decode(errors="replace").split("\0")
        except OSError:
            continue
        if cmd and cmd[0].endswith("dnf5") and "install" in cmd:
            for a in cmd:
                m = re.search(r"/tmp/akmods\.[^/]+/results/kmod-.+?-(\d+\.\d+[\w.]*-\d+\.fc\d+\.\w+)-", a)
                if m:
                    return int(pid), m.group(1)
    return None


def status():
    p = load(PROG, {"phase": "idle"})
    if p.get("phase") in ("system", "auth") and time.time() - p.get("t", time.time()) > 180:
        w = akmods_waiter()
        if w:
            p["stuck"] = {"pid": w[0], "kver": w[1]}
    print(json.dumps(p))


def unstick(pid, kver):
    if not re.fullmatch(r"\d+", pid) or not re.fullmatch(r"\d+\.\d+[\w.]*-\d+\.fc\d+\.\w+", kver):
        print(json.dumps({"ok": False, "why": "bad arguments"}))
        return
    # Every kmod akmods installs is its own nested dnf (the kernel's posttrans and the kernel-install hook
    # each run akmods, one install per kmod), and each waits on our lock: keep stopping them until our dnf
    # has finished (at most 15 min), then build and install them all once. The patterns are anchored to
    # /usr/bin/dnf5, so they never match this shell's own command line.
    script = ("end=$(( $(date +%s) + 900 )); "
              "while pgrep -f '^/usr/bin/dnf5 upgrade' >/dev/null && [ $(date +%s) -lt $end ]; do "
              "  pkill -TERM -f '^/usr/bin/dnf5 .*install .*/tmp/akmods\\.'; sleep 2; "
              "done; "
              f"akmods --force --kernels {kver}")
    os.makedirs(CACHE, exist_ok=True)
    with open(LOG, "a", buffering=1) as log:
        log.write(time.strftime("%F %T") + f" unstick: stopping nested dnf {pid}, then akmods for {kver}\n")
        p = subprocess.run(["pkexec", "/bin/sh", "-c", script], stdout=log, stderr=subprocess.STDOUT)
        log.write(time.strftime("%F %T") + f" unstick: done (rc {p.returncode})\n")
    print(json.dumps({"ok": p.returncode == 0, "rc": p.returncode}))


if __name__ == "__main__":
    what = sys.argv[1] if len(sys.argv) > 1 else "check"
    if what == "run":
        run_updates(len(sys.argv) > 2 and sys.argv[2] == "erase")
    elif what == "open":
        c = updater()
        if c:
            subprocess.Popen(c, start_new_session=True, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    elif what == "outside":
        print(json.dumps(outside()))
    elif what == "status":
        status()
    elif what == "widget":
        widget_update()
    elif what == "unstick" and len(sys.argv) > 3:
        unstick(sys.argv[2], sys.argv[3])
    else:
        check(len(sys.argv) > 2 and sys.argv[2] == "refresh")

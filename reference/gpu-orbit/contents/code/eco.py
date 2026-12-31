#!/usr/bin/env python3
"""GPU Orbit: the ways to Eco when G-Helper can't switch live (the dGPU driver is in use).

  eco.py unlatch   G-Helper refuses Eco for the rest of a boot once MUX=0 was written in it
                   ("mux_zero_latched_boot_id" = this boot), even after GPU Orbit's MUX write-back has put
                   MUX back to 1. When G-Helper wants Eco, that key names this boot, no trigger is scheduled,
                   and the last MUX write this boot (G-Helper's or GPU Orbit's) is 1: stop G-Helper, clear that
                   one key (atomic, every other byte kept), start G-Helper, and click its "GPU: Eco" entry
                   again so G-Helper schedules Eco itself.
  eco.py eco       The menu's own Eco after Ultimate was picked in this boot: the same, but before asking, so G-Helper has
                   nothing to refuse and says nothing. A queued Ultimate is taken back first (G-Helper's "GPU: Standard",
                   then muxfix.sh if G-Helper skipped the write).
  eco.py logout    start gpu-orbit-eco-logout.service (root, through polkit; it waits for the session to end,
                   then applies G-Helper's scheduled Eco), and only if that worked, ask Plasma to log out.

One JSON line: {"ok": bool, "why": "..."}.
"""
import fcntl
import json
import os
import re
import subprocess
import sys
import time

CONFIG = os.path.expanduser("~/.config/ghelper/config.json")
TRIGGER = "/etc/ghelper/pending-gpu-mode"
UNIT = "app-ghelper@autostart.service"
HERE = os.path.dirname(os.path.abspath(__file__))


def out(ok, why):
    print(json.dumps({"ok": ok, "why": why}))
    subprocess.run(["logger", "-t", "gpu-orbit", f"eco.py {sys.argv[1] if len(sys.argv) > 1 else ''}: {why}"])
    sys.exit(0 if ok else 1)


def sh(cmd, timeout=30):
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
        return p.returncode, p.stdout
    except (OSError, subprocess.TimeoutExpired):
        return -1, ""


def boot_id():
    return open("/proc/sys/kernel/random/boot_id").read().strip()


def last_mux_write():
    _, j = sh(["journalctl", "--user", "-b", "-t", "ghelper", "-t", "gpu-orbit", "-o", "cat", "--no-pager"], 20)
    w = re.findall(r"gpu_mux_mode/current_value\) = ([01])$", j, re.M)
    return w[-1] if w else ""


def trigger():
    try:
        return open(TRIGGER).read().strip()
    except OSError:
        return ""


def entry(start):
    _, o = sh(["python3", os.path.join(HERE, "ghmenu.py"), "list"], 10)
    try:
        items = json.loads(o).get("items", [])
    except ValueError:
        return None
    for it in items:
        if it.get("label", "").startswith(start):
            return it
    return None


def click(it):
    sh(["python3", os.path.join(HERE, "ghmenu.py"), "click", str(it["id"]), it["label"]], 10)


def config():
    """(the whole text, does the latch name this boot, the mode G-Helper wants)"""
    text = open(CONFIG).read()
    m = re.search(r'"mux_zero_latched_boot_id"\s*:\s*"([0-9a-f-]*)"', text)
    g = re.search(r'"gpu_mode"\s*:\s*"([A-Za-z]*)"', text)
    return text, bool(m) and m.group(1) == boot_id(), g.group(1).lower() if g else "?"


def clear_latch():
    """Restart G-Helper without its note. Its menu is back a few seconds later: the Eco entry, or None."""
    # stop G-Helper first: it may save its in-memory config (latch included) as it exits
    sh(["systemctl", "--user", "stop", UNIT], 30)
    text = open(CONFIG).read()
    new, n = re.subn(r'("mux_zero_latched_boot_id"\s*:\s*)"[0-9a-f-]*"', r'\1""', text, count=1)
    if n == 1 and new != text:
        tmp = CONFIG + ".gpu-orbit.tmp"
        st = os.stat(CONFIG)
        with open(tmp, "w") as f:
            f.write(new)
        os.chmod(tmp, st.st_mode & 0o7777)
        os.replace(tmp, CONFIG)
    sh(["systemctl", "--user", "start", UNIT], 30)
    for _ in range(30):
        time.sleep(1)
        e = entry("GPU: Eco")
        if e:
            return e
    return None


def eco():
    try:
        _, latched, want = config()
    except OSError as e:
        out(False, f"G-Helper's config unreadable ({e.strerror})")
    e = entry("GPU: Eco")
    if not latched:
        if not e:
            out(False, "G-Helper's menu has no Eco")
        click(e)
        out(True, "nothing to clear, Eco asked for")
    if last_mux_write() != "1":
        # Ultimate is still queued. Back to Standard first, as G-Helper sees it and in the firmware
        if want == "ultimate":
            s = entry("GPU: Standard")
            if not s:
                out(False, "G-Helper's menu has no Standard")
            click(s)
            for _ in range(20):
                time.sleep(0.5)
                if config()[2] == "standard":
                    break
            else:
                out(False, "G-Helper didn't go back to Standard")
        if last_mux_write() != "1":
            _, o = sh(["sh", os.path.join(HERE, "muxfix.sh"), "1"], 10)
            if not o.startswith("ok 1"):
                out(False, f"the MUX couldn't be put back ({o.strip() or 'no answer'})")
    e = clear_latch()
    if not e:
        out(False, "G-Helper restarted, but its menu didn't come up")
    click(e)
    out(True, "latch cleared, Eco asked for once")


def unlatch():
    if trigger() in ("eco", "1"):
        out(True, "Eco already scheduled")
    try:
        _, latched, want = config()
    except OSError as e:
        out(False, f"G-Helper's config unreadable ({e.strerror})")
    if not latched:
        out(False, "no MUX=0 latch for this boot: nothing to clear")
    if want != "eco":
        out(False, f"G-Helper doesn't want Eco ({want})")
    mux = last_mux_write()
    if mux != "1":
        out(False, f"last MUX write this boot is '{mux}', not 1: G-Helper is right to refuse Eco")
    ent = clear_latch()
    if trigger() in ("eco", "1"):               # it does that by itself as it starts
        out(True, "latch cleared, G-Helper scheduled Eco")
    if not ent:
        out(False, "G-Helper restarted, but its menu didn't come up to re-send Eco")
    click(ent)
    for _ in range(15):
        time.sleep(1)
        if trigger() in ("eco", "1"):
            out(True, "latch cleared, G-Helper scheduled Eco")
    out(False, "latch cleared and Eco re-sent, but G-Helper didn't schedule it")


def logout():
    if trigger() not in ("eco", "1"):
        out(False, "G-Helper hasn't scheduled Eco")
    from helper import eco_logout_unit
    unit = eco_logout_unit()
    if not unit:
        out(False, "the Eco logout service isn't installed")
    rc, _ = sh(["systemctl", "start", "--no-block", unit], 20)
    if rc != 0:
        out(False, f"couldn't start {unit} (polkit rule?)")
    time.sleep(1)
    _, st = sh(["systemctl", "show", "-p", "ActiveState", "--value", unit])
    if st.strip() not in ("activating", "active"):
        out(False, f"{unit} is {st.strip() or '?'}, not waiting: not logging out")
    desk = os.environ.get("XDG_CURRENT_DESKTOP", "").upper()
    if "GNOME" in desk:
        rc, _ = sh(["gnome-session-quit", "--logout", "--no-prompt"], 10)
    else:
        rc, _ = sh(["qdbus-qt6", "org.kde.Shutdown", "/Shutdown", "logout"], 10)
    if rc != 0:
        out(True, "Eco applies once you log out (log out now: the desktop didn't take the request)")
    out(True, "Eco applies after the logout")


if __name__ == "__main__":
    what = sys.argv[1] if len(sys.argv) > 1 else ""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import sim
    if sim.name():                            # a simulated laptop: no logout, no G-Helper
        out(False, "simulated laptop")
        sys.exit(0)
    # one at a time: every widget copy (one per screen) sees the same state; the second finds it done
    lockdir = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "gpu-orbit")
    os.makedirs(lockdir, exist_ok=True)
    lock = open(os.path.join(lockdir, "eco.lock"), "w")
    fcntl.flock(lock, fcntl.LOCK_EX)
    if what == "unlatch":
        unlatch()
    elif what == "eco":
        eco()
    elif what == "logout":
        logout()
    else:
        out(False, "usage: eco.py eco | unlatch | logout")

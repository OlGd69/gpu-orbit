#!/usr/bin/env python3
"""The buttons with "Run as admin": what needs root, once, as one is added (the system asks for the password).

  pkexec python3 -I scripts_root.py keep <id> <sh|py>     the script on stdin
  pkexec python3 -I scripts_root.py off                   takes all of it away again

What was approved is a copy that the user's programs can't change: /usr/local/lib/gpu-orbit/scripts/<user>/<id>.<ext>. A unit
runs these copies and nothing else, and a polkit rule lets each user at the laptop start, stop and drop only their own. So any
program of the user can press such a button, but not choose what it does. The unit's environment is systemd's own, not the user's.
"""
import os, pwd, re, shutil, subprocess, sys

HOME = "/usr/local/lib/gpu-orbit"
COPIES = HOME + "/scripts"
RUNNER = HOME + "/run-script"
UNIT = "/etc/systemd/system/gpu-orbit-script@.service"
DROP = "/etc/systemd/system/gpu-orbit-script-drop@.service"
RULE = "/etc/polkit-1/rules.d/50-gpu-orbit-scripts.rules"
TOO_BIG = 64 * 1024

FILES = {
    RUNNER: (0o755, r'''#!/bin/sh
# GPU Orbit: runs (or drops) a script that was approved for a button of its menu. $1: <user>-<id>
drop=; [ "$1" = --drop ] && { drop=1; shift; }
u=${1%-*}; id=${1##*-}
case $id in ''|*[!0-9a-f]*) exit 127;; esac
case $u in ''|.*|*/*) exit 127;; esac
f=/usr/local/lib/gpu-orbit/scripts/$u/$id
if [ -n "$drop" ]; then rm -f "$f.sh" "$f.py" "/run/gpu-orbit-scripts/$u-$id.txt"; exit; fi
if [ -f "$f.sh" ]; then f=$f.sh; elif [ -f "$f.py" ]; then f=$f.py; else exit 127; fi
SUDO_UID=$(id -u "$u") && SUDO_GID=$(id -g "$u") || exit 127
export SUDO_USER="$u" SUDO_UID SUDO_GID USER=root LOGNAME=root HOME=/root
mkdir -p -m 755 /run/gpu-orbit-scripts || exit 126
out=/run/gpu-orbit-scripts/$u-$id.txt
rm -f "$out"; (umask 077; : > "$out") && chown "$SUDO_UID" "$out"
cd /root || cd /
exec >> "$out" 2>&1 < /dev/null
if [ "$(head -c 2 "$f")" = '#!' ]; then "$f"
elif [ "${f##*.}" = py ]; then python3 "$f"
elif command -v bash >/dev/null; then bash "$f"
else sh "$f"; fi
c=$?
echo; echo "(exit code $c)"
exit $c
'''),
    UNIT: (0o644, '''# GPU Orbit: a script approved for a button of its menu (see run-script). The instance is <user>-<id>.
[Unit]
Description=GPU Orbit button %i
CollectMode=inactive-or-failed
StartLimitIntervalSec=0

[Service]
Type=oneshot
ExecStart=/bin/sh /usr/local/lib/gpu-orbit/run-script %i
TimeoutStartSec=infinity
TimeoutStopSec=5
'''),
    DROP: (0o644, '''# GPU Orbit: a button with an approved script was removed: so is the copy.
[Unit]
Description=GPU Orbit button %i removed
CollectMode=inactive-or-failed

[Service]
Type=oneshot
ExecStart=/bin/sh /usr/local/lib/gpu-orbit/run-script --drop %i
'''),
    RULE: (0o644, '''// GPU Orbit: whoever sits at the laptop may start, stop and drop the scripts approved for their own buttons, nothing else
polkit.addRule(function (action, subject) {
    if (action.id != "org.freedesktop.systemd1.manage-units" || !subject.local || !subject.active) return;
    var unit = action.lookup("unit") || "", verb = action.lookup("verb");
    var run = "gpu-orbit-script@" + subject.user + "-", drop = "gpu-orbit-script-drop@" + subject.user + "-";
    var id = /^[0-9a-f]{8}\\.service$/;
    if (unit.indexOf(run) == 0 && id.test(unit.slice(run.length)) && (verb == "start" || verb == "stop")) return polkit.Result.YES;
    if (unit.indexOf(drop) == 0 && id.test(unit.slice(drop.length)) && verb == "start") return polkit.Result.YES;
});
'''),
}


def put(path, mode, data):
    """Whole or not at all, and not through anything that lies there already."""
    tmp = path + ".new"
    try:
        os.unlink(tmp)
    except FileNotFoundError:
        pass
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(data)
        os.fchmod(f.fileno(), mode)
    os.replace(tmp, path)


def keep(bid, ext):
    if not re.fullmatch(r"[0-9a-f]{8}", bid) or ext not in ("sh", "py"):
        return 2
    user = pwd.getpwuid(int(os.environ["PKEXEC_UID"])).pw_name          # who asked, as pkexec says
    if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.-]*", user):
        return 2
    data = sys.stdin.buffer.read(TOO_BIG + 1)
    if not data or len(data) > TOO_BIG:
        return 2
    os.umask(0o022)
    mine = os.path.join(COPIES, user)
    for d in (HOME, COPIES, mine):
        os.makedirs(d, 0o755, exist_ok=True)
        if os.path.islink(d) or os.stat(d).st_uid != 0:
            return 3
    changed = False
    for path, (mode, text) in FILES.items():
        try:
            same = open(path, "rb").read() == text.encode()
        except OSError:
            same = False
        if not same:
            os.makedirs(os.path.dirname(path), exist_ok=True)
            put(path, mode, text.encode())
            changed = True
    put(os.path.join(mine, bid + "." + ext), 0o755, data)
    other = os.path.join(mine, bid + (".py" if ext == "sh" else ".sh"))
    if os.path.exists(other):
        os.unlink(other)
    if shutil.which("restorecon"):
        subprocess.run(["restorecon", "-R", HOME, UNIT, DROP, RULE], capture_output=True)
    if changed:
        subprocess.run(["systemctl", "daemon-reload"], check=True)
    return 0


def off():
    shutil.rmtree(COPIES, ignore_errors=True)
    for path in FILES:
        try:
            os.unlink(path)
        except FileNotFoundError:
            pass
    subprocess.run(["systemctl", "daemon-reload"])
    return 0


if __name__ == "__main__":
    a = sys.argv[1:]
    sys.exit(keep(*a[1:]) if len(a) == 3 and a[0] == "keep" else off() if a == ["off"] else 2)

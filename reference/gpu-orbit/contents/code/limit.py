#!/usr/bin/env python3
"""Set the battery charge limit.

  limit.py N        -> asusctl battery limit N, then G-Helper's config.json "charge_limit" = N (that key
                       only, atomic), so G-Helper's next start applies the same limit
  limit.py 100 once -> asusctl battery oneshot (asusd charges to 100 % once and puts the old limit back);
                       G-Helper's config is left alone

Where asusctl isn't the backend (backend.py: Debian, Ubuntu), the limit goes straight to the battery's
charge_control_end_threshold, which G-Helper's udev rule lets the user write and G-Helper writes itself; "once" keeps the
old limit in ~/.local/share/gpu-orbit/oneshot.json, and the helper puts it back when the battery is full (battery.py).

Waits up to 8 s for the battery to report the new limit. Prints one line: "ok N" or "failed N <why>",
exit status 0 / 1. Never writes firmware and never restarts G-Helper.
"""
import glob, json, os, re, subprocess, sys, time

CONFIG = os.path.expanduser("~/.config/ghelper/config.json")
ONESHOT = os.path.expanduser("~/.local/share/gpu-orbit/oneshot.json")


def threshold():
    import backend
    for p in backend.thresholds():
        try:
            return int(open(p).read().strip())
        except (OSError, ValueError):
            pass
    return -1


def write_threshold(n):
    """The direct route: every battery's limit file. None, or why not."""
    import backend
    files = backend.thresholds()
    if not files:
        return "no charge limit here"
    for p in files:
        try:
            with open(p, "w") as f:
                f.write(str(n))
        except OSError as e:
            return f"can't write the limit ({e.strerror}; is G-Helper's udev rule installed?)"
    return None


def set_config_key(n):
    """Change only "charge_limit" in G-Helper's config, keeping every other byte as it is."""
    try:
        text = open(CONFIG).read()
    except OSError as e:
        return f"config unreadable ({e.strerror})"
    new, count = re.subn(r'("charge_limit"\s*:\s*)\d+', lambda m: m.group(1) + str(n), text, count=1)
    if count != 1:
        return "config has no charge_limit"
    if new == text:
        return None
    tmp = CONFIG + ".gpu-orbit.tmp"
    st = os.stat(CONFIG)
    with open(tmp, "w") as f:
        f.write(new)
    os.chmod(tmp, st.st_mode & 0o7777)
    os.replace(tmp, CONFIG)
    return None


def main():
    if len(sys.argv) < 2 or not sys.argv[1].isdigit():
        print("failed ? usage")
        return 1
    n = int(sys.argv[1])
    once = len(sys.argv) > 2 and sys.argv[2] == "once"
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import sim                                # a simulated laptop: nothing here touches this one
    if sim.name():
        sim.command(["limit", str(n)])
        print(f"ok {n}")
        return 0
    if not 20 <= n <= 100:
        print(f"failed {n} out of range")
        return 1
    import backend
    if backend.name() == "direct":
        if once:
            base = threshold()
            if base < 100 and not os.path.exists(ONESHOT):
                os.makedirs(os.path.dirname(ONESHOT), exist_ok=True)
                with open(ONESHOT, "w") as f:
                    json.dump({"base": base, "t": time.time()}, f)
            n = 100
        why = write_threshold(n)
        if why:
            print(f"failed {n} {why}")
            return 1
        if not once and os.path.exists(ONESHOT):
            os.remove(ONESHOT)                # a limit set by hand replaces the one to go back to
    else:
        cmd = ["asusctl", "battery", "oneshot"] if once else ["asusctl", "battery", "limit", str(n)]
        try:
            r = subprocess.run(cmd, capture_output=True, text=True, timeout=10)
        except (OSError, subprocess.TimeoutExpired) as e:
            print(f"failed {n} asusctl: {e}")
            return 1
        if r.returncode != 0:
            print(f"failed {n} asusctl: {(r.stderr or r.stdout).strip()[:120]}")
            return 1
    if not once:
        why = set_config_key(n)
        if why:
            print(f"failed {n} {why}")
            return 1
    for _ in range(32):
        if threshold() == n:
            print(f"ok {n}" + (" once" if once else ""))
            return 0
        time.sleep(0.25)
    print(f"failed {n} battery reports {threshold()}")
    return 1


if __name__ == "__main__":
    sys.exit(main())

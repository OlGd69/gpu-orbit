#!/usr/bin/env python3
"""Fn+Esc -> toggle G-Helper's FN-Lock, as printed on the key.

G-Helper Linux does FN-Lock in software and grabs the keyboard, so Fn+Esc never reaches anything
else, and G-Helper itself ignores it (its toggle is Super+F2). The keyboard also sends its Fn
hotkeys as a one-byte ASUS vendor report (ID 0x5a; Fn+Esc = 0x4e) on its hidraw node, which
anyone can read. This reads that node, looks ONLY at report 0x5a (every other report, i.e.
ordinary typing, is dropped unread), and on Fn+Esc clicks G-Helper's own "FN-Lock" tray entry
through ghmenu.py, so G-Helper does the toggle and keeps its state and OSD.

Runs inside the helper service (helper.py, gpu-orbit-helper.service) since v1.82; `fnesc.py toggle` is the
menu tile's one-shot.
Reopens the device after sleep or a USB reset. Logs to the journal.
"""
import glob, json, os, select, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
FN_ESC = 0x4E


def find_node():
    for h in sorted(glob.glob("/sys/class/hidraw/hidraw*")):
        try:
            ev = open(h + "/device/uevent").read()
            desc = open(h + "/device/report_descriptor", "rb").read().hex()
        except OSError:
            continue
        if "00000B05:" in ev.upper() and "0631ff" in desc and "855a" in desc:
            return "/dev/" + os.path.basename(h)
    return None


STATE = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "gpu-orbit", "fnlock")


def menu_state():
    """G-Helper's FN-Lock tick (it doesn't save the toggle to config.json): "on", "off" or ""."""
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "ghmenu.py"), "list"],
                       capture_output=True, text=True, timeout=10)
    try:
        for it in json.loads(r.stdout)["items"]:
            if it["label"] == "FN-Lock" and it["checked"] is not None:
                return "on" if it["checked"] else "off"
    except (ValueError, KeyError):
        pass
    return ""


def toggle(src="Fn+Esc"):
    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "ghmenu.py"), "click", "0", "FN-Lock"],
                       capture_output=True, text=True, timeout=10)
    print(src + ":", (r.stdout or r.stderr).strip(), flush=True)
    # the widget plays "Fn Lk" with a padlock when this file changes (helper.py reads it). G-Helper's menu can still show
    # the old state for a moment
    was = (r.stdout.split(" was ") + [""])[1].strip()
    for i in range(12):
        time.sleep(0.1)
        st = menu_state()
        if st and (st != was or i == 11):
            os.makedirs(os.path.dirname(STATE), exist_ok=True)
            tmp = STATE + ".tmp"
            with open(tmp, "w") as f:
                f.write(f"{st} {int(time.time() * 1000)}")
            os.replace(tmp, STATE)
            print("FN-Lock", st, flush=True)
            return


def main(told=lambda: None):
    """told: called after each toggle (the helper reads the state at once)."""
    last = 0.0
    while True:
        node = find_node()
        if not node:
            time.sleep(5)
            continue
        try:
            fd = os.open(node, os.O_RDONLY | os.O_NONBLOCK)
        except OSError as e:
            print("can't open", node, e, flush=True)
            time.sleep(5)
            continue
        print("listening on", node, flush=True)
        try:
            while True:
                r, _, _ = select.select([fd], [], [], 30)
                if not r:
                    continue
                d = os.read(fd, 64)
                if not d:
                    break
                if d[0] != 0x5A:            # not the hotkey report: drop it
                    continue
                if len(d) > 1 and d[1] == FN_ESC and time.time() - last > 0.4:
                    last = time.time()
                    try:
                        toggle()
                        told()
                    except Exception as e:  # never die on a G-Helper hiccup
                        print("toggle failed:", e, flush=True)
        except OSError as e:
            print("device gone:", e, flush=True)
        finally:
            os.close(fd)
        time.sleep(1)


if __name__ == "__main__":
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import sim
    if len(sys.argv) > 1 and sys.argv[1] == "toggle" and sim.name():
        sim.click("FN-Lock")
    elif len(sys.argv) > 1 and sys.argv[1] == "toggle":      # the menu's FN-Lock tile
        toggle("tile")
    else:
        main()

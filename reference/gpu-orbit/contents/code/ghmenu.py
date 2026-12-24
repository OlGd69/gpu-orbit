#!/usr/bin/env python3
"""G-Helper's tray menu, driven over D-Bus (com.canonical.dbusmenu).

G-Helper's tray icon is kept out of Plasma's tray (see ghelper-notray.sh), but Avalonia still
exports the tray's menu object on G-Helper's own connection, so the widget can show the same
entries in its right-click menu and "click" them without opening any window.

  ghmenu.py list                 -> one JSON line: {"items": [{id, label, enabled, sep, checked}]}
  ghmenu.py click <id> <label>   -> clicks the entry (label must still match; ids can change)

This G-Helper build has no CLI for modes, so the tray menu is the only window-less control.
"""
import json, os, sys, time
from gi.repository import Gio, GLib

IFACE = "com.canonical.dbusmenu"
ROOT = "/net/avaloniaui/dbusmenu"
SKIP = {"Quit", "B&W Tray Icon"}         # Quit would stop the background work; no tray to restyle
CACHE = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "gpu-orbit", "ghmenu-target")
CHECK = "\u2713"

bus = Gio.bus_get_sync(Gio.BusType.SESSION)


def call(dest, path, iface, method, args=None, sig=None, timeout=800):
    return bus.call_sync(dest, path, iface, method, args,
                         GLib.VariantType(sig) if sig else None, 0, timeout, None).unpack()


def pids_of_interest():
    """G-Helper itself (if it's on the normal bus) and the xdg-dbus-proxy that carries it."""
    out = set()
    for p in os.listdir("/proc"):
        if not p.isdigit():
            continue
        try:
            cmd = open(f"/proc/{p}/cmdline", "rb").read().split(b"\0")
        except OSError:
            continue
        exe = os.path.basename(cmd[0].decode(errors="ignore")) if cmd and cmd[0] else ""
        if exe == "ghelper" or (exe == "xdg-dbus-proxy" and b"ghelper-bus.sock" in b" ".join(cmd)):
            out.add(int(p))
    return out


def layout(dest, path):
    _rev, root = call(dest, path, IFACE, "GetLayout", GLib.Variant("(iias)", (0, -1, [])))
    return root


def is_tray_menu(root):
    labels = {k[1].get("label", "") for k in root[2]}
    return "Quit" in labels and "Settings" in labels


def find_target():
    try:                                      # cached from last time, if it still answers
        dest, path = open(CACHE).read().split()
        if is_tray_menu(layout(dest, path)):
            return dest, path
    except Exception:
        pass
    pids = pids_of_interest()
    if not pids:
        return None
    (names,) = call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames")
    for n in names:
        if not n.startswith(":"):
            continue
        try:
            (pid,) = call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                          "GetConnectionUnixProcessID", GLib.Variant("(s)", (n,)))
            if pid not in pids:
                continue
            (xml,) = call(n, ROOT, "org.freedesktop.DBus.Introspectable", "Introspect", timeout=500)
            for node in Gio.DBusNodeInfo.new_for_xml(xml).nodes:
                path = f"{ROOT}/{node.path}"
                try:
                    if is_tray_menu(layout(n, path)):
                        os.makedirs(os.path.dirname(CACHE), exist_ok=True)
                        open(CACHE, "w").write(f"{n} {path}")
                        return n, path
                except GLib.Error:
                    pass
        except GLib.Error:
            continue
    return None


def clean(label):
    """'✓ FN-Lock' -> ('FN-Lock', True), '   B&W Tray Icon' -> ('B&W Tray Icon', False)."""
    s = label.replace("__", "\0").replace("_", "").replace("\0", "_")     # dbusmenu mnemonics
    if s.startswith(CHECK):
        return s[1:].strip(), True
    if s.startswith("   "):
        return s.strip(), False
    return s.strip(), None


def items(root):
    out = []
    for i, props, _kids in root[2]:
        if not props.get("visible", True):
            continue
        if props.get("type") == "separator":
            if out and not out[-1]["sep"]:
                out.append({"id": i, "label": "", "enabled": True, "sep": True, "checked": None})
            continue
        label, checked = clean(props.get("label", ""))
        if label in SKIP:
            continue
        out.append({"id": i, "label": label, "enabled": bool(props.get("enabled", True)),
                    "sep": False, "checked": checked})
    while out and out[-1]["sep"]:
        out.pop()
    return out


def listing():
    """{"items": [...]} as `ghmenu.py list` prints it (the helper calls this in-process)."""
    import sim
    if sim.name():
        return sim.menu()
    t = find_target()
    return {"items": items(layout(*t)) if t else []}


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else "list"
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import sim
    if sim.name():                            # a simulated laptop's own menu
        if cmd == "click" and len(sys.argv) > 3:
            print(sim.click(sys.argv[3]))
        else:
            print(json.dumps(sim.menu()))
        return 0
    t = find_target()
    if cmd == "list":
        print(json.dumps({"items": items(layout(*t)) if t else []}, ensure_ascii=False))
        return 0
    if cmd == "click" and len(sys.argv) > 3 and t:
        want_id, want_label = int(sys.argv[2]), sys.argv[3]
        # Avalonia rebuilds the menu (new ids) on AboutToShow, so call it BEFORE reading the
        # layout, then match by label: never send an id read before the rebuild.
        try:
            call(*t, IFACE, "AboutToShow", GLib.Variant("(i)", (0,)))
        except GLib.Error:
            pass
        its = [x for x in items(layout(*t)) if not x["sep"]]
        hits = [x for x in its if x["label"] == want_label]
        if len(hits) != 1 or not hits[0]["enabled"]:
            print(f"no single enabled entry {want_label!r}", file=sys.stderr)
            return 1
        hit = hits[0]
        call(*t, IFACE, "Event", GLib.Variant("(isvu)", (hit["id"], "clicked", GLib.Variant("i", 0),
                                                       int(time.time()))))
        was = {True: " was on", False: " was off"}.get(hit["checked"], "")
        print(f"clicked {hit['id']} {hit['label']!r}{was}")
        return 0
    return 1


if __name__ == "__main__":
    sys.exit(main())

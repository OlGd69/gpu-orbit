#!/usr/bin/env python3
"""The menu's own buttons ("Add your own"): a script or program the user picked, run by its tile. The widget only ever names a
button; what that runs is kept here (scripts.json). Without admin the user's own file runs, as the user, with no terminal; edits
to it count at once. With admin: scripts_root.py. On a simulated laptop nothing is run.

  scripts.py picture <file>   -> JSON: a 64 px picture of it for a tile (its own process: it may be any file)

"""
import base64, json, os, re, secrets, signal, subprocess, sys, threading, time, unicodedata

DIR = os.path.expanduser("~/.local/share/gpu-orbit")
LIST, ICONS = os.path.join(DIR, "scripts.json"), os.path.join(DIR, "script-icons.json")
OUT = os.path.expanduser("~/.cache/gpu-orbit/scripts")
ROOT_COPIES, ROOT_OUT = "/usr/local/lib/gpu-orbit/scripts", "/run/gpu-orbit-scripts"
MOST, MOST_ICONS, TOO_BIG = 8, 15, 64 * 1024
OUT_MOST = 256 * 1024
ID, ICON = re.compile(r"[0-9a-f]{8}"), re.compile(r"[a-z0-9_]{1,40}")


def log(*a):
    print("scripts:", *a, flush=True)


def simulated():
    import sim
    return bool(sim.name())


def kind_of(path):
    """'program' (opened), 'sh' or 'py' (run, may be admin), '' (neither); and its bytes for the last two."""
    if path.lower().endswith(".desktop"):
        return "program", b""
    with open(path, "rb") as f:
        head = f.read(4)
        if head == b"\x7fELF":
            return ("program" if os.access(path, os.X_OK) else ""), b""
        data = head + f.read(TOO_BIG)
    if len(data) > TOO_BIG:
        raise ValueError("That file is too big")
    if text_of(data) is None:
        return "", b""
    ext = os.path.splitext(path)[1].lower()
    if ext == ".py":
        return "py", data
    return ("sh" if ext in (".sh", ".bash") or data.startswith(b"#!") else ""), data


def text_of(data):
    """All of it, to be read before it is added. What wouldn't show, or would show the rest in another order, is spelled out."""
    try:
        s = data.decode("utf-8")
    except UnicodeDecodeError:
        return None
    if "\0" in s or not s.strip():
        return None
    out = []
    for c in s.replace("\r\n", "\n"):
        if c == "\n":
            out.append(c)
        elif c == "\t":
            out.append("    ")
        elif unicodedata.category(c) in ("Cc", "Cf", "Zl", "Zp"):
            out.append(f"[U+{ord(c):04X}]")
        else:
            out.append(c)
    return "".join(out)


def command_for(path, kind, data):
    if data.startswith(b"#!"):
        return [path] if os.access(path, os.X_OK) else data[2:].split(b"\n", 1)[0].decode(errors="replace").split() + [path]
    return ["python3", path] if kind == "py" else ["bash", path]


def user():
    import pwd
    return pwd.getpwuid(os.getuid()).pw_name


def load(path, empty):
    try:
        with open(path) as f:
            v = json.load(f)
        return v if isinstance(v, type(empty)) else empty
    except (OSError, ValueError):
        return empty


def save(path, v):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "w") as f:
        json.dump(v, f, indent=1)
    os.replace(path + ".tmp", path)


class Scripts:
    def __init__(self, tell):
        self.tell = tell                    # called with latest() after each change
        self.lock = threading.RLock()
        self.items = [b for b in load(LIST, []) if isinstance(b, dict) and ID.fullmatch(str(b.get("id", ""))) and b.get("path")][:MOST]
        self.icons = {k: v for k, v in load(ICONS, {}).items() if re.fullmatch(r"i[0-9a-f]{8}", k) and isinstance(v, dict)}
        self.phase = {}                     # id -> run | done | failed | gone; none: at rest
        self.stops = {}
        self.picked = None                  # (path, kind, bytes) as it was shown
        self.busy = False                   # an approval is open

    def latest(self):
        with self.lock:
            return {"most": MOST, "icons": self.icons,
                    "items": [{"id": b["id"], "name": b["name"], "icon": b["icon"], "color": b["color"], "admin": b["admin"], "ask": b["ask"],
                               "file": os.path.basename(b["path"]), "phase": self.phase.get(b["id"], "")} for b in self.items]}

    def changed(self):
        self.tell(self.latest())

    def summary(self):
        return f"{len(self.items)}, {sum(b['admin'] for b in self.items)} with admin" if self.items else "none"

    def find(self, bid):
        return next((b for b in self.items if b["id"] == bid), None)

    def set(self, bid, what):
        with self.lock:
            if what:
                self.phase[bid] = what
            elif self.phase.get(bid) != "run":
                self.phase.pop(bid, None)
        self.changed()

    # what the widget asks: {"do": ..., ...} -> its answer
    def ask(self, q):
        do, bid = q.get("do"), str(q.get("id", ""))
        if do == "pick":
            return self.pick(str(q.get("file", "")), bool(q.get("admin")))
        if do == "save":
            return self.save(q)
        if do == "icon":
            return self.add_icon(str(q.get("file", "")))
        if do == "unicon":
            with self.lock:
                if bid not in self.icons or any(b["icon"] == bid for b in self.items):
                    return {"error": "in use"}
                del self.icons[bid]
                save(ICONS, self.icons)
            self.changed()
            return {"ok": True}
        with self.lock:
            b = self.find(bid)
        if not b:
            return {"error": "no such button"}
        if do == "load":
            return self.pick(b["path"], b["admin"])
        if do == "run":
            return self.run(b)
        if do == "stop":
            stop = self.stops.get(bid)
            if stop:
                threading.Thread(target=stop, daemon=True).start()
            return {"ok": True}
        if do == "log":
            self.set(bid, "")
            f = self.output(b)
            if os.path.isfile(f):
                subprocess.Popen(["xdg-open", f], start_new_session=True, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            return {"ok": True}
        if do == "remove":
            with self.lock:
                if self.phase.get(bid) == "run":
                    return {"error": "running"}
                self.items.remove(b)
                self.phase.pop(bid, None)
                save(LIST, self.items)
            try:
                os.unlink(self.output(b))
            except OSError:
                pass
            if b["admin"]:
                threading.Thread(target=self.drop, args=(bid,), daemon=True).start()
            log(bid, "removed")
            self.changed()
            return {"ok": True}
        return {"error": "unknown"}

    # ---- a file
    def pick(self, path, admin):
        if simulated():
            path, kind, data = "/simulated/close-browser.sh", "sh", b"#!/bin/bash\n# close the browser\npkill -x firefox || true\n"
        else:
            if path.startswith("file://"):
                from urllib.parse import unquote
                path = unquote(path[7:])
            path = os.path.abspath(path)
            if not os.path.isfile(path):
                return {"error": "File not found"}
            try:
                kind, data = kind_of(path)
            except ValueError as e:
                return {"error": str(e)}
            except OSError:
                return {"error": "Can\u2019t read that file"}
        if not kind or admin and kind == "program":
            return {"error": "Not a script"}
        with self.lock:
            self.picked = (path, kind, data)
        return {"file": os.path.basename(path), "program": kind == "program",
                "text": path if kind == "program" else text_of(data).rstrip("\n")}

    def add_icon(self, path):
        if simulated():
            v = {"light": "", "error": "Can\u2019t read that file"}
        else:
            try:
                r = subprocess.run([sys.executable, "-I", "-B", os.path.abspath(__file__), "picture", path], capture_output=True, text=True, timeout=15)
                v = json.loads(r.stdout)
            except (OSError, ValueError, subprocess.SubprocessError):
                v = {"error": "Can\u2019t read that file"}
        if v.get("error"):
            return v
        with self.lock:
            same = next((k for k, x in self.icons.items() if x == v), None)
            if not same:
                if len(self.icons) >= MOST_ICONS:                # the oldest that no button has makes room
                    old = next((k for k in self.icons if not any(b["icon"] == k for b in self.items)), None)
                    if old is None:
                        return {"error": "Can\u2019t read that file"}
                    del self.icons[old]
                same = "i" + secrets.token_hex(4)
                self.icons[same] = v
                save(ICONS, self.icons)
        self.changed()
        return {"icon": same}

    # ---- adding one
    def kept(self, bid, kind, data):
        """This very content is the approved one."""
        try:
            with open(f"{ROOT_COPIES}/{user()}/{bid}.{kind}", "rb") as f:
                return f.read() == data and os.stat(f.fileno()).st_uid == 0
        except OSError:
            return False

    def save(self, q):
        no = {"error": "Couldn\u2019t add it"}
        icon, color, admin, ask, bid = str(q.get("icon", "")), str(q.get("color", "")), bool(q.get("admin")), bool(q.get("ask")), str(q.get("id", ""))
        if not (icon in self.icons or ICON.fullmatch(icon) and not re.fullmatch(r"i[0-9a-f]{8}", icon)) or not re.fullmatch(r"(#[0-9a-f]{6}|none)?", color):
            return no
        with self.lock:
            if not self.picked:
                return {"error": "Choose a script"}
            path, kind, data = self.picked
            old = self.find(bid) if bid else None
            if bid and not old or not old and len(self.items) >= MOST or self.busy:
                return no
            self.busy = True
        try:
            name = "".join(c for c in str(q.get("name", "")) if unicodedata.category(c)[0] != "C").strip()
            name = (name or os.path.splitext(os.path.basename(path))[0])[:24].strip()
            b = {"id": bid or secrets.token_hex(4), "name": name, "icon": icon, "color": color, "admin": admin, "ask": ask, "path": path, "kind": kind}
            if admin and kind == "program":
                return {"error": "Only scripts can run as admin"}
            if admin and simulated():
                time.sleep(2)
            elif admin and not self.kept(b["id"], kind, data):
                why = self.approve(b, data)
                if why:
                    log(b["id"], "not added:", why)
                    return {"error": why}
            with self.lock:
                at = next((i for i, x in enumerate(self.items) if x["id"] == b["id"]), -1)
                drop = at >= 0 and self.items[at]["admin"] and not admin
                if at >= 0:
                    self.items[at] = b
                else:
                    self.items.append(b)
                if self.phase.get(b["id"]) != "run":
                    self.phase.pop(b["id"], None)
                save(LIST, self.items)
        finally:
            self.busy = False
        if drop:
            self.drop(b["id"])
        log(b["id"], "saved,", kind + (", admin" if admin else ""))
        self.changed()
        return {"id": b["id"]}

    def approve(self, b, data):
        """The system asks for the password. "": the copy is there now."""
        root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "scripts_root.py")
        try:
            r = subprocess.run(["pkexec", "/usr/bin/python3", "-I", "-B", root, "keep", b["id"], b["kind"]], input=data, capture_output=True, timeout=600)
        except (OSError, subprocess.SubprocessError) as e:
            log("pkexec:", repr(e))
            return "Couldn\u2019t add it"
        if r.returncode in (126, 127):              # closed, or refused
            return "Authentication failed"
        if r.returncode:
            log("scripts_root:", r.returncode, r.stderr.decode(errors="replace")[-300:])
        return "" if self.kept(b["id"], b["kind"], data) else "Couldn\u2019t add it"

    def unit(self, what, unit, bid):
        return subprocess.run(["systemctl", "--no-ask-password", what, f"{unit}@{user()}-{bid}.service"], capture_output=True, text=True, stdin=subprocess.DEVNULL)

    def drop(self, bid):
        if simulated() or not os.path.isdir(ROOT_COPIES):
            return
        r = self.unit("start", "gpu-orbit-script-drop", bid)
        if r.returncode:
            log("the approved copy of", bid, "is still there:", r.stderr.strip()[-200:])

    # ---- running one
    def output(self, b):
        return f"{ROOT_OUT}/{user()}-{b['id']}.txt" if b["admin"] and not simulated() else os.path.join(OUT, b["id"] + ".txt")

    def run(self, b):
        with self.lock:
            if self.phase.get(b["id"]) == "run":
                return {"error": "running"}
            self.phase[b["id"]] = "run"
        self.changed()
        threading.Thread(target=self.go, args=(b,), daemon=True).start()
        return {"ok": True}

    def go(self, b):
        t0, end, bid = time.monotonic(), "failed", b["id"]
        try:
            end = self.work(b)
        except Exception as e:
            log(bid, repr(e))
        with self.lock:
            self.stops.pop(bid, None)
            self.phase[bid] = end
        log(bid, end, f"after {time.monotonic() - t0:.1f} s")
        self.changed()
        if end == "done":
            time.sleep(2)
            with self.lock:
                if self.phase.get(bid) != "done":
                    return
            self.set(bid, "")

    def work(self, b):
        bid = b["id"]
        if simulated():
            time.sleep(1.5)
            return "done"
        if b["admin"]:
            self.stops[bid] = lambda: self.unit("stop", "gpu-orbit-script", bid)
            r = self.unit("start", "gpu-orbit-script", bid)
            if r.returncode:
                log(bid, r.stderr.strip()[-200:])
            return "done" if r.returncode == 0 else "failed"
        path = b["path"]
        if not os.path.isfile(path):
            return "gone"
        os.makedirs(OUT, mode=0o700, exist_ok=True)
        out = self.output(b)
        kind, data = kind_of(path)
        with open(out, "wb") as f:
            pass
        with open(out, "ab", buffering=0) as f:
            if kind == "program":
                cmd = ["gio", "launch", path] if path.lower().endswith(".desktop") else [path]
                # its own unit, so that it isn't the helper's child and outlives it
                r = subprocess.run(["systemd-run", "--user", "--collect", "--quiet", "--"] + cmd, stdin=subprocess.DEVNULL, stdout=f, stderr=f)
                return "done" if r.returncode == 0 else "failed"
            if not kind:
                f.write(b"Not a script\n")
                return "failed"
            try:
                p = subprocess.Popen(command_for(path, kind, data), cwd=os.path.dirname(path), stdin=subprocess.DEVNULL, stdout=f, stderr=f, start_new_session=True)
            except OSError as e:
                f.write((str(e) + "\n").encode())
                return "failed"

            def stop():
                for sig in (signal.SIGTERM, signal.SIGKILL):
                    try:
                        os.killpg(p.pid, sig)
                    except ProcessLookupError:
                        return
                    try:
                        p.wait(3)
                        return
                    except subprocess.TimeoutExpired:
                        pass
            self.stops[bid] = stop
            while True:                             # until the script itself ends, not what it started
                try:
                    code = p.wait(1)
                    break
                except subprocess.TimeoutExpired:
                    if os.fstat(f.fileno()).st_size > OUT_MOST:
                        os.ftruncate(f.fileno(), 0)
            f.write(f"\n(exit code {code})\n".encode())
        return "done" if code == 0 else "failed"


def picture(path):
    """A picture for a tile, 64 x 64 at most. One colour on nothing: only its shape counts, in the three colours of a tile's text."""
    import gi
    gi.require_version("GdkPixbuf", "2.0")
    from gi.repository import GdkPixbuf, GLib
    if path.startswith("file://"):
        from urllib.parse import unquote
        path = unquote(path[7:])
    bad = {"error": "Can\u2019t read that file"}
    try:
        if os.path.getsize(path) > 8 * 1024 * 1024:
            return {"error": "That file is too big"}
        p = GdkPixbuf.Pixbuf.new_from_file_at_scale(path, 64, 64, True)
    except (OSError, GLib.Error):
        return bad
    p = p.add_alpha(False, 0, 0, 0)
    w, h, stride, px = p.get_width(), p.get_height(), p.get_rowstride(), p.get_pixels()
    rows = [px[y * stride:y * stride + w * 4] for y in range(h)]
    lo, hi, clear = [255] * 3, [0] * 3, 0
    for r in rows:
        for i in range(0, len(r), 4):
            a = r[i + 3]
            if a < 128:
                clear += 1
                continue
            for c in range(3):
                v = r[i + c]
                lo[c], hi[c] = min(lo[c], v), max(hi[c], v)

    def uri(rgb=None):
        if rgb is None:
            q = p
        else:
            b = bytearray()
            for r in rows:
                for i in range(0, len(r), 4):
                    b += bytes((*rgb, r[i + 3]))
            q = GdkPixbuf.Pixbuf.new_from_bytes(GLib.Bytes.new(bytes(b)), GdkPixbuf.Colorspace.RGB, True, 8, w, h, w * 4)
        ok, buf = q.save_to_bufferv("png", [], [])
        return "data:image/png;base64," + base64.b64encode(buf).decode()
    if clear == w * h:
        return bad
    if clear > w * h * 0.05 and all(b - a <= 24 for a, b in zip(lo, hi)):
        return {"off": uri((0xe6, 0xe1, 0xe5)), "on": uri((0x38, 0x1e, 0x72)), "ink": uri((0x1b, 0x1b, 0x1f))}
    v = uri()
    return {"off": v, "on": v, "ink": v}


if __name__ == "__main__":
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    if sys.argv[1:2] == ["picture"]:
        print(json.dumps(picture(sys.argv[2])))
    else:
        print(__doc__)

#!/usr/bin/env python3
"""GPU Orbit (Linux): the 2024 and later Strix and SCAR keyboards, lit through HID LampArray (port of G-Helper's AsusLampArray.cs).

Their light bar, and with some firmware the whole keyboard, ignores the 5D BC packets of perkey.py. A LampArray says itself
how many lamps it has and where each one is, so the waves need no key table here. The animation takes the array over from
the firmware (control 0); restore() hands it back, unless G-Helper itself paints the keys.

Reports, from a base of 0x00 or 0x40: +1 how many lamps, +2 pick a lamp, +3 its place and purpose, +4 colours for up to 8
lamps, +6 who is in control (1 the firmware, 0 us).
The lamps' places are read once and kept in the cache (lamps.json): reading them takes two reports for each.

GPU_ORBIT_LAMPS=0|1 rules the model list out or in (tests).   lamps.py   prints what is found, without lighting anything
"""
import fcntl, json, os, struct, sys, time

import perkey

MODELS = ("G614", "G615", "G634", "G635", "G814", "G815", "G834", "G835")
MULTI = 8
KEY = 0x01                      # lamp purpose: lights a key


def wanted(model):
    forced = os.environ.get("GPU_ORBIT_LAMPS")
    return forced == "1" if forced in ("0", "1") else any(m in model.upper() for m in MODELS)


def _get(n):
    return (3 << 30) | (n << 16) | (ord("H") << 8) | 0x07


def find():
    """(path, base, {report: length}, id) of the LampArray, or None."""
    for path, pid, desc in perkey.nodes():
        for base in (0x00, 0x40):
            size = {r: perkey.feature_len(desc, base + r) for r in (1, 2, 3, 4, 6)}
            if size[1] >= 3 and size[2] >= 3 and size[3] >= 29 and size[4] >= 51 and size[6] >= 2:
                return path, base, size, pid
    return None


class Hid:
    """The array's node."""

    def __init__(self, path):
        self.fd = os.open(path, os.O_RDWR)

    def set(self, buf):
        fcntl.ioctl(self.fd, perkey.set_feature(len(buf)), bytearray(buf))

    def get(self, rid, n):
        buf = bytearray(n)
        buf[0] = rid
        fcntl.ioctl(self.fd, _get(n), buf)
        return bytes(buf)

    def close(self):
        os.close(self.fd)


class Lamps:
    """Stands in for perkey.Keys: at (where each lamp is), send(deck), forget(), ok, failed, close()."""

    def __init__(self, cache, hid=None, aura=None, found=None):
        """hid, aura and found: stand-ins for tests."""
        self.hid, self.aura, self.at, self.key = hid, aura, [], []
        self.failed, self.last, self.held = 0, None, False
        f = found or find()
        if not f:
            return
        path, self.base, self.size, pid = f
        try:
            self.hid = hid or Hid(path)
            self.aura = aura or perkey.Keys()
            n = struct.unpack_from("<H", self.hid.get(self.base + 1, self.size[1]), 1)[0]
            if 0 < n <= 512:
                self._place(self._raw(cache, "%s-%02x-%d" % (pid, self.base, n), n))
        except (OSError, ValueError, struct.error):
            self.at, self.key = [], []

    def _raw(self, cache, name, n):
        """[x, y, purposes] of every lamp, in micrometres."""
        f = os.path.join(cache, "lamps.json")
        try:
            with open(f) as o:
                d = json.load(o)
            if d["id"] == name and len(d["lamps"]) == n:
                return [(int(x), int(y), int(p)) for x, y, p in d["lamps"]]
        except (OSError, ValueError, KeyError, TypeError):
            pass
        out = []
        for i in range(n):
            pick = bytearray(self.size[2])
            struct.pack_into("<BH", pick, 0, self.base + 2, i)
            self.hid.set(pick)
            r = self.hid.get(self.base + 3, self.size[3])
            x, y = struct.unpack_from("<ii", r, 3)
            out.append((x, y, struct.unpack_from("<I", r, 19)[0]))
        with open(f + ".tmp", "w") as o:
            json.dump({"id": name, "lamps": out}, o)
        os.replace(f + ".tmp", f)
        return out

    def _place(self, raw):
        """Places in 0..1 over the keys, as perkey.AT has them; the light bar's and logo's lie at the edges they are nearest to.
        t: each lamp's place from left to right among its own kind, which G-Helper blends its gradient by."""
        self.key = [bool(p & KEY) for _, _, p in raw]
        deck = [r for r, k in zip(raw, self.key) if k] or raw

        def span(rows, i):
            lo, hi = min(r[i] for r in rows), max(r[i] for r in rows)
            return lo, max(1, hi - lo)
        (x0, w), (y0, h) = span(deck, 0), span(deck, 1)
        self.at = [(min(1.0, max(0.0, (x - x0) / w)), min(1.0, max(0.0, (y - y0) / h))) for x, y, _ in raw]
        bar = [r for r, k in zip(raw, self.key) if not k] or raw
        bx, bw = span(bar, 0)
        self.t = [(r[0] - x0) / w if k else (r[0] - bx) / bw for r, k in zip(raw, self.key)]

    @property
    def ok(self):
        return bool(self.at)

    def _set(self, *data):
        buf = bytearray(self.size[data[0] - self.base])
        buf[:len(data)] = bytes(data)
        try:
            self.hid.set(buf)
            return True
        except OSError:
            self.failed += 1
            return False

    def take(self, cfg):
        """The array from the firmware, in G-Helper's order: its effect off, control 1 then 0, and what may light when."""
        self.aura.feature(b"\x5D\xC0\x03\x01")
        self.held = self._set(self.base + 6, 1) & self._set(self.base + 6, 0)
        self.aura.output(power(cfg))
        self.last = None

    def give(self):
        """Back to the firmware."""
        ok = self._set(self.base + 6, 1)
        self.held = False
        return self.aura.feature(b"\x5D\xC0\x04\x01\x01") and ok

    def forget(self):
        self.last = None

    def send(self, deck):
        """A colour for each lamp; the last report makes them all show at once."""
        cols = [perkey.Keys.bytes3(c) for c in deck]
        if cols == self.last:
            return True
        good, n = True, len(cols)
        for a in range(0, n, MULTI):
            part = cols[a:a + MULTI]
            buf = bytearray(self.size[4])
            buf[0:3] = bytes((self.base + 4, len(part), 1 if a + MULTI >= n else 0))
            for i, c in enumerate(part):
                struct.pack_into("<H", buf, 3 + 2 * i, a + i)
                buf[19 + 4 * i:23 + 4 * i] = c + b"\xFF"
            good &= self._set(*buf)
        self.last = cols if good else None
        return good

    def fill(self, c):
        return self.send([c] * len(self.at))

    def rest(self, cfg, colour, off):
        """What G-Helper has on the lamps: a colour for each, its gradient, or one colour; black while the backlight is off."""
        n = len(self.at)
        if off:
            return [(0.0, 0.0, 0.0)] * n
        c1 = perkey.colour_of(cfg.get("aura_color"), colour)
        if cfg.get("aura_mode") == perkey.CUSTOM:
            return perkey.stored_keys(cfg, n, c1)
        if cfg.get("aura_mode") == perkey.GRADIENT:
            z = perkey.gradient_zones(c1, perkey.colour_of(cfg.get("aura_color2"), c1))
            return [perkey.blend(z[:4] if k else z[4:], t) for k, t in zip(self.key, self.t)]
        return [c1] * n

    def close(self):
        for h in (self.hid, self.aura):
            if h:
                h.close()
        self.hid = self.aura = None


def power(cfg):
    """G-Helper's AuraPowerMessage: which lights stay on at boot, awake, asleep and off, from its own settings."""
    def on(when, what=""):
        return cfg.get("keyboard_" + when + what) != 0          # G-Helper's IsNotFalse

    def bits(*v):
        return sum(1 << i for i, x in enumerate(v) if x)
    times = ("boot", "awake", "sleep", "shutdown")
    keys = bits(*(on(t, z) for t in times for z in ("_logo", "")))
    bar = bits(on("awake", "_bar"), on("boot", "_bar"), on("awake", "_bar"), on("sleep", "_bar"), on("shutdown", "_bar"))
    lid = bits(*[on(t, "_lid") for t in times] * 2)
    return bytes((0x5D, 0xBD, 0x01, keys, bar, lid, lid, 0xFF))


if __name__ == "__main__":
    t0 = time.monotonic()
    f = find()
    print("LampArray:", "none" if not f else "%s, base %02x, id %s" % (f[0], f[1], f[3]))
    if f and "--read" in sys.argv:                     # picks each lamp to read its place; lights nothing
        import tempfile
        k = Lamps(tempfile.mkdtemp())
        print("%d lamps, %d of them keys, %.0f ms" % (len(k.at), sum(k.key), 1000 * (time.monotonic() - t0)))
        for i, (p, key) in enumerate(zip(k.at, k.key)):
            print("%3d %.2f %.2f %s" % (i, p[0], p[1], "key" if key else "other"))

#!/usr/bin/env python3
"""GPU Orbit (Linux): keyboards with a colour per key (port of the Windows helper's PerKey.cs and AuraHid.DirectKeys).

The same pulses as on other keyboards, but they travel. Every key runs one and the same curve, later the further it is
from where the wave starts:
  seq      left to right, two pulses            apply   left to right        once    a ring outwards from the middle
  fade     up from the space bar                cancel  right to left        release back, right to left
Key numbers are G-Helper's packetMap (Aura.cs). G-Helper's Custom mode (a colour per key, aura_keys) is kept.

The packets go straight to the keyboard's raw HID node (G-Helper's udev rule makes ASUS hidraw nodes writable), as
feature reports 5D BC, the ones G-Helper's own software effects use: nothing is stored in the keyboard.
GPU_ORBIT_PERKEY_TAP=<file> writes the packets to that file instead of the keyboard (tests).

  perkey.py frames <cmd> [hex] [rest hex]   print the deck over time as text (tests)
"""
import fcntl, glob, math, os, sys, time

COUNT, KEYS = 178, 167          # 0..166 go in packets of 16, the rest (logo, light bar) in one more
CUSTOM, GRADIENT = 28, 24       # G-Helper's modes: a colour per key; from the second colour to the first in four steps
FRAME = 0.033                   # a frame is up to 12 packets
VID = "00000B05"
# G-Helper's list; the G14's is 19b6. The Flow Z13's keyboard cover (1a30) goes before its tablet part.
PIDS = ("1a30 19b6 1854 1869 1866 1822 1837 184a 183d 8502 1807 17e0 1abe 1b4c 1b6e 1b2c 8854 1ce7 1ce6 1bf2 1bf3 "
        "1cd7 1cd8 4b42").split()
GAMMA = 2.2


def _layout():
    """Where each LED is: x and y in 0..1 over the deck. None: no such LED known, stays as it is."""
    at = [None] * COUNT
    w, h = 19.4, 8.0

    def row(y, *runs):
        for x, first, n in runs:
            for i in range(n):
                at[first + i] = (min(1.0, (x + i) / w), y / h)

    def one(x, y, k):
        at[k] = (x / w, y / h)

    row(0, (1.5, 2, 5))                                                                  # volume, mic, fan, Armoury
    row(1, (0, 21, 1), (1.7, 23, 4), (6, 28, 4), (10.3, 33, 4), (14.4, 37, 5))           # Esc, F1-F12, Del..Home
    row(2, (0, 42, 14), (13.7, 56, 1), (14.4, 57, 1), (15.4, 58, 5))                     # `1..=, Backspace, numpad
    row(3, (0.2, 63, 1), (1.5, 64, 13), (15.4, 79, 5))                                   # Tab, Q..\
    row(4, (0.3, 84, 1), (1.75, 85, 12), (13, 97, 1), (13.7, 98, 1), (14.4, 99, 1), (15.4, 100, 5))   # Caps, A..#, Enter
    row(5, (0.4, 105, 1), (1.3, 106, 11), (12.5, 117, 1), (13.2, 118, 1), (13.9, 119, 1), (14.9, 139, 1), (15.4, 121, 5))
    row(6, (0, 126, 4), (6.5, 131, 1), (9.5, 135, 4), (15.4, 142, 1), (17, 144, 3))     # Ctrl..Alt, Space, AltGr..
    row(6.5, (13.9, 159, 3))                                                             # arrows
    one(14.9, 5, 120); one(13.9, 6.5, 140); one(14.9, 6.5, 141); one(15.9, 6.5, 143)    # where other models have them
    for x, k in ((0, 174), (3.2, 173), (6.4, 172), (13, 171), (16.2, 170), (19.4, 169)):
        one(x, 8, k)                                                                     # light bar
    one(19.4, 7, 0); one(9.7, 0, 167); one(0, 0, 176); one(19.4, 0, 177)                # keystone, logo, lid
    return at


AT = _layout()
HALF, DIM = 0.28, 0.32


def mix(a, b, t):
    pa = [(v / 255.0) ** (1 / GAMMA) for v in a]
    pb = [(v / 255.0) ** (1 / GAMMA) for v in b]
    return tuple(255.0 * (pa[i] + (pb[i] - pa[i]) * t) ** GAMMA for i in range(3))


def ease(u):
    return 0.5 - 0.5 * math.cos(math.pi * u)


class Wave:
    """stops: [(t, what, colour)], what = "start" | "colour" | "rest"; delay(x, y) -> seconds."""

    def __init__(self, stops, delay):
        self.stops, self.delay = stops, delay
        self.place(AT)

    def place(self, at):
        """Where the LEDs are: this table, or what a LampArray says of itself (lamps.py)."""
        self.at = at
        self.end = self.stops[-1][0] + max(self.delay(*p) for p in at if p)


def wave(cmd, colour=None, mode=None):
    """None: this command has no animation."""
    s = [(0.0, "start", None)]
    t = [0.0]

    def arrive(c, fade):                     # a brighter edge runs ahead of the colour
        s.append((t[0] + fade * 0.45, "colour", mix(c, (255, 255, 255), 0.45)))
        t[0] += fade
        s.append((t[0], "colour", c))

    def pulse(c, n, half=HALF, dim=DIM):
        for _ in range(n):
            t[0] += half; s.append((t[0], "colour", tuple(v * dim for v in c)))
            t[0] += half; s.append((t[0], "colour", c))

    def hold(d):
        t[0] += d
        s.append((t[0],) + s[-1][1:])

    def back(d, delay):
        t[0] += d
        s.append((t[0], "rest", None))
        return Wave(s, delay)

    if cmd == "release":
        return back(0.4, lambda x, y: (1 - x) * 0.25)
    if colour is None:
        return None
    c = colour
    if cmd == "seq":
        arrive(c, 0.3); pulse(c, 2)
        if mode is not None:
            arrive(mode, 0.4); hold(0.5)
        return back(0.35, lambda x, y: x * 0.45)
    if cmd == "apply":
        arrive(c, 0.4); pulse(c, 2); hold(0.2)
        return back(0.4, lambda x, y: x * 0.55)
    if cmd == "once":
        arrive(c, 0.35); pulse(c, 1, 0.42, 0.55)
        return back(0.45, lambda x, y: min(1.0, math.hypot((x - 0.42) * 1.7, (y - 0.5) * 0.8)) * 0.45)
    if cmd == "fade":
        t[0] += 0.35; s.append((t[0], "colour", c)); hold(0.7)
        return back(0.35, lambda x, y: (1 - y) * 0.45)
    if cmd == "cancel":
        arrive(c, 0.3); pulse(c, 1)
        return back(0.35, lambda x, y: (1 - x) * 0.45)
    return None


def frame(w, t, start, rest, to):
    """The whole deck at one moment, into `to`."""
    s = w.stops
    for k, p in enumerate(w.at):
        if p is None:
            continue
        own = t - w.delay(*p)
        if own <= 0:
            to[k] = start[k]; continue
        if own >= s[-1][0]:
            to[k] = rest[k]; continue
        i = 0
        while i < len(s) - 2 and s[i + 1][0] <= own:
            i += 1
        u = (own - s[i][0]) / max(1e-6, s[i + 1][0] - s[i][0])

        def of(stop):
            return start[k] if stop[1] == "start" else rest[k] if stop[1] == "rest" else stop[2]

        to[k] = mix(of(s[i]), of(s[i + 1]), ease(max(0.0, min(1.0, u))))


def colour_of(v, fallback):
    """A colour as G-Helper stores it: an ARGB number, or the same in hex."""
    try:
        v = int(v, 16) if isinstance(v, str) else int(v)
        return ((v >> 16) & 255, (v >> 8) & 255, v & 255)
    except (TypeError, ValueError):
        return fallback


def stored_keys(cfg, n, fallback):
    """The first n colours of G-Helper's Custom mode."""
    own = str(cfg.get("aura_keys", "")).split(",")
    return [colour_of(own[k], fallback) if k < len(own) and own[k] else fallback for k in range(n)]


def gradient_zones(c1, c2):
    """G-Helper's gradient on its eight zones: four for the keys, four for the light bar."""
    return [tuple(c2[i] + (c1[i] - c2[i]) * z / 3.0 for i in range(3)) for z in (0, 1, 2, 3, 2, 3, 1, 0)]


def blend(four, t):
    f = max(0.0, min(1.0, t)) * 3
    a = int(f)
    p, q = four[a], four[min(3, a + 1)]
    return tuple(p[i] + (q[i] - p[i]) * (f - a) for i in range(3))


def rest_deck(cfg, colour, bright_off):
    """What G-Helper puts on the keys: its Custom colours, its Gradient, or one colour; black while the backlight is off."""
    if bright_off:
        return [(0.0, 0.0, 0.0)] * COUNT
    mode = cfg.get("aura_mode")
    c1 = colour_of(cfg.get("aura_color"), colour)
    if mode == CUSTOM:
        return stored_keys(cfg, COUNT, c1)
    if mode == GRADIENT:
        c2 = colour_of(cfg.get("aura_color2"), c1)
        out = []
        for k in range(COUNT):
            f = min(3, int(AT[k][0] * 4)) / 3.0 if AT[k] else 1.0
            out.append(tuple(c2[i] + (c1[i] - c2[i]) * f for i in range(3)))
        return out
    return [c1] * COUNT


# ---------- the keyboard ----------
def feature_len(desc, rid, kind=0xB0):
    """Bytes in feature (0xB0) or output (0x90) report `rid`, with its id, from the report descriptor; 0 if it has none."""
    i, cur, size, count, total = 0, 0, 0, 0, 0
    while i < len(desc):
        b = desc[i]
        n = (0, 1, 2, 4)[b & 3]
        v = int.from_bytes(desc[i + 1:i + 1 + n], "little")
        tag = b & 0xFC
        if tag == 0x84:
            cur = v
        elif tag == 0x74:
            size = v
        elif tag == 0x94:
            count = v
        elif tag == kind and cur == rid:
            total += size * count
        i += 1 + n
    return 1 + total // 8 if total else 0


def nodes():
    """(path, product id, report descriptor) of every HID node of an ASUS keyboard, G-Helper's first choice first."""
    out = []
    for node in glob.glob("/sys/class/hidraw/hidraw*"):
        try:
            ev = open(node + "/device/uevent").read()
            desc = open(node + "/device/report_descriptor", "rb").read()
        except OSError:
            continue
        hid = next((l.split("=", 1)[1] for l in ev.splitlines() if l.startswith("HID_ID=")), "")
        parts = hid.split(":")
        if len(parts) != 3 or parts[1].upper() != VID:
            continue
        pid = parts[2][-4:].lower()
        if pid in PIDS:
            out.append(("/dev/" + os.path.basename(node), pid, desc))
    return sorted(out, key=lambda n: PIDS.index(n[1]))


def find():
    """(path, feature length, output length) of the keyboard's Aura node (feature report 5D), or None."""
    for path, _, desc in nodes():
        if bytes((0x85, 0x5D)) in desc:
            return path, feature_len(desc, 0x5D) or 64, feature_len(desc, 0x5D, 0x90)
    return None


def set_feature(n):
    return (3 << 30) | (n << 16) | (ord("H") << 8) | 0x06


class Keys:
    """The keyboard's Aura node, as G-Helper drives it (Aura.cs) and the Windows helper does (Hid.cs): a colour for each LED
    (ApplyDirect with keys; only packets that changed are sent), one colour, four zones, and G-Helper's hardware modes."""

    def __init__(self):
        self.tap = os.environ.get("GPU_ORBIT_PERKEY_TAP")
        self.fd, self.len, self.out, self.sent, self.failed = None, 64, 0, [None] * 12, 0
        if self.tap:
            return
        f = find()
        if f:
            try:
                self.fd = os.open(f[0], os.O_RDWR)
                self.len, self.out = max(64, f[1]), f[2] if f[2] > 1 else 0
            except OSError:
                self.fd = None

    def feature(self, payload):
        buf = bytearray(self.len)
        buf[:len(payload)] = bytes(payload)
        if self.tap:
            with open(self.tap, "a") as f:
                f.write(bytes(buf[:64]).hex() + "\n")
            return True
        try:
            fcntl.ioctl(self.fd, set_feature(len(buf)), buf)
            return True
        except OSError:
            self.failed += 1
            return False

    def output(self, payload):
        """B3/B5/B4 are output reports in G-Helper; a feature report where the node has no output report."""
        if self.tap or not self.out:
            return self.feature(payload)
        buf = bytearray(max(self.out, len(payload)))
        buf[:len(payload)] = bytes(payload)
        try:
            return os.write(self.fd, bytes(buf)) == len(buf)
        except OSError:
            self.failed += 1
            return False

    @staticmethod
    def bytes3(c):
        return bytes(max(0, min(255, round(v))) for v in c)

    def direct(self, c):
        """One colour on the whole keyboard (5D BC 01 01, RGB at 9): what G-Helper's software effects use, nothing stored."""
        return self.feature(b"\x5D\xBC\x01\x01\x00\x00\x00\x00\x00" + self.bytes3(c))

    def zones(self, c):
        """Strix and Scar: the same colour on every key and zone, light bar and logo included."""
        buf = bytearray(64)
        rgb = self.bytes3(c)
        for i in range(9, 55, 3):
            buf[i:i + 3] = rgb
        buf[0:6] = b"\x5D\xBC\x00\x01\x01\x01"
        ok = True
        for key in range(0, KEYS, 16):
            buf[6], buf[7] = key, min(16, KEYS - key)
            ok &= self.feature(buf)
        buf[4:8] = b"\x04\x00\x00\x00"
        return self.feature(buf) and ok

    def four_zones(self, c):
        """Four zones, each its own colour: 0-3 the keys, 4-7 the light bar (G-Helper's Packet4Zone)."""
        buf = bytearray(b"\x5D\xBC\x00\x01\x04\x00\x00\x00\x00")
        for z in (0, 1, 2, 3, 0, 0, 7, 7, 6, 5, 4, 4):
            buf += self.bytes3(c[z])
        return self.feature(buf)

    def hardware(self, mode, c1, c2, speed):
        """G-Helper's ApplyAura for a hardware mode (0-19): B3 (mode, colours, speed), then B5, B4."""
        sp = {1: 0xEB, 2: 0xF5}.get(speed, 0xE1)
        a, b = self.bytes3(c1), self.bytes3(c2)
        rnd = 0xFF if a == b"\x00\x00\x00" else 0x01 if mode == 1 else 0x00
        msg = bytes((0x5D, 0xB3, 0, mode)) + a + bytes((sp, 0, rnd)) + b + bytes(4)
        return self.output(msg) & self.output(b"\x5D\xB5\x00\x00\x00") & self.output(b"\x5D\xB4")

    @property
    def ok(self):
        return self.fd is not None or bool(self.tap)

    def forget(self):
        self.sent = [None] * 12

    def send(self, deck):
        for p in range(12):
            last = p == 11                                   # logo and light bar
            first = KEYS if last else p * 16
            n = COUNT - KEYS if last else min(16, KEYS - first)
            buf = bytearray(self.len)
            buf[0:8] = bytes((0x5D, 0xBC, 0, 1, 4 if last else 1, 0 if last else 1, 0 if last else first, 0 if last else n))
            for i in range(n):
                r, g, b = deck[first + i]
                buf[9 + 3 * i:12 + 3 * i] = bytes(max(0, min(255, round(v))) for v in (r, g, b))
            if self.sent[p] == buf:
                continue
            good = self.feature(buf)
            self.sent[p] = bytes(buf) if good else None

    def close(self):
        if self.fd is not None:
            os.close(self.fd)
            self.fd = None


def play(keys, w, start, rest, deck, t0, stop=lambda: False):
    """Run one wave on the keyboard by the clock from t0 (monotonic). Returns frames sent; deck holds the last frame."""
    frames = 0
    while True:
        if stop():
            return frames
        t = time.monotonic() - t0
        frame(w, min(t, w.end), start, rest, deck)
        keys.send(deck)
        frames += 1
        if t >= w.end:
            return frames
        time.sleep(max(0.0, FRAME - ((time.monotonic() - t0) - t)))


def _hex(h):
    h = h.lstrip("#")
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == "frames":
        cmd = sys.argv[2]
        c = _hex(sys.argv[3]) if len(sys.argv) > 3 else None
        r = _hex(sys.argv[4]) if len(sys.argv) > 4 else (255, 255, 255)
        w = wave(cmd, c)
        if w is None:
            print("no animation"); return
        start, rest, deck = [r] * COUNT, [r] * COUNT, [r] * COUNT
        t = 0.0
        while t <= w.end + 1e-9:
            frame(w, t, start, rest, deck)
            row = [deck[k] for k in (21, 42, 64, 85, 106, 131, 139, 58)]      # left to right, then the numpad
            print("%5.2f " % t + " ".join("%02x%02x%02x" % tuple(round(v) for v in c) for c in row))
            t += 0.1
        print("end %.2f s" % w.end)
        return
    print(__doc__)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""GPU Orbit keyboard sync: colour fades on the Aura keyboard, timed to the panel animations.

  seq <hex> restore|hold   'Switching' / 'dGPU' / queued-reboot sequence (2 pulses)
  apply <hex>              after-reboot sequence (2 pulses), then the user's lighting
  once <hex>               profile change (1 pulse)
  fade <hex>               dGPU wake/sleep in Hybrid: fade in, hold, fade back (no pulses)
  cancel [hex]             queued change withdrawn (1 pulse, warning amber by default)
  hold <hex>               fade to a pending colour and keep it
  release                  drop any hold and fade back to the user's lighting

A keyboard with a colour per key (G-Helper's backlight_type 3) gets travelling versions of these, written straight to
its HID node (perkey.py); the user's lighting is still read and put back here. The 2024 and later Strix and SCAR get every
colour through their LampArray (lamps.py), whichever backend is in use.

Where asusctl is the backend (backend.py), every colour change is a separate asusctl call, so fades are clock-driven:
each step computes where the curve should be *now*, which keeps sync however slow the calls are. Where it isn't (Debian,
Ubuntu), the colours go to the keyboard's raw HID node and the brightness to its brightness file, as G-Helper does, and
G-Helper's own lighting is put back with its hardware-mode packets.
"""
import glob, json, math, os, re, signal, subprocess, sys, time

CACHE = os.environ.get("GPU_ORBIT_KBD_CACHE") or os.path.expanduser("~/.cache/gpu-orbit")
DRY = bool(os.environ.get("GPU_ORBIT_PERKEY_TAP"))     # tests: per-key packets to a file, nothing to asusctl or UPower
os.makedirs(CACHE, exist_ok=True)
PID, SAVED, HOLD, LOG, DEFER, CUR, DECK, HELD = (os.path.join(CACHE, n) for n in
                                           ("kbd.pid", "kbd-saved.json", "kbd-hold", "kbd.log", "kbd-deferred.json",
                                            "kbd-current", "kbd-deck.json", "kbd-lamps"))
for stale in ("asusctl-syntax", "asusctl-syntax-v2"):
    try:
        os.remove(os.path.join(CACHE, stale))
    except OSError:
        pass

TTY = sys.stderr.isatty()
DIM = 0.32            # pulse trough, as a fraction of the target colour
HALF = 0.28           # pulse half-period, matches the QML text pulse
QUIET_HOLD = 0.9      # hold in the no-pulse "fade", matches quietHold in main.qml


def _clock_zero():
    """The panel animation's start on our monotonic clock. main.qml passes its wall-clock start
    (GPU_ORBIT_T0, ms), so the time spent launching and reading the user's lighting doesn't put
    the keyboard behind the widget."""
    now_m, now_w = time.monotonic(), time.time()
    try:
        lag = now_w - int(os.environ.get("GPU_ORBIT_T0", "")) / 1000.0
    except ValueError:
        return now_m
    return now_m - lag if 0 <= lag < 2 else now_m


T_ZERO = _clock_zero()
_first_anim = True


def log(msg):
    line = time.strftime("%H:%M:%S ") + msg
    if TTY:
        print(line, file=sys.stderr)
    try:
        if os.path.exists(LOG) and os.path.getsize(LOG) > 200_000:
            os.replace(LOG, LOG + ".old")
        with open(LOG, "a") as f:
            f.write(line + "\n")
    except Exception:
        pass


def run(args):
    try:
        r = subprocess.run(args, capture_output=True, text=True, timeout=3)
    except Exception as e:
        log("FAIL %s -> %s" % (" ".join(args), e))
        return None
    if r.returncode != 0:
        log("rc=%d %s -> %s" % (r.returncode, " ".join(args), (r.stderr or r.stdout).strip()[:300]))
    return r


def ok(r):
    if r is None or r.returncode != 0:
        return False
    out = (r.stdout + r.stderr).lower()
    return "asusd is not running" not in out and "[error" not in out


_asusd = None


_keys = None


def direct():
    """The keyboard's HID node, when Orbit writes it itself (no asusctl here), else None."""
    global _keys
    if _keys is None:
        import backend
        _keys = False
        if backend.name() == "direct":
            k = perkey_mod().Keys()
            _keys = k if k.ok else False
            if not _keys:
                log("direct: the keyboard's HID node isn't writable; brightness steps only")
    return _keys or None


_lamps = None


def lamps():
    """The keyboard's LampArray on the models that need it, else None."""
    global _lamps
    if _lamps is None:
        import lamps as mod
        import laptop
        _lamps = False
        if mod.wanted(laptop.model()) and not DRY:
            k = mod.Lamps(CACHE)
            _lamps = k if k.ok else False
            log("lamps: %d" % len(k.at) if k.ok else "lamps: none found or not writable, using the older packets")
    return _lamps or None


def hold_lamps():
    """The lamps, taken from the firmware. An animation that cut another short finds them taken already: taking them again
    would show the firmware's lighting for a moment."""
    k = lamps()
    if k and not k.held:
        try:
            k.held = os.path.exists(SAVED) and 0 <= time.monotonic() - float(open(HELD).read()) < 10
        except (OSError, ValueError):
            pass
        if not k.held:
            k.take(gh_config())
        open(HELD, "w").write(str(time.monotonic()))
    return k


def colours_ok():
    """Whether colours can be animated at all: the lamps, asusctl, or the HID node."""
    return lamps() is not None or direct() is not None or asusd_up()


def asusd_up():
    """asusctl exits 0 even when asusd is down, so probe it once per run by its output."""
    global _asusd
    import backend
    if backend.name() == "direct":
        return False
    if _asusd is None:
        r = run(["asusctl", "leds", "get"])
        _asusd = ok(r)
        if not _asusd:
            log("asusd not reachable: colour fades unavailable, using brightness steps via UPower")
    return _asusd


# ---------- UPower keyboard backlight (no root needed; brightness only) ----------
def _upower(method, *args):
    cmd = ["busctl", "call", "--system", "org.freedesktop.UPower", "/org/freedesktop/UPower/KbdBacklight",
           "org.freedesktop.UPower.KbdBacklight", method] + list(args)
    r = run(cmd)
    if r is None or r.returncode != 0:
        return None
    m = re.search(r"i\s+(-?\d+)", r.stdout)
    return int(m.group(1)) if m else 0


def up_get():
    return _upower("GetBrightness")


def up_max():
    return _upower("GetMaxBrightness")


def up_set(v):
    if DRY:
        log("dry: brightness %s" % v); return
    _upower("SetBrightness", "i", str(int(v)))


# ---------- colour helpers ----------
def rgb(h):
    h = h.lstrip("#")
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def hexc(c):
    return "%02x%02x%02x" % tuple(max(0, min(255, round(v))) for v in c)


GAMMA = 2.2


def mix(a, b, t):
    """Blend in perceptual space: LEDs are linear, eyes aren't, so linear fades look like they jump out of black."""
    pa = [(v / 255.0) ** (1 / GAMMA) for v in a]
    pb = [(v / 255.0) ** (1 / GAMMA) for v in b]
    return tuple(255.0 * (pa[i] + (pb[i] - pa[i]) * t) ** GAMMA for i in range(3))


def shade(c, f):
    return tuple(v * f for v in c)


# ---------- asusctl ----------
_last = None
_calls = []


def set_colour(c):
    global _last
    h = hexc(c)
    if h == _last:
        return True
    if DRY and not direct():
        log("dry: colour " + h); _last = h; return True
    k = hold_lamps() or direct()
    if k:
        good = k.fill(c) if k is lamps() else k.zones(c) if keyboard_kind() == "zones" else k.direct(c)
        if good:
            _last = h
            try:
                open(CUR, "w").write(h)
            except Exception:
                pass
        return good
    t = time.monotonic()
    good = ok(run(["asusctl", "aura", "effect", "static", "-c", h]))
    _calls.append(time.monotonic() - t)
    if good:
        _last = h
        try:
            open(CUR, "w").write(h)
        except Exception:
            pass
    return good


BRIGHT = ("off", "low", "med", "high")


def get_bright():
    import backend
    if backend.name() == "direct":
        f = backend.kbd_brightness_file()
        try:
            return BRIGHT[max(0, min(3, int(open(f).read().strip())))] if f else None
        except (OSError, ValueError):
            return None
    r = run(["asusctl", "leds", "get"])
    out = ((r.stdout + r.stderr) if r else "").lower()
    for lvl in ("off", "high", "med", "low"):
        if re.search(r"\b" + lvl + r"\b", out):
            return lvl
    return None


def set_bright(lvl):
    import backend
    if lvl and DRY:
        log("dry: brightness " + lvl)
    elif lvl and backend.name() == "direct":
        f, v = backend.kbd_brightness_file(), BRIGHT.index(lvl) if lvl in BRIGHT else 3
        try:
            with open(f, "w") as o:
                o.write(str(v))
        except OSError:
            mx = up_max()                     # UPower, there with every desktop
            if mx:
                up_set(round(mx * v / 3))
    elif lvl:
        run(["asusctl", "leds", "set", lvl])


# ---------- user's own lighting ----------
GH_CONF = os.path.expanduser("~/.config/ghelper/config.json")
GH_MODES = {0: "Static", 1: "Breathe", 2: "RainbowCycle", 3: "RainbowWave"}
GH_BRIGHT = {0: "off", 1: "low", 2: "med", 3: "high"}


def _gh_colour(v):
    if isinstance(v, int):
        return "%06x" % (v & 0xFFFFFF)                     # G-Helper stores ARGB ints
    if isinstance(v, str):
        h = v.strip().lstrip("#")
        if re.fullmatch(r"[0-9a-fA-F]{8}", h):
            h = h[2:]
        if re.fullmatch(r"[0-9a-fA-F]{6}", h):
            return h.lower()
    return None


def read_ghelper_lighting():
    """G-Helper drives the keyboard itself, so its config is the truth when present."""
    try:
        cfg = json.load(open(GH_CONF))
    except Exception:
        return None
    out = {}
    for k, v in cfg.items():
        kl = k.lower()
        if "colour" not in out and re.search(r"aura.*colou?r(1)?$", kl) and not kl.endswith("2"):
            c = _gh_colour(v)
            if c:
                out["colour"] = c
        elif kl == "aura_mode" and isinstance(v, int):
            out["mode"] = GH_MODES.get(v, "Static")
            out["ghMode"] = v
        elif kl == "aura_color2":
            c = _gh_colour(v)
            if c:
                out["colour2"] = c
        elif kl == "aura_speed" and isinstance(v, int):
            out["speed"] = v
    on_ac = False
    for f in glob.glob("/sys/class/power_supply/*/online"):
        try:
            if open(f).read().strip() == "1" and "BAT" not in f:
                on_ac = True
        except Exception:
            pass
    key = "keyboard_brightness_ac" if on_ac and isinstance(cfg.get("keyboard_brightness_ac"), int) else "keyboard_brightness"
    if isinstance(cfg.get(key), int):
        out["gh_bright"] = GH_BRIGHT.get(cfg[key])
    return out or None


def read_user_lighting():
    saved = {"bright": get_bright(), "mode": "Static", "colour": "ffffff"}
    gh = read_ghelper_lighting()
    if gh:
        saved.update({k: v for k, v in gh.items() if k in ("colour", "mode", "ghMode", "colour2", "speed")})
        live = saved["bright"]
        if gh.get("gh_bright"):
            saved["bright"] = gh["gh_bright"]
        if live == "off":                       # what the hardware says right now wins over config
            saved["bright"] = "off"
        saved["source"] = "ghelper"
        return saved
    for f in glob.glob("/etc/asusd/aura_*.ron"):
        try:
            t = open(f).read()
        except Exception:
            continue
        m = re.search(r"current_mode:\s*(\w+)", t)
        if not m:
            continue
        mode = m.group(1)
        saved["mode"] = mode
        b = re.search(r"\b" + mode + r":\s*\(\s*mode:\s*" + mode +
                      r".*?colour1:\s*\(\s*r:\s*(\d+),\s*g:\s*(\d+),\s*b:\s*(\d+)", t, re.S)
        if b:
            saved["colour"] = "%02x%02x%02x" % tuple(int(x) for x in b.groups())
        break
    return saved


def capture(interrupted=False):
    """Save the user's lighting once, before the first override, and wake the keyboard."""
    if not colours_ok():
        if not os.path.exists(SAVED):
            json.dump({"upower": up_get(), "mode": "Static", "colour": "ffffff", "bright": "high"}, open(SAVED, "w"))
        return json.load(open(SAVED))
    if not os.path.exists(SAVED):
        s = read_user_lighting()
        json.dump(s, open(SAVED, "w"))
        log("saved user lighting: %s" % s)
    s = json.load(open(SAVED))
    if not interrupted and s.get("bright") == "off" and get_bright() == "off":
        set_colour((0, 0, 0))          # black first, so switching on shows nothing
        set_bright("high")
    return s


def start_colour(saved, interrupted=False):
    """Where a fade starts from: wherever an interrupted animation left the keys, a held colour,
    else the user's colour, or black if it was off."""
    if interrupted and os.path.exists(CUR):
        try:
            return rgb(open(CUR).read().strip())
        except Exception:
            pass
    if os.path.exists(HOLD):
        return rgb(open(HOLD).read().strip())
    if saved.get("bright") == "off":
        return (0, 0, 0)
    return rgb(saved.get("colour", "ffffff"))


def rest_colour(saved):
    """Where a fade ends when nothing is held."""
    if saved.get("bright") == "off":
        return (0, 0, 0)
    return rgb(saved.get("colour", "ffffff"))


def finish_restore():
    """After the fade-back, put the user's exact effect and brightness back and forget the save."""
    if os.path.exists(HOLD) or not os.path.exists(SAVED):
        return
    s = json.load(open(SAVED))
    if "upower" in s:
        if s["upower"] is not None:
            up_set(s["upower"])
        os.remove(SAVED)
        log("restored keyboard brightness %s" % s["upower"])
        return
    was_off = s.get("bright") == "off"
    mode, c = s.get("mode", "Static"), s.get("colour", "ffffff")
    painted = s.get("ghMode") in (perkey_mod().CUSTOM, perkey_mod().GRADIENT)      # G-Helper draws these once
    per_key = s.get("perKey") and painted
    if was_off:
        # asusd relights the keys whenever an effect is applied, so re-applying the colour now would flash.
        # Switch off (keys are already black) and put the colour back the next time the backlight comes on.
        set_bright("off")
        if lamps() and not painted:
            restore_lamps(s)
        json.dump({"mode": mode, "colour": c, "perKey": bool(per_key), "ghMode": s.get("ghMode", 0),
                   "colour2": s.get("colour2", "000000"), "speed": s.get("speed", 0)}, open(DEFER, "w"))
        os.remove(SAVED)
        log("off: colour re-apply deferred to next wake")
        return
    name = re.sub(r"(?<!^)(?=[A-Z])", "-", mode).lower()
    if lamps():
        restore_lamps(s)
    elif painted and keyboard_kind() == "zones" and restore_zones(s):
        pass
    elif per_key:
        pass                    # G-Helper's own colours per key are on the keys already: an effect would wipe them
    elif direct():
        restore_direct(s)
    elif name != "static":
        args = ["asusctl", "aura", "effect", name]
        if name in ("breathe", "pulse", "highlight", "laser", "ripple", "comet", "flash"):
            args += ["-c", c]
        if not ok(run(args)):
            set_colour(rgb(c))
    else:
        set_colour(rgb(c))
    set_bright(s.get("bright"))
    os.remove(SAVED)
    log("restored user lighting")


# ---------- clock-driven fades ----------
def ease(u):
    return 0.5 - 0.5 * math.cos(math.pi * u)


def lum(c):
    return (0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]) / 255.0


_up_last = None


def _anim_start():
    """The first animation of a run starts on the panel's clock; later ones (none today) start now."""
    global _first_anim
    t0 = T_ZERO if _first_anim else time.monotonic()
    _first_anim = False
    return t0


def _lead():
    """A colour shows when its asusctl call returns, so aim each one a call ahead."""
    recent = _calls[-6:]
    return min(0.08, sum(recent) / len(recent)) if recent else 0.035


def animate(keys):
    """keys: [(t_seconds, rgb), ...] ascending. Interpolates with sine easing, as fast as asusctl allows.
    Without asusd, the same curve drives the keyboard's brightness steps (colour -> luminance)."""
    global _up_last
    if not colours_ok():
        mx = up_max()
        if not mx:
            log("UPower keyboard backlight not available either; nothing to animate")
            return
        rest = keys[0][1]
        user = 0.0
        try:
            saved_lvl = json.load(open(SAVED)).get("upower")
            user = (saved_lvl or 0) / mx
        except Exception:
            pass
        lo = max([lum(c) for _, c in keys if c != rest] or [1.0])

        def frac(c):          # resting colour = your own brightness; target = full; dark shade = low step
            return user if c == rest else min(1.0, lum(c) / lo if lo > 0 else 0)

        t0 = _anim_start()
        end = keys[-1][0]
        while True:
            t = time.monotonic() - t0
            if t >= end:
                t = end
            i = 0
            while i < len(keys) - 2 and keys[i + 1][0] <= t:
                i += 1
            (ta, ca), (tb, cb) = keys[i], keys[i + 1]
            u = 0 if tb <= ta else (t - ta) / (tb - ta)
            v = round(mx * (frac(ca) + (frac(cb) - frac(ca)) * ease(max(0.0, min(1.0, u)))))
            if v != _up_last:
                up_set(v); _up_last = v
            if t >= end:
                break
            time.sleep(0.02)
        return
    t0 = _anim_start()
    t_first = time.monotonic()
    end = keys[-1][0]
    hid = lamps() or direct()
    while True:
        t = time.monotonic() - t0 + (0 if hid else _lead())
        if t >= end:
            set_colour(keys[-1][1])
            break
        i = 0
        while i < len(keys) - 2 and keys[i + 1][0] <= t:
            i += 1
        (ta, ca), (tb, cb) = keys[i], keys[i + 1]
        u = 0 if tb <= ta else (t - ta) / (tb - ta)
        set_colour(mix(ca, cb, ease(max(0.0, min(1.0, u)))))
        time.sleep(0.016 if hid else 0.008)     # HID: a frame like Windows; asusctl: as fast as it answers
    if _calls:
        log("fade: %d steps, avg %.0f ms per asusctl call, started %.0f ms after the panel"
            % (len(_calls), 1000 * sum(_calls) / len(_calls), 1000 * (t_first - t0)))


def pulse_keys(start, target, t_in, fade, pulses, back_to=None, back_time=0.22, half=HALF, dim=DIM):
    """start -> target by t_in+fade, then target<->dark shade per pulse, optionally fade to back_to."""
    dark = shade(target, dim)
    keys = [(0.0, start), (t_in, start), (t_in + fade, target)]
    t = t_in + fade
    for _ in range(pulses):
        keys.append((t + half, dark)); keys.append((t + 2 * half, target)); t += 2 * half
    if back_to is not None:
        keys.append((t + back_time, back_to))
    return keys


def restore_direct(s):
    """G-Helper's own lighting back on the keyboard, as G-Helper applies it: its hardware mode (0-19) with both colours and the
    speed. Its software effects (20 and up) G-Helper draws itself and takes back."""
    k, mode = direct(), s.get("ghMode", 0)
    if k and isinstance(mode, int) and mode < 20:
        k.hardware(mode, rgb(s.get("colour", "ffffff")), rgb(s.get("colour2", "000000")), s.get("speed", 0))


def restore_zones(s):
    """G-Helper's own colours on a four-zone keyboard: its Custom ones or its gradient."""
    pk, cfg = perkey_mod(), gh_config()
    k = direct() or pk.Keys()
    if not k.ok:
        return False
    c1 = rgb(s.get("colour", "ffffff"))
    return k.four_zones(pk.stored_keys(cfg, 8, c1) if s.get("ghMode") == pk.CUSTOM
                        else pk.gradient_zones(c1, rgb(s.get("colour2", "000000"))))


def restore_lamps(s):
    """G-Helper's lighting back on a LampArray. What it paints itself stays ours to hold, as it does; the rest is the firmware's."""
    k, mode, c = lamps(), s.get("ghMode"), rgb(s.get("colour", "ffffff"))
    if mode in (perkey_mod().CUSTOM, perkey_mod().GRADIENT):
        hold_lamps()
        k.send(k.rest(gh_config(), c, False))
        return
    if isinstance(mode, int) and mode >= 20:
        return                                  # G-Helper redraws these by itself
    k.give()
    try:
        os.remove(HELD)
    except OSError:
        pass
    if mode is not None:
        k.aura.hardware(mode, c, rgb(s.get("colour2", "000000")), s.get("speed", 0))
    elif asusd_up():                            # no G-Helper: asusd's own effect
        run(["asusctl", "aura", "effect", re.sub(r"(?<!^)(?=[A-Z])", "-", s.get("mode", "Static")).lower()]
            + (["-c", hexc(c)] if s.get("mode", "Static") in ("Static", "Breathe", "Pulse") else []))


# ---------- a colour per key ----------
_pk = None


def perkey_mod():
    global _pk
    if _pk is None:
        import perkey
        _pk = perkey
    return _pk


def gh_config():
    try:
        return json.load(open(GH_CONF))
    except Exception:
        return {}


def keyboard_kind():
    """rgb, zones, keys, ... as the helper reports it. Tests may name one, but only while the packets go to a file."""
    if DRY and os.environ.get("GPU_ORBIT_KEYBOARD"):
        return os.environ["GPU_ORBIT_KEYBOARD"]
    try:
        import laptop
        return laptop.keyboard(laptop.model())
    except Exception as e:
        log("keyboard kind unknown: %s" % e)
        return ""


def per_key(cmd, arg, interrupted):
    """The travelling version of cmd. False: it can't run here, so the single-colour one should."""
    pk = perkey_mod()
    if cmd == "release" and not os.path.exists(SAVED):
        return True
    colour = rgb(arg) if arg else rgb("ff7a00") if cmd == "cancel" else None
    w = pk.wave(cmd, colour)
    if w is None:
        return True
    keys = lamps() or pk.Keys()
    if not keys.ok:
        log("per key: keyboard HID node not found or not writable, using the single-colour animations")
        return False
    s = capture(interrupted)
    if not s.get("perKey"):
        s["perKey"] = True
        json.dump(s, open(SAVED, "w"))
    off = s.get("bright") == "off"
    if keys is lamps():
        rest = keys.rest(gh_config(), rgb(s.get("colour", "ffffff")), off)
        w.place(keys.at)
        hold_lamps()
    else:
        rest = pk.rest_deck(gh_config(), rgb(s.get("colour", "ffffff")), off)
    deck = list(rest)
    if interrupted:                          # start from what the cut-short wave left on the keys
        try:
            was = json.load(open(DECK))
            if len(was) == len(rest):
                deck = [tuple(c) for c in was]
        except Exception:
            pass
    start = list(deck)
    keys.forget()                            # somebody else may have written since
    t0 = _anim_start()
    done = False
    try:
        frames = pk.play(keys, w, start, rest, deck, t0)
        done = True
    finally:
        if done:
            try:
                os.remove(DECK)
            except OSError:
                pass
        else:                                # taken over: the next command starts from here
            json.dump([list(c) for c in deck], open(DECK, "w"))
        if keys is not lamps():
            keys.close()
    log("per key: %s, %d frames in %.0f ms%s" % (cmd, frames, 1000 * (time.monotonic() - t0),
                                                 ", %d packets failed" % keys.failed if keys.failed else ""))
    finish_restore()
    return True


def _running():
    try:
        pid = int(open(PID).read())
        if pid == os.getpid():
            return False
        os.kill(pid, 0)
        return "kbd.py" in open("/proc/%d/cmdline" % pid).read()
    except Exception:
        return False


def take_over():
    try:
        old = int(open(PID).read())
        if old != os.getpid() and "kbd.py" in open("/proc/%d/cmdline" % old).read():
            os.kill(old, signal.SIGTERM)
    except Exception:
        pass
    open(PID, "w").write(str(os.getpid()))


def main():
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import sim
    if sim.name():                            # a simulated laptop: this keyboard stays as it is
        return
    if len(sys.argv) < 2:
        print(__doc__)
        return
    cmd, arg = sys.argv[1], (sys.argv[2] if len(sys.argv) > 2 else "")
    log("cmd: " + " ".join(sys.argv[1:]))

    if cmd == "wake":                         # never take over: our own animations switch the backlight on too
        if os.path.exists(SAVED) or _running():
            return
        if os.path.exists(DEFER):
            d = json.load(open(DEFER))
            os.remove(DEFER)
            if lamps():
                if d.get("ghMode") in (perkey_mod().CUSTOM, perkey_mod().GRADIENT):
                    restore_lamps(d)
                log("wake: the lamps' own lighting")
                return
            if d.get("perKey"):
                pk = perkey_mod()
                keys = pk.Keys()
                if keys.ok:
                    keys.send(pk.rest_deck(gh_config(), rgb(d.get("colour", "ffffff")), False))
                    log("wake: re-applied G-Helper's colours per key")
                return
            if direct():
                restore_direct(d)
                log("wake: re-applied G-Helper's lighting")
            elif asusd_up():
                set_colour(rgb(d.get("colour", "ffffff")))
                log("wake: re-applied colour %s" % d.get("colour"))
        return

    interrupted = os.path.exists(SAVED)       # a previous animation was cut short mid-fade
    take_over()
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))

    if os.path.exists(DEFER) and cmd != "release":
        os.remove(DEFER)                       # a new animation supersedes the deferred colour
    if keyboard_kind() == "keys" and cmd != "hold" and not (cmd == "seq" and arg and sys.argv[3:4] == ["hold"]):
        if per_key(cmd, arg, interrupted):
            return
    if cmd == "release":
        if not os.path.exists(HOLD) and not os.path.exists(SAVED):
            return
        s = json.load(open(SAVED)) if os.path.exists(SAVED) else read_user_lighting()
        cur = start_colour(s, interrupted)
        if os.path.exists(HOLD):
            os.remove(HOLD)
        animate([(0.0, cur), (0.4, rest_colour(s))])
        finish_restore()
        return

    s = capture(interrupted)
    cur = start_colour(s, interrupted)

    if cmd == "seq":
        target = rgb(arg)
        holding = len(sys.argv) > 3 and sys.argv[3] == "hold"
        if holding:
            animate(pulse_keys(cur, target, 0.22, 0.24, 2))
            open(HOLD, "w").write(hexc(target))
        else:
            back = rgb(open(HOLD).read().strip()) if os.path.exists(HOLD) else rest_colour(s)
            animate(pulse_keys(cur, target, 0.22, 0.24, 2, back))
            finish_restore()
    elif cmd == "apply":
        if os.path.exists(HOLD):
            os.remove(HOLD)
        animate(pulse_keys(cur, rgb(arg), 0.0, 0.26, 2, rest_colour(s), 0.3))
        finish_restore()
    elif cmd == "once":
        back = rgb(open(HOLD).read().strip()) if os.path.exists(HOLD) else rest_colour(s)
        animate(pulse_keys(cur, rgb(arg), 0.0, 0.45, 1, back, 0.55, half=0.42, dim=0.55))
        finish_restore()
    elif cmd == "fade":
        # matches the panel's no-pulse sequence: old text out (0.22 s), new text in (0.24 s),
        # held for QUIET_HOLD, then out (0.22 s)
        back = rgb(open(HOLD).read().strip()) if os.path.exists(HOLD) else rest_colour(s)
        t = 0.22 + 0.24
        animate([(0.0, cur), (0.22, cur), (t, rgb(arg)), (t + QUIET_HOLD, rgb(arg)), (t + QUIET_HOLD + 0.22, back)])
        finish_restore()
    elif cmd == "cancel":
        if os.path.exists(HOLD):
            os.remove(HOLD)
        animate(pulse_keys(cur, rgb(arg or "ff7a00"), 0.22, 0.24, 1, rest_colour(s)))
        finish_restore()
    elif cmd == "hold":
        animate([(0.0, cur), (0.4, rgb(arg))])
        open(HOLD, "w").write(arg.lstrip("#"))


if __name__ == "__main__":
    main()

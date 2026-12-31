#!/usr/bin/env python3
"""Battery health and power flow for GPU Orbit (Fedora), one JSON line per call. Read-only, no root.

Same fields as the Windows helper's battery reading:
  present, health (% of design), designWh, fullWh, nowWh, pct, limit, ac, source (adapter|usbc|battery),
  flow (charging|discharging|holding|full), watts (+ charging, smoothed), minutes (-1 none),
  rating (Excellent|Good|Fair|Poor|New|Unknown), lossPct, spanDays, draw (W, -1 none), drawSrc, once,
  drawMissing (what draws power but isn't in `draw`: gpu = an awake dGPU not measured, rest = not learned yet)

Sources: /sys/class/power_supply (BAT*, ACAD, ucsi USB-C nodes), RAPL package energy (world-readable here)
for the processor's draw, asusd's saved config for a one-shot full charge in progress
(base_charge_control_end_threshold > 0 while asusd waits to put the old limit back).
Capacity history: our own daily samples in ~/.local/share/gpu-orbit/battery-history.json.
"""
import json
import math, os, re, sys, time, datetime, glob

RUN = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "gpu-orbit")
STATE = os.path.join(RUN, "battery-state.json")                    # smoothing + last RAPL sample
DATA = os.path.expanduser("~/.local/share/gpu-orbit")
HISTORY = os.path.join(DATA, "battery-history.json")
CURVE = os.path.join(DATA, "battery-curve.json")                   # learned charge curve + discharge average


def rd(path, default=None):
    try:
        with open(path) as f:
            return f.read().strip()
    except OSError:
        return default


def num(path, default=0):
    v = rd(path)
    try:
        return int(v)
    except (TypeError, ValueError):
        return default


def load(path, default):
    try:
        with open(path) as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def save(path, obj):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        json.dump(obj, f)
    os.replace(tmp, path)


def battery_dir():
    for d in sorted(glob.glob("/sys/class/power_supply/*")):
        if rd(d + "/type") == "Battery" and rd(d + "/scope") != "Device" and os.path.exists(d + "/charge_control_end_threshold"):
            return d
    for d in sorted(glob.glob("/sys/class/power_supply/BAT*")):
        return d
    return None


def amd_watts(state):
    """The same from the driver of AMD's built-in graphics, for everyone to read. A dGPU of AMD's has no "vddnb" rail: it isn't
    asked. -1 without one."""
    for h in sorted(glob.glob("/sys/class/hwmon/hwmon*")):
        if rd(h + "/name") == "amdgpu" and "vddnb" in (rd(h + "/in0_label", ""), rd(h + "/in1_label", "")):
            uw = num(h + "/power1_average", -1)
            uw = uw if uw >= 0 else num(h + "/power1_input", -1)
            if uw < 0:
                return -1
            prev = state.get("draw", -1)
            state["draw"] = uw / 1e6 if prev < 0 else prev + (uw / 1e6 - prev) * 0.5
            return state["draw"]
    return -1


def package_watts(state, now):
    """Processor package power from RAPL (energy delta / time delta between two calls). Most systems let only root read that."""
    for z in sorted(glob.glob("/sys/class/powercap/intel-rapl:*")):
        if rd(z + "/name", "").startswith("package"):
            e = num(z + "/energy_uj", -1)
            if e < 0:
                return amd_watts(state)
            rng = num(z + "/max_energy_range_uj", 0)
            last = state.get("rapl")
            state["rapl"] = [e, now]
            if not last or now - last[1] <= 0.2 or now - last[1] > 30:
                return state.get("draw", -1)
            de = e - last[0]
            if de < 0 and rng:
                de += rng
            w = de / 1e6 / (now - last[1])
            prev = state.get("draw", -1)
            w = w if prev < 0 else prev + (w - prev) * 0.5
            state["draw"] = w
            return w
    return amd_watts(state)


# ---------------------------------------------------------------- the laptop's draw (Windows LaptopDraw.cs)
# Plugged in and not charging, nothing measures the whole laptop: the processor is measured (RAPL), and the rest
# (screen, memory, SSD, fans) is learned on battery, where the battery's rate minus the processor's is exactly
# that: averages of a minute, starting 30 s after unplugging or the dGPU going off, only with the dGPU off or
# asleep, results outside 1-60 W skipped, the first as is, then 10 % towards each new one. Kept across logins.
# The dGPU's own power is added in Ultimate only (it never sleeps there); elsewhere an awake dGPU isn't asked
# (that could wake it or keep it awake) and shows as "+ GPU".
REST = os.path.join(DATA, "laptop-rest.json")


def dgpu_state():
    """("off" | "asleep" | "awake", booted in Ultimate)."""
    mux = rd("/sys/class/firmware-attributes/asus-armoury/attributes/gpu_mux_mode/current_value") \
        or rd("/sys/devices/platform/asus-nb-wmi/gpu_mux_mode")
    st = "off"
    for d in sorted(glob.glob("/sys/bus/pci/devices/*")):
        if rd(d + "/vendor") == "0x10de" and (rd(d + "/class") or "").startswith("0x03"):
            st = "asleep" if rd(d + "/power/runtime_status") == "suspended" else "awake"
            break
    return st, mux == "0"


_nvml = {"lib": None, "dev": None, "tried": False}


def gpu_watts():
    """The dGPU's power through NVML, in-process. Called only when booted in Ultimate (the dGPU drives the
    screen and never sleeps), so loading the library can't wake it. -1 when it can't be read."""
    import ctypes
    n = _nvml
    if not n["tried"]:
        n["tried"] = True
        try:
            lib = ctypes.CDLL("libnvidia-ml.so.1")
            if lib.nvmlInit_v2() == 0:
                dev = ctypes.c_void_p()
                if lib.nvmlDeviceGetHandleByIndex_v2(0, ctypes.byref(dev)) == 0:
                    n["lib"], n["dev"] = lib, dev
        except OSError:
            pass
    if not n["lib"]:
        return -1
    mw = ctypes.c_uint()
    if n["lib"].nvmlDeviceGetPowerUsage(n["dev"], ctypes.byref(mw)) != 0:
        return -1
    return mw.value / 1000.0


def laptop_draw(state, now, proc_w, battery_w, dgpu, ultimate):
    """(watts, missing): the laptop's draw estimate, and what isn't in it ("gpu", "rest" or "")."""
    rest = load(REST, {}).get("rest", 0) or 0
    lw = state.get("lw") or {}
    gap = now - lw.get("last", 0) > 10
    lw["last"] = now
    quiet = dgpu != "awake"
    if battery_w is not None and battery_w > 0.5 and proc_w >= 0 and quiet:
        if not lw.get("t0") or gap:
            lw.update(t0=now + 30, b=0.0, p=0.0, n=0)
        if now >= lw["t0"]:
            lw["b"] += battery_w; lw["p"] += proc_w; lw["n"] += 1
            if now - lw["t0"] >= 60:
                r = (lw["b"] - lw["p"]) / lw["n"]
                lw.update(t0=now, b=0.0, p=0.0, n=0)
                if 1 <= r <= 60:
                    rest = r if rest <= 0 else rest + (r - rest) * 0.1
                    save(REST, {"rest": round(rest, 2)})
    else:
        lw["t0"] = 0
    state["lw"] = lw
    if proc_w < 0:
        return -1, ""
    total = proc_w + rest
    missing = "" if rest > 0 else "rest"
    if dgpu == "awake":
        g = gpu_watts() if ultimate else -1
        if g >= 0:
            total += g
        else:
            missing = "gpu"
    return total, missing


JUMP = 2.0          # % of design within a week: the battery's gauge has corrected itself, that isn't wear
STEADY = 5.0        # % a year: how far one week's reading may move the pace for it to count
_rated = {}


def pace(pts):
    """% of design lost a year, from [(day, %)]: the median of the slopes between readings two weeks or more apart, so one odd
    reading doesn't count for much. None: too little."""
    s = sorted((b[1] - a[1]) / (b[0] - a[0]) for i, a in enumerate(pts) for b in pts[i + 1:] if b[0] - a[0] >= 14)
    if not s:
        return None
    m = len(s) // 2
    return max(0.0, -365 * (s[m] if len(s) % 2 else (s[m - 1] + s[m]) / 2))


def weekly(pts):
    weeks = {}
    for d, v in pts:
        weeks.setdefault((d - pts[0][0]) // 7, []).append((d, v))
    out = []
    for w in sorted(weeks):
        g = weeks[w]
        vs = sorted(v for _, v in g)
        m = len(vs) // 2
        out.append((sum(d for d, _ in g) / len(g), vs[m] if len(vs) % 2 else (vs[m - 1] + vs[m]) / 2))
    return out


def steady_pace(pts):
    """The pace of one run of readings once it can be trusted (60 days, 6 weeks with readings, no single week decides it), else None."""
    if not pts or pts[-1][0] - pts[0][0] < 60:
        return None
    w = weekly(pts)
    if len(w) < 6:
        return None
    loo = [pace(w[:i] + w[i + 1:]) for i in range(len(w))]
    if None in loo or max(loo) - min(loo) > STEADY:
        return None
    return pace(w)


def word(per_year):
    # how fast capacity goes, in % of design a year. "Poor", not "Worn": it rates the pace of wear, not the battery's condition
    return "Excellent" if per_year <= 5 else "Good" if per_year <= 10 else "Fair" if per_year <= 15 else "Poor"


def rate_history(hist, design_mwh):
    """(rating, % lost, days it is about). With a charge limit the gauge seldom sees a full charge and corrects itself in jumps.
    Each run of readings between two jumps is rated by itself, and the last rating stays until a newer run gives a steady one."""
    if design_mwh <= 0:
        return "Unknown", 0.0, 0
    key = (design_mwh, datetime.date.today(), tuple(sorted(hist.items())))
    if _rated.get("key") == key:
        return _rated["is"]
    pts = []
    for k, v in hist.items():
        try:
            pts.append((datetime.date.fromisoformat(k).toordinal(), v * 100.0 / design_mwh))
        except (ValueError, TypeError):
            continue
    since = datetime.date.today().toordinal() - 365
    pts = sorted(p for p in pts if p[0] >= since)
    runs = [[]]
    for p in pts:
        if runs[-1] and p[0] - runs[-1][-1][0] <= 7 and abs(p[1] - runs[-1][-1][1]) >= JUMP:
            runs.append([])
        runs[-1].append(p)
    out = None
    for run in reversed(runs):                       # the newest run that can be trusted, as far as it could be
        for n in range(len(run), 0, -7):
            y = steady_pace(run[:n])
            if y is not None:
                span = run[n - 1][0] - run[0][0]
                out = (word(y), y * span / 365, span)
                break
        if out:
            break
    if not out:                                      # none yet: the plain trend of the longest run, from 30 days on
        run = max(runs, key=lambda r: r[-1][0] - r[0][0] if r else 0)
        span = run[-1][0] - run[0][0] if run else 0
        y = pace(run) if len(run) >= 3 and span >= 30 else None
        out = ("New", 0.0, span) if y is None else (word(y), y * span / 365, span)
    _rated.update({"key": key, "is": out})
    return out


# ---------------------------------------------------------------- USB-C charger
# What Linux surfaces (no root): the negotiated contract on the ucsi power node (voltage, current
# limit), the charger's advertised PD power levels on the port partner (source-capabilities), and the
# laptop's own USB-C sink limit (its sink-capabilities, 20 V 5 A = 100 W on the G14). We rate the
# charger by what it can actually give this laptop: min(charger best, laptop limit, contract), and by
# whether the battery keeps up while plugged in.

def mv(text):
    m = re.match(r"\s*(\d+)\s*m[VAW]", text or "")
    return int(m.group(1)) / 1000 if m else 0.0


def pdo_watts(capdir):
    """Best power (W) in a PD capabilities dir: fixed V x Imax, variable/programmable Vmax x Imax."""
    best = 0.0
    for pdo in glob.glob(capdir + "/*:*"):
        if pdo.endswith("battery"):
            pw = mv(rd(pdo + "/maximum_power")) or mv(rd(pdo + "/operational_power"))
        else:
            v = mv(rd(pdo + "/maximum_voltage")) or mv(rd(pdo + "/voltage"))
            i = mv(rd(pdo + "/maximum_current")) or mv(rd(pdo + "/operational_current"))
            pw = v * i
        best = max(best, pw)
    return best


def usbc_charger():
    """{"w": usable W, "contract": W, "advertised": W, "limit": W} for an online USB-C charger, or None."""
    contract, online = 0.0, False
    for d in glob.glob("/sys/class/power_supply/ucsi-source-psy-*"):
        if rd(d + "/online") != "1":
            continue
        online = True
        v = num(d + "/voltage_now", 0) or num(d + "/voltage_max", 0)
        i = num(d + "/current_max", 0) or num(d + "/current_now", 0)
        contract = max(contract, v * i / 1e12)
    if not online:
        return None
    advertised, limit = 0.0, 0.0
    for port in glob.glob("/sys/class/typec/port[0-9]"):
        if "[sink]" not in (rd(port + "/power_role") or ""):
            continue
        partner = port + "/" + os.path.basename(port) + "-partner"
        for pd in glob.glob(partner + "/usb_power_delivery") + glob.glob(partner + "/pd[0-9]*"):
            advertised = max(advertised, pdo_watts(pd + "/source-capabilities"))
        limit = max(limit, pdo_watts(os.path.realpath(port + "/usb_power_delivery") + "/sink-capabilities"))
    limit = limit or 100.0
    usable = min(advertised, limit) if advertised else 0.0
    if contract:
        usable = min(usable, contract) if usable else min(contract, limit)
    if not usable:
        return None
    return {"w": usable, "contract": contract, "advertised": advertised, "limit": limit}


def usbc_kind():
    """What kind of USB-C power: "PPS" (PD with programmable supply offered), "PD", or "" for plain Type-C
    (no Power Delivery: 5 V at up to 3 A). GaN or not can't be read: that's how the brick is built."""
    for d in glob.glob("/sys/class/power_supply/ucsi-source-psy-*"):
        if rd(d + "/online") != "1":
            continue
        sel = re.search(r"\[([A-Z_]+)\]", rd(d + "/usb_type", "") or "")
        sel = sel.group(1) if sel else ""
        pps = any(glob.glob(p + "/source-capabilities/*:programmable_supply")
                  for p in glob.glob("/sys/class/typec/port*/port*-partner/pd*")
                  + glob.glob("/sys/class/typec/port*/port*-partner/usb_power_delivery"))
        if sel == "PD_PPS" or (sel == "PD" and pps):
            return "PPS"
        if sel == "PD":
            return "PD"
        return ""                    # plain Type-C (no Power Delivery): nothing to call out
    return ""


def usbc_rating(ch, flow, watts, draw):
    if ch is None:
        return ""
    if flow == "discharging":
        return "Not charging"                     # plugged in and still draining
    f = ch["w"] / ch["limit"]
    r = "Full speed" if f >= 0.95 else "Good" if f >= 0.65 else "Slow" if f >= 0.45 else "Weak"
    # charging, but the load leaves the battery little of it: the charger is at its limit right now
    if r in ("Full speed", "Good") and flow == "charging" and 0 < watts < 0.15 * ch["w"] and draw > 0.6 * ch["w"]:
        r = "Busy"
    return r


# ---------------------------------------------------------------- time estimates
# Charging: Li-ion charges at near-constant power up to ~80 %, then tapers (constant voltage), so a
# straight "Wh left / W now" is badly optimistic near the top. We learn this battery's own curve: the
# charging power at each percent, per power source (barrel adapter and USB-C differ), as a slow
# average over every charge we see. The time is then summed percent by percent to the limit, with the
# curve scaled by how the charge compares with it right now (a busy laptop charges slower). Percents not
# learned yet use the nearest learned ones, or a typical taper (flat to 80 %, down to 35 % at 100 %).
# Discharging: the actual energy used over the last 2-15 min (fuel gauge Wh), blended with the 1-min
# average early on and with the long-run average on battery, so bursts don't swing it.

def taper(p):
    return 1.0 if p < 80 else 1.0 - 0.65 * (p - 80) / 20


def curve_at(buckets, p):
    """Learned charging W at percent p (interpolated between learned ones), or None."""
    pts = sorted((int(k), v[0]) for k, v in buckets.items() if v[1] >= 3)
    if not pts:
        return None
    lo = [x for x in pts if x[0] <= p]
    hi = [x for x in pts if x[0] >= p]
    if lo and hi:
        (p0, w0), (p1, w1) = lo[-1], hi[0]
        if p1 - p0 > 12:                 # too far apart to trust a straight line
            return None
        return w0 if p1 == p0 else w0 + (w1 - w0) * (p - p0) / (p1 - p0)
    near = lo[-1] if lo else hi[0]
    if abs(near[0] - p) > 3:
        return None
    # just past the learned range: follow the typical taper from there
    return near[1] * taper(p) / taper(near[0])


def charge_minutes(buckets, pct_exact, limit, full, slow, here=None):
    """here: the curve's value for this percent as it was when the percent began (the yardstick). The
    reading being learned into this percent would otherwise pull the yardstick along and the scale
    would drift to 1."""
    if full <= 0 or slow <= 0.3 or pct_exact >= limit:
        return -1
    if here is None:
        here = curve_at(buckets, int(pct_exact))
    k = max(0.6, min(1.6, slow / here)) if here else 1.0
    hours, p = 0.0, pct_exact
    while p < limit - 1e-6:
        step = min(limit, math.floor(p) + 1) - p
        learned = curve_at(buckets, int(p))
        w = learned * k if learned else slow * taper(p) / taper(pct_exact)
        hours += (full * step / 100) / max(0.5, w)
        p += step
    return hours * 60


def discharge_rate(state, now, now_wh, slow, longrun):
    """W (positive) used on battery: fuel-gauge energy over the last 2-15 min, blended."""
    ring = [x for x in state.get("whRing", []) if now - x[0] <= 900]
    if not ring or now - ring[-1][0] >= 20:
        ring.append([now, now_wh])
    state["whRing"] = ring
    used = -slow if slow < 0 else 0.0
    t0, wh0 = ring[0]
    span = now - t0
    if span >= 120 and wh0 > now_wh:
        win = (wh0 - now_wh) / (span / 3600)
        a = min(1.0, span / 600)             # trust the window more as it grows to 10 min
        used = used * (1 - a) + win * a
    if longrun and longrun > 0.5:
        used = used * 0.8 + longrun * 0.2
    return used


def reading():
    """One reading as a dict (the helper calls this in-process every 2 s)."""
    now = time.time()
    state = load(STATE, {})
    b = battery_dir()
    draw = package_watts(state, now)
    if not b or rd(b + "/present", "1") != "1":
        save(STATE, state)
        return {"present": False, "draw": round(draw) if draw >= 0 else -1, "drawSrc": "package"}

    # charge figures: energy_* (uWh) where the firmware gives them, else charge_* (uAh) x design voltage
    vmin = num(b + "/voltage_min_design", 0) or num(b + "/voltage_now", 0)
    def wh(name):
        e = num(f"{b}/energy_{name}", -1)
        if e >= 0:
            return e / 1e6
        c = num(f"{b}/charge_{name}", -1)
        return c * vmin / 1e12 if c >= 0 and vmin else 0.0
    full, now_wh, design = wh("full"), wh("now"), wh("full_design")
    pct = 100.0 * now_wh / full if full > 0 else float(num(b + "/capacity", 0))
    status = rd(b + "/status", "Unknown")

    # power source: a USB-C power-delivery node online means USB-C, else the barrel (ACAD/mains)
    usbc = ac_main = False
    for d in glob.glob("/sys/class/power_supply/*"):
        t = rd(d + "/type")
        if rd(d + "/online") != "1":
            continue
        if t == "USB" or t == "USB_PD" or "ucsi" in os.path.basename(d):
            usbc = True
        elif t == "Mains":
            ac_main = True
    ac = usbc or ac_main
    source = "usbc" if usbc else "adapter" if ac_main else "battery"

    # rate (W, + charging), smoothed like the Windows helper (EMA 0.35 per 2 s reading)
    p = num(b + "/power_now", -1)
    w = p / 1e6 if p >= 0 else num(b + "/current_now", 0) * num(b + "/voltage_now", 0) / 1e12
    w = abs(w)
    # Direction: the firmware's status can't be trusted on a weak USB-C charger (it reports "Charging",
    # and ACAD reads online, while the battery drains at 40 W). The stored energy can: over the last
    # ~20 s it sets the sign; the status only decides until there's enough history.
    ring = [x for x in state.get("dirRing", []) if now - x[0] <= 20]
    ring.append([now, now_wh])
    state["dirRing"] = ring
    trend = None
    if now - ring[0][0] >= 6:
        dwh = now_wh - ring[0][1]
        trend = dwh / ((now - ring[0][0]) / 3600)          # W, + charging
        if abs(trend) < 1.0:                                # within the gauge's noise: no verdict
            trend = None
    if trend is not None and w > 0.3:
        w = w if trend > 0 else -w
    elif status == "Discharging" or (not ac and w > 0):
        w = -w
    elif status not in ("Charging",):
        w = 0.0 if abs(w) < 0.3 or status in ("Full", "Not charging") else w
    ema = state.get("rate")
    ema = w if ema is None or (ema > 0) != (w > 0) else ema + (w - ema) * 0.35
    state["rate"] = ema
    # the time estimate uses a much slower average (about a minute), so it doesn't follow every wobble
    slow = state.get("slow")
    slow = w if slow is None or (slow > 0) != (w > 0) else slow + (w - slow) * 0.06
    state["slow"] = slow

    # the laptop's draw (learned on battery from the battery's own rate; see laptop_draw)
    dgpu, ultimate = dgpu_state()
    proc = draw
    draw, draw_missing = laptop_draw(state, now, proc, -w if w < -0.5 else None, dgpu, ultimate)

    limit = num(b + "/charge_control_end_threshold", 100) or 100
    if not ac:
        flow = "discharging"
    elif abs(ema) < 0.3:
        flow = "full" if pct >= 99 else "holding"
    else:
        flow = "charging" if ema > 0 else "discharging"
    minutes = -1
    curve = state.get("curve")
    if curve is None:
        curve = load(CURVE, {"charge": {}, "discharge": 0.0})
    pct_exact = 100.0 * now_wh / full if full > 0 else float(pct)
    if flow != state.get("lastFlow"):
        state["whRing"] = []                 # a new charge or discharge: start the window afresh
    state["lastFlow"] = flow
    if flow == "discharging" and slow < -0.3:
        used = discharge_rate(state, now, now_wh, slow, curve.get("discharge", 0.0))
        if used > 0.3:
            minutes = round(now_wh / used * 60)
        # long-run average on battery (time constant ~30 min of battery use)
        d = curve.get("discharge", 0.0)
        curve["discharge"] = -slow if d <= 0 else d + (-slow - d) * 0.0011
    elif flow == "charging" and slow > 0.3:
        src = source if source != "battery" else "adapter"
        buckets = curve["charge"].setdefault(src, {})
        # the yardstick: this percent's curve value from before anything was learned into it this time
        yard = state.get("yard") or {}
        if yard.get("src") != src or yard.get("pct") != int(pct_exact):
            yard = {"src": src, "pct": int(pct_exact), "w": curve_at(buckets, int(pct_exact))}
            state["yard"] = yard
        # learn: this percent's charging power (instantaneous reading, slow average per bucket)
        if status == "Charging" and w > 0.3 and pct_exact < limit - 0.5:
            key = str(int(pct_exact))
            v = buckets.get(key, [w, 0])
            v = [v[0] + (w - v[0]) * (0.25 if v[1] < 20 else 0.05), min(v[1] + 1, 1000)]
            buckets[key] = v
        m = charge_minutes(buckets, pct_exact, min(limit, 100), full, slow, yard.get("w"))
        if m >= 0:
            minutes = round(m)
    # save the learned curve now and then (and when the percent moves), not every 2 s
    if now - state.get("curveSaved", 0) > 120 or int(pct_exact) != state.get("curvePct"):
        save(CURVE, curve)
        state["curveSaved"], state["curvePct"] = now, int(pct_exact)
    state["curve"] = curve
    if minutes > 60:
        minutes = int(round(minutes / 5.0) * 5)
    # hysteresis: keep the shown time unless the flow changed, it moved by more than 10 % (at least
    # 3 min, or 1 min under 10 min), or a minute has passed and it's off by 2 min or more
    now_t = time.time()
    shown, shown_flow, shown_at = state.get("tShow", -1), state.get("tFlow", ""), state.get("tAt", 0)
    if minutes >= 0 and shown >= 0 and shown_flow == flow:
        diff = abs(minutes - shown)
        big = diff >= (1 if shown < 10 else max(3, shown * 0.1))
        drift = now_t - shown_at >= 60 and diff >= 2
        if not big and not drift:
            minutes = shown
    if minutes != shown or flow != shown_flow:
        state["tShow"], state["tFlow"], state["tAt"] = minutes, flow, now_t
    save(STATE, state)

    # daily capacity sample + rating
    hist = load(HISTORY, {})
    today = datetime.date.today().isoformat()
    full_mwh = round(full * 1000)
    if full_mwh > 0 and hist.get(today) != full_mwh:
        hist[today] = full_mwh
    if design > 0:
        hist["design"] = round(design * 1000)
    if hist != load(HISTORY, {}):
        save(HISTORY, hist)
    design_mwh = hist.get("design", 0)
    # the day the battery came up with this capacity: the first of the latest run of days at it (within
    # 5 mWh), not the time of this reading, which would always say today (hover on the health percent)
    full_at = ""
    days = sorted(k for k in hist if k != "design")
    if full_mwh > 0:
        for k in reversed(days):
            if abs(hist[k] - full_mwh) > 5:
                break
            full_at = k
    rating, loss, span = rate_history({k: v for k, v in hist.items() if k != "design"}, design_mwh)

    # one-shot full charge: asusd keeps the limit to go back to (asusctl battery oneshot); without asusctl, limit.py keeps it
    # in oneshot.json and this puts it back once the battery is full
    once = False
    import backend
    ron = rd("/etc/asusd/asusd.ron", "") if backend.name() == "asusctl" else ""
    m = re.search(r"base_charge_control_end_threshold:\s*(\d+)", ron or "")
    if m and int(m.group(1)) > 0 and limit == 100:
        once = True
    shot = os.path.expanduser("~/.local/share/gpu-orbit/oneshot.json")
    if os.path.exists(shot):
        try:
            base = int(json.load(open(shot)).get("base", 0))
        except (OSError, ValueError, TypeError):
            base = 0
        full_now = rd(b + "/status", "").strip() == "Full" or num(b + "/capacity", 0) >= 100
        if limit != 100 or not 20 <= base < 100:
            os.remove(shot)                   # changed since, or nothing to go back to
        elif full_now:
            import subprocess
            r = subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "limit.py"), str(base)],
                               capture_output=True, text=True, timeout=20)
            if r.returncode == 0:
                os.remove(shot) if os.path.exists(shot) else None
            limit = base if r.returncode == 0 else limit
        else:
            once = True

    ch = usbc_charger() if source == "usbc" else None
    # readings that failed this time (the widget shows a dash, and a problem once one lasts 15 s)
    fail = []
    if full <= 0 and num(b + "/capacity", -1) < 0:
        fail.append("battery")
    if design <= 0 or full <= 0:
        fail.append("health")
    if p < 0 and num(b + "/current_now", -1) < 0:
        fail.append("speed")
    if source == "usbc" and ch is None:
        fail.append("charger")
    if draw < 0:
        fail.append("draw")
    return {
        "fail": fail,
        "present": True,
        "chargerW": round(ch["w"]) if ch else -1,
        "chargerMaxW": round(ch["advertised"]) if ch else -1,
        "chargerRating": usbc_rating(ch, flow, ema, draw),
        "chargerKind": usbc_kind() if source == "usbc" else "",
        "health": round(100.0 * full / design, 1) if design > 0 else -1,
        "designWh": round(design, 1), "fullWh": round(full, 1), "fullAt": full_at, "nowWh": round(now_wh, 1),
        "pct": round(pct), "limit": limit, "ac": ac, "source": source, "flow": flow,
        "watts": round(ema, 1), "minutes": minutes,
        "rating": rating, "lossPct": round(loss, 1), "spanDays": span,
        "draw": round(draw) if draw >= 0 else -1, "drawSrc": "laptop", "drawMissing": draw_missing, "once": once,
    }


def main():
    print(json.dumps(reading()))


if __name__ == "__main__":
    main()

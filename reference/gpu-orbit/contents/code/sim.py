#!/usr/bin/env python3
"""GPU Orbit (Linux): a laptop that isn't there (port of the Windows helper's Sim.cs, the same seven).

`linux/orbit.sh simulate strix` (or `off`) writes the name to ~/.local/share/gpu-orbit/simulate and restarts the helper.
While it's on, everything that would read or change this laptop asks here instead: the state line, the battery,
G-Helper's menu and its clicks. Firmware, the keyboard, G-Helper, updates and restarts stay out of it. Switches take
about as long as on the real thing. Capacity and charger watts are from ASUS's spec pages; the readings are made up.
The simulated laptop's own state is a file in $XDG_RUNTIME_DIR/gpu-orbit (the clicks come from other processes).

  sim.py plug usbc|adapter|battery     sim.py charge <percent>     sim.py restart (what a reboot would bring)
  sim.py cooling ok|cpufan|gpufan|fans|cputemp|all
"""
import json, os, random, sys, time

DATA = os.path.expanduser("~/.local/share/gpu-orbit")
CHOSEN = os.path.join(DATA, "simulate")
RUN = os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "gpu-orbit")
STATE = os.path.join(RUN, "sim.json")

# model, gpu, eco, mux, design Wh, health, pct, limit, source, charger W, charger known, meter, idle W, profile,
# key colour, Optimized, keyboard
ALL = {
    "strix": ("ROG Strix G16 G614FR", "NVIDIA GeForce RTX 5070 Ti Laptop GPU", True, True, 90, 97.4, 64, 90, "adapter", 280, True, True, 28, 2, "ff0000", False, "zones"),
    "scar": ("ROG Strix SCAR 18 G835LX", "NVIDIA GeForce RTX 5090 Laptop GPU", True, True, 90, 96.1, 73, 80, "adapter", 380, True, True, 41, 2, "ff2a00", False, "keys"),
    "tuf": ("ASUS TUF Gaming A15 FA507UV", "NVIDIA GeForce RTX 4060 Laptop GPU", True, True, 90, 91.2, 41, 80, "usbc", 100, True, True, 19, 1, "00ff66", False, "firmware"),
    "g14": ("ROG Zephyrus G14 GA401QM", "NVIDIA GeForce RTX 3060 Laptop GPU", True, False, 76, 71.8, 37, 60, "battery", 180, True, True, 11, 0, "ffffff", False, "white"),
    "zenbook": ("ASUS Zenbook 14 UM3406HA", "", False, False, 75, 98.9, 82, 80, "adapter", 65, False, True, 6, 1, "ffffff", False, "firmware"),
    "z13": ("ROG Flow Z13 GZ302EA", "", False, False, 70, 95.3, 55, 100, "adapter", 200, True, True, 17, 1, "00ffff", False, "rgb"),
    "radeon": ("ASUS TUF Gaming A16 FA617XS", "AMD Radeon RX 7600S", True, True, 90, 88.6, 58, 75, "battery", 240, True, False, 13, 1, "ff8800", True, "firmware"),
}


def name():
    n = os.environ.get("GPU_ORBIT_SIMULATE")
    if n is None:
        try:
            with open(CHOSEN) as f:
                n = f.read().strip()
        except OSError:
            n = ""
    return n if n in ALL else ""


def spec():
    n = name()
    if not n:
        return None
    m, gpu, eco, mux, wh, health, pct, limit, source, cw, ck, meter, idle, prof, key, auto, kb = ALL[n]
    return {"name": n, "model": m, "gpu": gpu, "dgpu": 1 if gpu else 0, "eco": 1 if eco else 0, "mux": 1 if mux else 0,
            "designWh": wh, "health": health, "pct": pct, "limit": limit, "source": source, "chargerW": cw,
            "charger": 1 if ck else 0, "meter": 1 if meter else 0, "idleW": idle, "profile": prof, "key": key,
            "auto": auto, "keyboard": kb, "fnLock": 1 if n == "z13" else 0, "limitOk": True, "battery": True}


def load():
    s = spec()
    try:
        with open(STATE) as f:
            st = json.load(f)
        if st.get("name") == s["name"]:
            return s, st
    except (OSError, ValueError):
        pass
    st = {"name": s["name"], "eco": 1 if (s["auto"] and s["source"] == "battery") else 0, "mux": 1, "muxNext": -1,
          "gh": "eco" if (s["auto"] and s["source"] == "battery") else "standard", "profile": s["profile"],
          "source": s["source"], "pct": s["pct"], "limit": s["limit"], "watts": 0.0, "t": 0, "due": [],
          "fnLock": 0, "started": time.time()}
    return s, st


def save(st):
    os.makedirs(RUN, exist_ok=True)
    with open(STATE + ".tmp", "w") as f:
        json.dump(st, f)
    os.replace(STATE + ".tmp", STATE)


def later(st, secs, what):
    st["due"].append([time.time() + secs, what])


def advance(st):
    """What was due has happened."""
    now = time.time()
    keep = []
    for at, what in st["due"]:
        if at > now:
            keep.append([at, what])
            continue
        k, v = what
        if k == "eco":
            st["eco"] = v
            st["gh"] = "eco" if v else "standard"
        elif k == "profile":
            st["profile"] = v
    st["due"] = keep


def awake(s, st):
    if not s["gpu"] or st["eco"] == 1:
        return False
    return st["mux"] == 0 or (time.time() - st["started"]) % 60 < 20


def state_line():
    s, st = load()
    advance(st)
    save(st)
    nv = "1" if s["gpu"] and st["eco"] == 0 else "0"
    ds = "off" if nv == "0" else "active" if awake(s, st) else "suspended"
    prof = ("quiet", "balanced", "performance")[st["profile"]]
    mux = str(st["mux"]) if s["mux"] else ""
    dd = str(st["eco"]) if s["eco"] else ""
    pr = "1" if st["muxNext"] >= 0 else "0"
    gh = st["gh"] if s["gpu"] else ""
    mn = str(st["muxNext"]) if st["muxNext"] >= 0 else ""
    # as the real one: nothing until Fn Lock is pressed, then "on" or "off" and when
    fl = f"{'on' if st['fnLock'] else 'off'} {st['fnAt']}" if s["fnLock"] and st.get("fnAt") else ""
    return "|".join(["", ds, "", "", prof, mux, "Hybrid", dd, pr, gh, "0", "3", "", mn, nv, "0", fl, "1", "1", "ok", ""])


def cooling():
    return load()[1].get("cooling", "")


def battery():
    s, st = load()
    advance(st)
    full = s["designWh"] * s["health"] / 100
    proc = s["idleW"] * 0.45 * {0: 0.7, 1: 1.0, 2: 1.8}[st["profile"]]
    draw = proc + s["idleW"] * 0.55 + (9 if awake(s, st) else 0)
    ac = st["source"] != "battery"
    now = time.time()
    pct = st["pct"]
    spare = min(s["chargerW"] - draw, full * 0.9) * (1 if pct < 80 else max(0.12, (100 - pct) / 25)) if ac else -draw
    if ac and pct >= st["limit"]:
        spare = 0
    st["watts"] = spare if not st["t"] else st["watts"] + (spare - st["watts"]) * 0.3
    if st["t"]:
        pct = max(0, min(100, pct + st["watts"] * (now - st["t"]) / 3600 / full * 100))
    if ac and spare > 0:
        pct = min(pct, st["limit"])
    st["pct"], st["t"] = pct, now
    save(st)
    w = st["watts"] * (0.94 + random.random() * 0.12)
    flow = "charging" if w > 0.3 else "discharging" if w < -0.3 else ("full" if pct >= 99.5 else "idle")
    minutes = -1
    if flow == "charging":
        minutes = round((st["limit"] - pct) / 100 * full / max(w, 0.1) * 60)
    elif flow == "discharging":
        minutes = round(pct / 100 * full / max(-w, 0.1) * 60)
    wear = 100 - s["health"]
    return {"fail": [], "present": True, "chargerW": s["chargerW"] if st["source"] == "usbc" else -1,
            "chargerMaxW": s["chargerW"] if st["source"] == "usbc" else -1,
            "chargerRating": ("Good" if s["chargerW"] >= 100 else "Slow") if st["source"] == "usbc" else "",
            "chargerKind": "PD" if st["source"] == "usbc" else "",
            "health": s["health"], "designWh": s["designWh"], "fullWh": round(full, 1), "fullAt": "",
            "nowWh": round(full * pct / 100, 1), "pct": round(pct), "limit": st["limit"], "ac": ac,
            "source": st["source"] if s["charger"] else "charger" if ac else "battery", "flow": flow,
            "watts": round(w, 1), "minutes": minutes,
            "rating": "Excellent" if wear <= 5 else "Good" if wear <= 10 else "Fair" if wear <= 15 else "Poor",
            "lossPct": round(wear / 2, 1), "spanDays": 365,
            "draw": round(draw) if s["meter"] else -1, "drawSrc": "laptop", "drawMissing": not s["meter"], "once": False}


def menu():
    s, st = load()
    advance(st)
    its, i = [], 1

    def add(label, checked=False, sep=False, enabled=True):
        nonlocal i
        its.append({"id": i, "label": label, "enabled": enabled, "sep": sep, "checked": checked})
        i += 1
    for n, p in (("Silent", 0), ("Balanced", 1), ("Turbo", 2)):
        add(n, st["profile"] == p)
    if s["gpu"]:
        add("", sep=True)
        if s["eco"]:
            add("GPU: Eco (iGPU only)", st["gh"] == "eco")
        add("GPU: Standard (dGPU)", st["gh"] == "standard")
        if s["mux"]:
            add("GPU: Ultimate (MUX)", st["gh"] == "ultimate")
    add("", sep=True)
    add("Settings")
    if s["fnLock"]:
        add("FN-Lock", st["fnLock"] == 1)
    return {"items": its}


def click(label):
    s, st = load()
    advance(st)
    prof = {"Silent": 0, "Balanced": 1, "Turbo": 2}
    if label in prof:
        later(st, 0.9, ["profile", prof[label]])
    elif label.startswith("GPU: ") and s["gpu"]:
        to = "eco" if "Eco" in label else "ultimate" if "Ultimate" in label else "standard"
        if to == "ultimate" and s["mux"]:
            st["gh"], st["muxNext"] = "ultimate", 0
        elif st["mux"] == 0 or st["muxNext"] == 0:
            st["gh"], st["muxNext"] = to, 1 if st["mux"] == 0 else -1
        elif s["eco"]:
            st["gh"] = to
            later(st, 3 if to == "eco" else 7, ["eco", 1 if to == "eco" else 0])
    elif label == "FN-Lock" and s["fnLock"]:
        st["fnLock"] ^= 1
        st["fnAt"] = int(time.time() * 1000)
    else:
        save(st)
        return "no such entry"
    save(st)
    return "clicked " + label


def command(args):
    s, st = load()
    advance(st)
    if args[:1] == ["plug"] and args[1:2] and args[1] in ("usbc", "adapter", "battery"):
        st["source"] = args[1]
        if s["auto"] and s["eco"] and st["mux"] == 1:
            later(st, 3, ["eco", 0 if args[1] != "battery" else 1])
    elif args[:1] == ["charge"] and len(args) > 1:
        st["pct"] = max(0.0, min(100.0, float(args[1])))
    elif args[:1] == ["limit"] and len(args) > 1:
        st["limit"] = int(args[1])
    elif args[:1] == ["cooling"] and args[1:2] and args[1] in ("ok", "cpufan", "gpufan", "fans", "cputemp", "all"):
        st["cooling"] = "" if args[1] == "ok" else args[1]
    elif args[:1] == ["restart"]:
        if st["muxNext"] >= 0:
            st["mux"], st["muxNext"] = st["muxNext"], -1
        if st["mux"] == 0:
            st["eco"] = 0
        st["gh"] = "ultimate" if st["mux"] == 0 else "eco" if st["eco"] else "standard"
    else:
        return "usage: sim.py plug usbc|adapter|battery, charge <percent>, limit <n>, restart, cooling ok|cpufan|gpufan|fans|cputemp|all"
    save(st)
    return "ok"


if __name__ == "__main__":
    if not name():
        print("no simulated laptop (linux/orbit.sh simulate <name>)")
        sys.exit(1)
    print(command(sys.argv[1:]))

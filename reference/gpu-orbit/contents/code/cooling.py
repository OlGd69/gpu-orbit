#!/usr/bin/env python3
"""Notices when the laptop's embedded controller (EC) loses the fans or the temperature (port of the Windows helper's
Cooling.cs). It runs the cooling by itself, so nothing else says so. Read-only: hwmon.

A fault is one of these, once it has lasted:
  - a reading that has worked on this laptop fails (15 s);
  - the processor's fan stands still at 85 degrees or more (30 s);
  - the fans and the EC's temperature all stay exactly the same for 5 minutes while the processor's own sensor moves by 15
    degrees. Not from 85 on: a processor held at its limit does that too.
The processor's own sensor (k10temp, coretemp) doesn't come from the EC. The EC's is acpitz; on some laptops that is a
fixed number, so it only counts once it has been seen moving.

  cooling.py        the readings now
  cooling.py test   the rules, with made-up readings
"""
import glob, os, sys, time

LOST, STILL, FROZEN, HOT, SWING = 15, 30, 300, 85, 15


class Judge:
    """The rules alone, with the time handed in. has(what, works): whether this laptop ever gave that reading."""
    def __init__(self, has):
        self.has, self.since, self.last, self.same, self.same_at = has, {}, None, None, 0.0
        self.low, self.high, self.why, self.first_ec = 999, -999, "", None

    def lasts(self, what, on, t, wait):
        if not on:
            self.since.pop(what, None)
            return False
        return t - self.since.setdefault(what, t) >= wait

    def step(self, t, ec, cpu, gpu, own, dgpu):
        """ec: its temperature; cpu, gpu: fans in turns a minute; own: the processor's sensor. None: no reading.
        "" | cpufan | gpufan | fans | cputemp | all."""
        if self.last is None or t - self.last > 10:            # slept: all of it anew
            self.since, self.same, self.first_ec = {}, None, None
        self.last = t
        ec = ec if ec is not None and 0 < ec < 125 else None
        cpu, gpu = (v if v is not None and 0 <= v <= 12000 else None for v in (cpu, gpu))
        if ec is not None:
            if self.first_ec is None:
                self.first_ec = ec
            moves = self.has("ectemp", abs(ec - self.first_ec) >= 3)
        else:
            moves = self.has("ectemp", False)
        # a fan counts from the first time it was seen turning
        no_temp = self.lasts("temp", moves and ec is None, t, LOST)
        no_cpu = self.lasts("cpu", self.has("cpufan", bool(cpu)) and cpu is None, t, LOST)
        no_gpu = self.lasts("gpu", self.has("gpufan", bool(gpu)) and gpu is None and dgpu, t, LOST)
        stopped = self.lasts("stopped", self.has("cpufan", False) and cpu == 0 and own is not None and own >= HOT, t, STILL)
        if (ec, cpu, gpu) != self.same:
            self.same, self.same_at, self.low, self.high = (ec, cpu, gpu), t, 999, -999
        if own is not None:
            self.low, self.high = min(self.low, own), max(self.high, own)
        frozen = (moves and ec is not None and own is not None and own < HOT and t - self.same_at >= FROZEN
                  and self.high - self.low >= SWING)
        self.why = ("the readings stand still" if frozen else "no reading" if no_temp or no_cpu or no_gpu
                    else "the fan stands still" if stopped else "")
        c = no_cpu or stopped
        return ("all" if frozen or no_temp and (c or no_gpu) else "cputemp" if no_temp else "fans" if c and no_gpu
                else "cpufan" if c else "gpufan" if no_gpu else "")


def number(path):
    try:
        with open(path) as f:
            return int(f.read())
    except (OSError, ValueError):
        return None


def folder(*names):
    for h in sorted(glob.glob("/sys/class/hwmon/hwmon*")):
        try:
            with open(h + "/name") as f:
                if f.read().strip() in names:
                    return h
        except OSError:
            pass
    return ""


def readings():
    """(EC's temperature, processor's fan, graphics card's fan, processor's own sensor); None for what can't be read."""
    fans, ec, own = folder("asus"), folder("acpitz"), folder("k10temp", "coretemp")
    deg = lambda h: (lambda v: None if v is None else v / 1000)(number(h + "/temp1_input")) if h else None
    return deg(ec), number(fans + "/fan1_input") if fans else None, number(fans + "/fan2_input") if fans else None, deg(own)


FAULT = [""]
JUDGE = [None]


def poll(dgpu, log):
    """Every 2 s, from the helper. The fault, or ""."""
    if JUDGE[0] is None:
        import laptop
        JUDGE[0] = Judge(laptop.has)
    r = readings()
    now = JUDGE[0].step(time.monotonic(), *r, dgpu)
    if now != FAULT[0]:
        said = "EC %s, fans %s %s, processor %s" % tuple("no answer" if v is None else v for v in r)
        log("cooling:", f"{now} fault, {JUDGE[0].why} ({said})" if now else f"readings are back ({said})")
        FAULT[0] = now
    return now


def test():
    bad = 0

    def one(name, want, *spans, seen=("ectemp", "cpufan", "gpufan"), dgpu=True):
        """spans: (seconds, reading or a function of the second)"""
        nonlocal bad
        known = set(seen)

        def has(what, works):
            if works:
                known.add(what)
            return what in known
        j, t, got = Judge(has), 0, ""
        for secs, r in spans:
            for _ in range(secs // 2):
                got = j.step(t, *(r(t) if callable(r) else r), dgpu)
                t += 2
        ok = got == want
        bad += not ok
        print("ok  " if ok else "FAIL", name, "" if ok else f"[{got!r}, not {want!r}]")
    good = (50, 2300, 2500, 55)
    swing = lambda t: 45 + (t // 20 % 2) * 20
    one("all fine", "", (60, good))
    one("processor's fan lost", "cpufan", (10, good), (20, (50, None, 2500, 55)))
    one("the same, for a moment", "", (10, good), (8, (50, None, 2500, 55)), (10, good))
    one("65535 counts as lost", "cpufan", (10, good), (20, (50, 6553500, 2500, 55)))
    one("both fans lost", "fans", (10, good), (20, (50, None, None, 55)))
    one("temperature lost", "cputemp", (10, good), (20, (None, 2300, 2500, 55)))
    one("everything lost", "all", (10, good), (20, (None, None, None, 55)))
    one("back again", "", (10, good), (20, (None, None, None, 55)), (4, good))
    one("graphics card's fan lost while the card is off", "", (10, good), (20, (50, 2300, None, 55)), dgpu=False)
    one("a laptop that never had these", "", (60, (None, None, None, 55)), seen=())
    one("fans off while cool", "", (400, (45, 0, 0, 55)))
    one("fan stands still while hot", "cpufan", (10, good), (40, (88, 0, 0, 90)))
    one("everything frozen while the processor's sensor moves", "all", (320, lambda t: (50, 2300, 2500, swing(t))))
    one("steady, and so is the processor", "", (400, good))
    one("a fixed EC temperature, fans off", "", (400, lambda t: (28, 0, 0, swing(t))), seen=("cpufan", "gpufan"))
    one("held at its limit", "", (400, lambda t: (88, 5000, 5200, 88 + t // 20 % 2)))
    print("ALL GOOD" if not bad else f"{bad} FAILED")
    return bad


if __name__ == "__main__":
    if sys.argv[1:] == ["test"]:
        sys.exit(1 if test() else 0)
    print("EC %s, fans %s %s, processor %s" % readings())

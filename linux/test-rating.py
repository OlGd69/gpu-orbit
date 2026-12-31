#!/usr/bin/env python3
"""The battery rating (battery.py rate_history) on made-up histories. Needs nothing, writes nothing."""
import datetime, os, random, sys
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../reference/gpu-orbit/contents/code"))
import battery as b
T = datetime.date.today(); bad = 0
def h(days, f): return {(T - datetime.timedelta(days=days - 1 - i)).isoformat(): round(f(i)) for i in range(days)}
def ok(name, got, want):
    global bad
    good = got[0] in want; bad += not good
    print("ok " if good else "BAD", name, got[0], round(got[1], 1), "% in", got[2], "days")
R = lambda x: b.rate_history(x, 73000)
random.seed(4); n = lambda: random.uniform(-300, 300)
ok("no history", R({}), ["New"]); ok("no design", b.rate_history({}, 0), ["Unknown"]); ok("ten days", R(h(10, lambda i: 73000)), ["New"])
for y, w in ((0, "Excellent"), (3, "Excellent"), (7.5, "Good"), (12.5, "Fair"), (20, "Poor")):
    ok(f"{y} % a year, noisy", R(h(300, lambda i: 73000 - 730 * y * i / 365 + n())), [w])
good = lambda i: 73000 - 730 * 7.5 * i / 365 + n()
ok("a jump last week keeps the rating", R(h(200, lambda i: good(i) - (2500 if i > 193 else 0))), ["Good"])
ok("a jump up keeps it too", R(h(200, lambda i: good(i) + (2500 if i > 193 else 0))), ["Good"])
ok("20 days after a jump: still the old one", R(h(220, lambda i: good(i) if i < 200 else 65000 - 40 * (i - 200))), ["Good"])
ok("90 days after a jump: a new one", R(h(290, lambda i: good(i) if i < 200 else 65000 - 40 * (i - 200) + n())), ["Poor"])
ok("no clear pace since the jump: the old one", R(h(270, lambda i: good(i) if i < 200 else 65000 - (0 if i < 245 else 90 * (i - 245)))), ["Good"])
import time
saw = h(365, lambda i: 73000 + (0 if i < 180 else 90 * min(i - 180, 90) - (0 if i < 270 else 120 * (i - 270))))      # no jump, no clear pace
b.STEADY = -1                                # nothing is ever steady: the longest way through
b._rated.clear(); t = time.time(); R(saw); t = time.time() - t
ok(f"a year of wild readings takes {t:.2f} s", ("fast" if t < 1 else "slow", 0, 0), ["fast"])
sys.exit(1 if bad else print("ALL GOOD"))

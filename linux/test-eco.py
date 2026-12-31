#!/usr/bin/env python3
"""test-eco.py: Eco after Ultimate was picked in the same boot (eco.py), against a G-Helper that isn't there. Nothing real is touched:
its config is a file in a temporary folder, and every command (systemctl, G-Helper's menu, the MUX write) is answered here."""
import json, os, sys, tempfile, types
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../reference/gpu-orbit/contents/code"))
import eco
BOOT = "11111111-2222-3333-4444-555555555555"
bad = 0


class GHelper:
    """What the real one does: Ultimate leaves a note for this boot; with that note Eco is refused with an error; going back, it skips the MUX."""
    def __init__(self, mode, latched, mux, skips=True, muxok=True, menu=True, own=True):
        self.mode, self.mux, self.skips, self.muxok, self.menu, self.own = mode, mux, skips, muxok, menu, own
        self.log, self.sched, self.mem, self.up = [], "", latched, True
        self.save()

    def save(self):
        open(eco.CONFIG, "w").write('{\n  "gpu_mode": "%s",\n  "mux_zero_latched_boot_id": "%s",\n  "other": 5\n}' % (self.mode, BOOT if self.mem else ""))

    def sh(self, cmd, timeout=0):
        c = " ".join(cmd)
        if "systemctl --user stop" in c:
            self.save(); self.up = False
        elif "systemctl --user start" in c:
            self.up = True; self.log.append("restart")
            self.mem = BOOT in open(eco.CONFIG).read()
            if self.mode == "eco" and not self.mem and self.own:
                self.sched = "eco"
        elif c.endswith("ghmenu.py list"):
            return 0, json.dumps({"items": [{"id": 1, "label": "GPU: Eco (iGPU only)"}, {"id": 2, "label": "GPU: Standard (dGPU)"}] if self.up and self.menu else []})
        elif "ghmenu.py click" in c:
            if "Standard" in c:
                self.mode = "standard"; self.log.append("Standard")
                if not self.skips:
                    self.mux = "1"
            elif self.mem:
                self.mode = "eco"; self.log.append("REFUSED")
            else:
                self.mode, self.sched = "eco", "eco"; self.log.append("Eco")
            self.save()
        elif "muxfix.sh" in c:
            if not self.muxok:
                return 1, "failed 1 write-refused"
            self.mux = "1"; self.log.append("mux=1"); return 0, "ok 1"
        return 0, ""


def run(name, g, what, ok, log, sched="eco"):
    global bad
    res = []
    eco.sh, eco.last_mux_write, eco.trigger = g.sh, lambda: g.mux, lambda: g.sched
    def out(o, why):
        res.append((o, why)); raise SystemExit
    eco.out = out
    try:
        what()
    except SystemExit:
        pass
    good = res and res[0][0] == ok and g.log == log and g.sched == sched and '"other": 5' in open(eco.CONFIG).read()
    bad += not good
    print("ok  " if good else "BAD ", name, "" if good else f"{res} {g.log} {g.sched!r}")


with tempfile.TemporaryDirectory() as d:
    eco.CONFIG, eco.boot_id, eco.time = d + "/config.json", lambda: BOOT, types.SimpleNamespace(sleep=lambda s: None)
    run("no Ultimate in this boot: just Eco", GHelper("standard", False, ""), eco.eco, True, ["Eco"])
    run("Ultimate, back to Hybrid, Eco: no refusal", GHelper("standard", True, "1"), eco.eco, True, ["restart", "Eco"])
    run("Ultimate still queued, straight to Eco", GHelper("ultimate", True, "0"), eco.eco, True, ["Standard", "mux=1", "restart", "Eco"])
    run("the same, G-Helper writes the MUX itself", GHelper("ultimate", True, "0", skips=False), eco.eco, True, ["Standard", "restart", "Eco"])
    run("back to Hybrid, the MUX not repaired yet", GHelper("standard", True, "0"), eco.eco, True, ["mux=1", "restart", "Eco"])
    run("the MUX can't be put back: never Eco", GHelper("ultimate", True, "0", muxok=False), eco.eco, False, ["Standard"], "")
    run("G-Helper's menu is gone: never a restart", GHelper("ultimate", True, "0", menu=False), eco.eco, False, [], "")
    run("refused in G-Helper's window, it schedules by itself", GHelper("eco", True, "1"), eco.unlatch, True, ["restart"])
    run("refused in G-Helper's window, asked again", GHelper("eco", True, "1", own=False), eco.unlatch, True, ["restart", "Eco"])
    run("refused with Ultimate queued: left alone", GHelper("eco", True, "0"), eco.unlatch, False, [], "")
print("ALL GOOD" if not bad else f"{bad} BAD"); sys.exit(bool(bad))

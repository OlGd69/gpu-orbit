#!/usr/bin/env python3
"""The GPU mode picked last, on Linux or on Windows (the Windows half: helper/src/GpuSync.cs).

Eco picked here waits for the next logout or start of Linux, and G-Helper may apply it without telling the firmware, so
Windows would come up in Hybrid. The pick goes over the EFI partition (shared.py) as {"gpu": "eco"|"hybrid", "gpuRev": n}:
every pick adds 1 and the higher number is the newer one, as with the charge limit.

A pick is a change of G-Helper's own gpu_mode, sent once it is on or queued (a restart may lead into Windows), not what
the laptop started in, nor what Optimized does. Ultimate isn't part of this: it is in the firmware, which both systems
read. Windows' newer pick is asked of G-Helper once after login, as a click in the menu does; nothing here writes to the
hardware.

GpuSync only decides (no files, no clock of its own), so every case can be tried with made-up readings.
"""
STEADY = 1.0       # seconds a pick has to hold before it is sent
AGAIN, TRIES = 10.0, 3
GRACE = 8.0        # G-Helper just started: what it changes in its settings now is its own doing


def mode_of(gpu_mode):
    return {"eco": "eco", "standard": "hybrid", "hybrid": "hybrid", "optimized": "hybrid", "ultimate": "ultimate"}.get((gpu_mode or "").lower(), "")


def running(mux, dgpu_disable, nvidia_there):
    if mux == "0":
        return "ultimate"
    return "eco" if dgpu_disable == "1" or not nvidia_there else "hybrid"


def to_save(mine, theirs, gh, auto, live):
    """Before G-Helper starts (ghpick.py): what its saved mode should say instead, "eco" or "standard", or "" to leave it. Only what
    is running already, and only when that is Windows' newer pick and nothing was picked here since. A saved Ultimate that isn't
    running (nor queued: ghpick.py) is always from before this start, whatever was noted here about it."""
    if auto or live not in ("eco", "hybrid") or gh not in ("eco", "hybrid", "ultimate") or gh == live or not theirs:
        return ""
    r = mine.get("gpuRev", 0)
    if theirs[0] != live or theirs[1] <= (r if isinstance(r, int) and not isinstance(r, bool) else 0):
        return ""
    if gh != "ultimate" and mine.get("gpuGh") not in (None, "", gh):
        return ""
    return "eco" if live == "eco" else "standard"


class GpuSync:
    def __init__(self, mine, keep, log=print):
        self.mine, self.keep, self.log = mine, keep, log      # mine: gpu, gpuRev, gpuGh (G-Helper's mode last accounted for)
        self.first = self.base = None
        self.up = None                 # when G-Helper came up, if that was after us
        self.seen_down = False
        self.looked = False            # Windows' pick has been dealt with, this session
        self.taking = None             # (mode, rev) asked of G-Helper
        self.asked_from, self.reached = "", False
        self.tries, self.last_try = 0, 0.0
        self.want, self.since = None, 0.0
        self.quiet = False             # G-Helper's Eco may be about to give way to Windows' pick: nothing to say about it yet

    def rev(self):
        r = self.mine.get("gpuRev", 0)
        return r if isinstance(r, int) and not isinstance(r, bool) else 0

    def _set(self, mode, rev):
        if self.mine.get("gpu", "") != mode or self.rev() != rev:
            self.mine.update(gpu=mode, gpuRev=rev)
            self.keep()

    def _account(self, gh):
        self.base = gh
        if self.mine.get("gpuGh") != gh:
            self.mine["gpuGh"] = gh
            self.keep()

    @staticmethod
    def intent(live, gh, sched, mux_next):
        """The mode that is on or certain to come, "" for Ultimate or nothing certain yet."""
        if gh not in ("eco", "hybrid"):
            return ""
        if live == "ultimate":
            return gh if mux_next == "1" else ""
        if mux_next == "0":
            return ""
        return gh if gh == "hybrid" or live == "eco" or sched else ""

    def tick(self, live, gh, sched, mux_next, auto, ghelper, settled, theirs, now):
        """live: the running mode. gh: G-Helper's chosen mode. sched: it has scheduled Eco. mux_next: "0"/"1" once the MUX was
        written this boot. auto: Optimized. settled: Windows' answer is in, or none will come. theirs: (mode, rev) or None.
        Returns the mode to ask G-Helper for, or ""."""
        ask = self._tick(live, gh, sched, mux_next, auto, ghelper, settled, theirs, now)
        # G-Helper still has the mode saved that ran here last, and at login it schedules an old Eco again. While Windows'
        # answer is awaited or its Hybrid is being taken over, that isn't a pick, so the widget doesn't announce it.
        newer = theirs is not None and theirs[1] > self.rev()
        self.quiet = live == "hybrid" and not auto and (
            self.taking is not None and self.taking[0] == "hybrid"
            or not self.looked and gh == "eco" and gh == self.first and (not settled or newer and theirs[0] == "hybrid"))
        return ask

    def _tick(self, live, gh, sched, mux_next, auto, ghelper, settled, theirs, now):
        if gh == "":
            return ""                                  # its settings can't be read just now
        if self.base is None:
            self.first = gh
            self.base = self.mine.get("gpuGh") or gh
            if not self.mine.get("gpuGh"):
                self._account(gh)
        if not ghelper:
            self.seen_down, self.up = True, None
        elif self.up is None:
            self.up = now if self.seen_down else now - GRACE
        if gh != self.first and (self.up is None or now - self.up < GRACE):
            self.first = gh
            self._account(gh)
        trev = theirs[1] if theirs else 0
        newer = trev > self.rev()

        if auto:
            self.taking, self.first = None, gh
            self._account(gh)
            if settled and not self.looked:
                self.looked = True
                if newer:
                    self._set(*theirs)
            return ""
        if live == "ultimate" and mux_next != "1":
            if settled:
                self.looked = True
                self._set("", max(self.rev(), trev))
            if gh == "ultimate":
                self._account(gh)
            self.taking = None
            return ""

        want = self.intent(live, gh, sched, mux_next)
        if want != self.want:
            self.want, self.since = want, now
        steady = now - self.since >= STEADY

        if self.taking:
            mode, rev = self.taking
            if gh == mode:
                self.reached = True
            if want == mode:
                if steady:
                    self.taking = None
                    self._account(gh)
                    self._set(mode, rev)
                    self.log(f"GPU mode {mode} from Windows is on or queued (change {rev})")
                return ""
            if gh not in (mode, self.asked_from) or (self.reached and gh != mode):
                self.taking = None                     # something else was picked here meanwhile: that is the newer one
                self.base = mode
            elif now - self.last_try < AGAIN:
                return ""
            elif self.tries >= TRIES:
                self.log(f"GPU mode {mode} from Windows wasn't taken over. Tried again at the next start")
                self.taking = None
                self._account(gh)
                return ""
            else:
                self.tries, self.last_try = self.tries + 1, now
                return mode

        if not self.looked:
            if not settled:
                return ""
            if newer and gh == self.first:             # nothing was picked here since login
                if theirs[0] == want:
                    if not steady:
                        return ""
                    self._account(gh)
                    self._set(*theirs)
                elif live == "ultimate" or mux_next == "0" or not ghelper:
                    return ""                          # a mode waits for a restart here, or G-Helper isn't up yet
                                                       # (an Eco scheduled is no reason to wait: G-Helper does that itself at login)
                else:
                    self.looked = True
                    self.taking, self.asked_from, self.reached = theirs, gh, False
                    self.tries, self.last_try = 1, now
                    self.log(f"GPU mode {theirs[0]} was picked on Windows (change {trev}), {gh} here: asking G-Helper for it")
                    return theirs[0]
            self.looked = True

        if gh == self.base or not want or not steady:
            return ""
        self._account(gh)
        if want == self.mine.get("gpu") and self.rev() > 0 and not newer:
            return ""
        self._set(want, max(self.rev(), trev) + 1)
        self.log(f"GPU mode {want} is for Windows too (change {self.rev()})")
        return ""

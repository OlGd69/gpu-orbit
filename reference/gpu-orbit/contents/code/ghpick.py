#!/usr/bin/env python3
"""Before G-Helper starts: its saved GPU mode follows a newer pick from Windows.

G-Helper keeps the last mode it was told here ("gpu_mode" in ~/.config/ghelper/config.json) and puts it back when it starts.
After a pick on Windows that is out of date, and the laptop runs in Windows' mode already, as the firmware remembers it:
  saved Eco, running Hybrid     G-Helper schedules Eco for the next start and says so, until Orbit asks it for Hybrid
  saved Standard, running Eco   G-Helper turns the dGPU on again, and Eco then needs another restart
  saved Ultimate, running Eco   the same, and it queues Ultimate in the firmware on top
So ghelper-notray.sh runs this first. It only ever makes the saved mode say what is running (gpusync.to_save): with anything
else to do, or anything it can't read, it leaves the file alone and gpusync.py asks G-Helper as usual, once it is up.

Only the value of that one key changes, every other byte stays, written next to it and renamed. Never while G-Helper runs
(it would write its own copy back), never with Optimized on, never in Ultimate. Nothing here touches the hardware.

  ghpick.py         do it; one line for the journal if something changed or went wrong. Always exit status 0
  ghpick.py look    only say what it would do, and why
  ghpick.py test    made-up logins in a temporary folder
"""
import json, os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
KEY = re.compile(rb'("gpu_mode"\s*:\s*")([A-Za-z]*)(")')
WAIT = 4                                  # seconds for Windows' file: G-Helper waits for this


def set_mode(path, was, mode):
    """gpu_mode from was to mode. None, or why not."""
    path = os.path.realpath(path)
    with open(path, "rb") as f:
        old = f.read()
    if [m[1] for m in KEY.findall(old)] != [was.encode()]:
        return "gpu_mode isn't there once, as it was read"
    new = KEY.sub(lambda m: m[1] + mode.encode() + m[3], old)
    a, b = json.loads(old), json.loads(new)
    if a.get("gpu_mode") != was or dict(a, gpu_mode=mode) != b:
        return "it would change more than gpu_mode"
    tmp, st = path + ".gpu-orbit.tmp", os.stat(path)
    try:
        with open(tmp, "wb") as f:
            os.chmod(tmp, st.st_mode & 0o7777)
            f.write(new)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)
    return None


def run(look=False):
    """What happened, in words; "" when there is nothing to say (always something with look)."""
    import gpusync, shared, sim
    why = (lambda s: s) if look else (lambda s: "")
    if sim.name():
        return why("a simulated laptop: nothing to do")
    if not os.path.exists(shared.ESP_SOCK) or not os.path.exists(shared.DUAL):
        return why("dual boot isn't set up")
    if shared.load(shared.DUAL, {}).get("wants", True) is False:
        return why("sharing with Windows is off")
    import helper
    p = helper.state_line().split("|")
    if len(p) < 18 or p[5] not in ("0", "1"):
        return why("no MUX reading")
    if p[17] != "0" and not look:
        return ""                         # G-Helper is running
    with open(shared.GHELPER, encoding="utf-8") as f:
        c = json.load(f)
    saved = c.get("gpu_mode")
    if saved not in ("eco", "standard", "ultimate"):
        return why(f"G-Helper has '{saved}' saved")
    if saved == "ultimate" and "1" in (p[8], p[10]):
        return why("Ultimate was picked since this start and waits for the next")
    auto = c.get("gpu_auto") in (1, "1", True)
    live = gpusync.running(p[5], p[7], p[14] == "1")
    s = shared.Shared()
    a = s.esp_ask(wait=WAIT)
    w = a.get("windows") or {}
    theirs = (w["gpu"], w["gpuRev"]) if w.get("gpu") in ("eco", "hybrid") and isinstance(w.get("gpuRev"), int) else None
    mode = gpusync.to_save(s.mine, theirs, gpusync.mode_of(saved), auto, live)
    said = (f"running {live}, G-Helper has {saved} saved{' and Optimized on' if auto else ''}, Windows picked "
            + (f"{theirs[0]} (change {theirs[1]}; ours {s.gpu.rev()})" if theirs else f"nothing ({a.get('error') or 'none in its file'})"))
    if not mode:
        return why(said + ": left alone")
    if look:
        return said + f": would save {mode}" + ("" if p[17] == "0" else ", but not while G-Helper runs")
    if helper.ghelper_running():
        return ""
    err = set_mode(shared.GHELPER, saved, mode)
    return said + (f": not changed, {err}" if err else f": saved {mode} before it starts")


def test():
    import shutil, tempfile
    import gpusync, helper, shared, sim
    d = tempfile.mkdtemp(prefix="ghpick-")
    j = lambda n: os.path.join(d, n)
    shared.GHELPER, shared.MINE, shared.DUAL, shared.ESP_SOCK = j("config.json"), j("shared.json"), j("dual.json"), j("sock")
    sim.name = lambda: ""
    text = '{\r\n  "gpu_mode_note": "x",\r\n  "gpu_auto": %d,\n  "gpu_mode" : "%s",\n  "name": "\u00e9 \\u00e9",\n  "charge_limit": 80\n}'
    bad = 0

    def one(name, want, live="hybrid", saved="eco", win=("hybrid", 6), mine=("eco", 5, "eco"), auto=0, up=False, late=False, queued=False, wants=True, dual=True, raw=None, error=""):
        nonlocal bad
        before = (raw if raw is not None else text % (auto, saved)).encode()
        with open(shared.GHELPER, "wb") as f:
            f.write(before)
        os.chmod(shared.GHELPER, 0o600)
        open(shared.ESP_SOCK, "w").close()
        shared.save(shared.MINE, dict(zip(("gpu", "gpuRev", "gpuGh"), mine)) if mine else {})
        if os.path.exists(shared.DUAL):
            os.remove(shared.DUAL)
        if dual:
            shared.save(shared.DUAL, {"state": "installed", "wants": wants})
        p = [""] * 21
        p[5], p[7], p[14], p[17] = "0" if live == "ultimate" else "1", "1" if live == "eco" else "0", "0" if live == "eco" else "1", "1" if up else "0"
        p[8] = "1" if queued else "0"
        helper.state_line = lambda: "|".join(p)
        helper.ghelper_running = lambda: up or late
        shared.Shared.esp_ask = lambda self, linux=None, wait=20: {"error": error, "windows": {"gpu": win[0], "gpuRev": win[1]} if win else None}
        try:
            said = run()
        except Exception as e:                  # main() says it and goes on
            said = repr(e)
        with open(shared.GHELPER, "rb") as f:
            after = f.read()
        expect = before.replace(b'"gpu_mode" : "' + saved.encode(), b'"gpu_mode" : "' + want.encode()) if want else before
        ok = after == expect and (after != before) == bool(want) and os.stat(shared.GHELPER).st_mode & 0o777 == 0o600 and not os.path.exists(shared.GHELPER + ".gpu-orbit.tmp")
        bad += not ok
        print("ok  " if ok else "FAIL", name + (f"  [{said}]" if said else ""))
    try:
        one("Hybrid picked on Windows, Eco saved here", "standard")
        one("Eco picked on Windows, Standard saved here", "eco", live="eco", saved="standard", win=("eco", 6), mine=("hybrid", 5, "hybrid"))
        one("the first pick ever, nothing kept here", "standard", win=("hybrid", 1), mine=None)
        one("saved and running agree", "", saved="standard", mine=("hybrid", 5, "hybrid"))
        one("Windows' pick is older", "", win=("hybrid", 4))
        one("the same number", "", win=("hybrid", 5))
        one("Windows picked nothing", "", win=None)
        one("Windows' file can't be read", "", win=None, error="timed out")
        one("the laptop doesn't run in Windows' pick", "", live="eco", saved="eco")
        one("Eco picked there, Hybrid running, Eco saved", "", win=("eco", 6))
        one("Ultimate running", "", live="ultimate")
        one("Eco picked on Windows, Ultimate saved here", "eco", live="eco", saved="ultimate", win=("eco", 45), mine=("", 44, "ultimate"))
        one("the same, Ultimate not noted here", "eco", live="eco", saved="ultimate", win=("eco", 45), mine=("hybrid", 44, "hybrid"))
        one("Hybrid picked on Windows, Ultimate saved here", "standard", saved="ultimate", mine=("", 5, "ultimate"))
        one("Ultimate saved and queued since this start", "", saved="ultimate", mine=("", 5, "ultimate"), queued=True)
        one("Ultimate saved, Windows' pick no newer", "", saved="ultimate", win=("hybrid", 5), mine=("", 5, "ultimate"))
        one("Ultimate saved, Windows picked something else than runs", "", live="hybrid", saved="ultimate", win=("eco", 6))
        one("Optimized on", "", auto=1)
        one("Optimized saved as the mode", "", saved="optimized")
        one("picked here since it was last looked at", "", mine=("hybrid", 5, "hybrid"))
        one("G-Helper is running", "", up=True)
        one("G-Helper came up meanwhile", "", late=True)
        one("sharing is off", "", wants=False)
        one("dual boot isn't set up", "", dual=False)
        one("damaged settings", "", raw='{"gpu_mode": "eco"')
        one("the key twice", "", raw='{"gpu_mode" : "eco", "a": {"gpu_mode" : "eco"}}')
        one("no gpu_mode yet", "", raw="{}")
    finally:
        shutil.rmtree(d, ignore_errors=True)
    print("ALL GOOD" if not bad else f"{bad} FAILED")
    return bad


def main():
    what = sys.argv[1] if len(sys.argv) > 1 else ""
    if what == "test":
        return 1 if test() else 0
    try:
        said = run(look=what == "look")
    except Exception as e:                      # G-Helper starts either way
        said = f"left alone: {e!r}"
    if said:
        print("gpu-orbit: G-Helper's saved GPU mode:", said, flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())

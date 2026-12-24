#!/usr/bin/env python3
"""Which of Plasma's panels the widget is in (the settings card's Position). Changes only our own widgets.

  panels.py list               {"edges": [the edges with a panel on a connected screen], "n": how many such panels,
                               "screens": on how many screens, "now": what the copies amount to (classify),
                               "spots": {applet: {"places": those its panel has, "now": the one it is in or ""}}}
  panels.py apply MODE [KEEP]  puts copies where MODE needs them, then says the same as list
  panels.py settle             after a change by hand: also "mode", the choice that fits now, when it isn't the one in force
  panels.py place P ID|all     moves a copy (or each one, in the panels that have such a place) to P: start middle end tray clock
  panels.py tidy               takes out the copy that was to go when its menu closed
       smart                   one on each screen that has one (on every screen when only one has): main.qml shows one of
                               them. Each stays in the panel it is in.
       smart-top ...           the same, in the panel at that edge where the screen has one
       top bottom left right   one in every panel at that edge
       all                     one in every panel
       manual                  as they are

The copies move: new ones go in first, then the ones the mode leaves out are taken out. Where each was in its panel is
kept in panels.json ("spots"), so it comes back there; a panel that never had one gets it at the same place as the others.
KEEP is the applet whose settings card is asking: it stays (the answer says "kept") until its menu has closed.
"""
import json, os, re, subprocess, sys, time

ID = "org.oliver.gpuorbit"
SPOTS = os.path.expanduser("~/.local/share/gpu-orbit/panels.json")
EDGES = ("top", "bottom", "left", "right")
PLACES = ("start", "middle", "end", "tray", "clock")

# The widget into the panel and place picked in the setup. Places: "start" (after a launcher that leads), "middle"
# (between two spacers; with one, a second goes after the widget), "end", "tray" and "clock" (just before them).
# Plasma's margin separators mark off a part of the panel where widgets are drawn smaller (by default the tray's): the
# widget goes before that part, never in it; at the very end, a separator before it closes the part.
# An unknown panel: the main screen's with the system tray, else any with one, else the first.
ADD_JS = """
var best = panelById(%d), place = "%s";
if (!best) {
    var ps = panels(), score = -1;
    for (var i = 0; i < ps.length; i++) {
        var ws = ps[i].widgets(), tray = false;
        for (var j = 0; j < ws.length; j++) if (ws[j].type == "org.kde.plasma.systemtray") tray = true;
        var s = (tray ? 2 : 0) + (ps[i].screen == 0 ? 1 : 0);
        if (s > score) { score = s; best = ps[i]; }
    }
}
if (best) {
    var ws = best.widgets(), order = [];
    for (var j = 0; j < ws.length; j++) order.push({t: ws[j].type, i: ws[j].index});
    order.sort(function (a, b) { return a.i - b.i; });
    var spacers = [], at = -1, launchers = ["org.kde.plasma.kickoff", "org.kde.plasma.kicker", "org.kde.plasma.kickerdash"];
    for (var j = 0; j < order.length; j++) if (order[j].t == "org.kde.plasma.panelspacer") spacers.push(order[j].i);
    for (var j = 0; j < order.length; j++) {
        if (place == "tray" && order[j].t == "org.kde.plasma.systemtray") at = order[j].i;
        if (place == "clock" && order[j].t == "org.kde.plasma.digitalclock") at = order[j].i;
    }
    if (place == "start") at = order.length && launchers.indexOf(order[0].t) >= 0 ? order[0].i + 1 : 0;
    if (place == "middle" && spacers.length >= 2) at = spacers[1];
    if (place == "middle" && spacers.length == 1) at = spacers[0] + 1;
    if (at < 0 && place != "end") {             // what the place names isn't there (any more): next to the tray, else the end
        for (var j = 0; j < order.length; j++) if (order[j].t == "org.kde.plasma.systemtray") at = order[j].i;
    }
    var small = -1, end = at < 0;               // where the small part around that place begins, -1 when it isn't in one
    for (var j = 0; j < order.length && (end || order[j].i < at); j++)
        if (order[j].t == "org.kde.plasma.marginsseparator") small = small < 0 ? order[j].i : -1;
    if (small >= 0 && end) best.addWidget("org.kde.plasma.marginsseparator");
    else if (small >= 0) at = small;
    var w = best.addWidget("%s");
    if (at >= 0) w.index = at;
    if (place == "middle" && spacers.length == 1) { var sp = best.addWidget("org.kde.plasma.panelspacer"); sp.index = w.index + 1; }
    print("added to panel " + best.id + " on screen " + best.screen + ", " + place + ", at " + w.index);
}
"""

LIST_JS = """
var ps = panels(), r = [];
for (var i = 0; i < ps.length; i++) {
    var ws = ps[i].widgets(), v = [];
    for (var j = 0; j < ws.length; j++) v.push({id: ws[j].id, t: ws[j].type, i: ws[j].index});
    v.sort(function (a, b) { return a.i - b.i; });
    r.push({id: ps[i].id, loc: ps[i].location, screen: ps[i].screen, w: v});
}
print(JSON.stringify(r));
"""


def script(js):
    r = subprocess.run(["gdbus", "call", "--session", "-d", "org.kde.plasmashell", "-o", "/PlasmaShell",
                        "-m", "org.kde.PlasmaShell.evaluateScript", js], capture_output=True, text=True, timeout=20)
    m = re.match(r"\('(.*)',\)$", r.stdout.strip(), re.S)
    if r.returncode or not m:
        raise RuntimeError((r.stderr or r.stdout).strip()[:300])
    return m.group(1)


def read():
    """The panels on connected screens."""
    return [p for p in json.loads(script(LIST_JS)) if p["screen"] >= 0]


def ours(p):
    return [w["id"] for w in p["w"] if w["t"] == ID]


def place_of(panels):
    """Where the first copy is, in the words of ADD_JS."""
    p = min((p for p in panels if ours(p)), key=lambda p: min(ours(p)), default=None)
    return spot(p)["place"] if p else "tray"


def spot(p):
    """Where our copy is in this panel: {"place": in the words of ADD_JS, "before": the widget right after it, or 0}."""
    k = [w["t"].replace("org.kde.plasma.", "") for w in p["w"]]
    at = k.index(ID)
    after = [x for x in k[at + 1:] if x != "marginsseparator"]
    if "panelspacer" in k[:at] and "panelspacer" in after:
        place = "middle"
    elif after[:1] == ["systemtray"]:
        place = "tray"
    elif after[:1] == ["digitalclock"]:
        place = "clock"
    elif not after:
        place = "end"
    else:
        place = "start" if all(x in ("kickoff", "kicker", "kickerdash") for x in k[:at]) else "tray"
    return {"place": place, "before": p["w"][at + 1]["id"] if at + 1 < len(p["w"]) else 0}


def places(p):
    """The places this panel has, in the words of ADD_JS, in the order they come."""
    t = [w["t"].replace("org.kde.plasma.", "") for w in p["w"]]
    mid = [x for x in (("clock", "digitalclock"), ("middle", "panelspacer"), ("tray", "systemtray")) if x[1] in t]
    return ["start"] + [x[0] for x in sorted(mid, key=lambda x: t.index(x[1]))] + ["end"]


def named(p):
    """Which of its places our copy is in, or "" (somewhere else, put there by hand)."""
    k = [w["t"].replace("org.kde.plasma.", "") for w in p["w"]]
    if ID not in k:
        return ""
    s = spot(p)["place"]
    at = k.index(ID)
    if s == "tray" and [x for x in k[at + 1:] if x != "marginsseparator"][:1] != ["systemtray"]:
        return ""
    return s


# A copy that is there already to another place in its panel. Like ADD_JS: before the part drawn smaller, never in it. What
# the place needs besides (a second spacer, a separator) is added and its id printed, to go when the copy moves on.
MOVE_JS = """
var p = panelById(%d), place = "%s", id = %d, was = %s, made = [];
var S = "org.kde.plasma.panelspacer", M = "org.kde.plasma.marginsseparator";
function row() { var v = p.widgets().map(function (w) { return w; }); v.sort(function (a, b) { return a.index - b.index; }); return v; }
if (p) {
    p.widgets().forEach(function (w) { if (was.indexOf(w.id) >= 0 && (w.type == S || w.type == M)) w.remove(); });
    var me = null, v = row().filter(function (w) { if (w.id == id) me = w; return w.id != id; });
    var t = v.map(function (w) { return w.type; }), at = v.length, sp = [];
    t.forEach(function (x, i) { if (x == S) sp.push(i); });
    if (place == "start") at = ["org.kde.plasma.kickoff", "org.kde.plasma.kicker", "org.kde.plasma.kickerdash"].indexOf(t[0]) >= 0 ? 1 : 0;
    if (place == "tray") at = t.indexOf("org.kde.plasma.systemtray");
    if (place == "clock") at = t.indexOf("org.kde.plasma.digitalclock");
    if (place == "middle") at = sp.length > 1 ? sp[1] : sp[0] + 1;
    var small = -1;
    for (var i = 0; i < at; i++) if (t[i] == M) small = small < 0 ? i : -1;
    if (me && at >= 0) {
        if (small >= 0 && place == "end") { var m = p.addWidget(M); made.push(m.id); v.push(m); at = v.length; }
        else if (small >= 0) at = small;
        if (place == "middle" && sp.length == 1) { var x = p.addWidget(S); made.push(x.id); v.splice(at, 0, x); }
        v.splice(at, 0, me);
        for (var i = 0; i < v.length; i++) if (v[i].index != i) v[i].index = i;
    }
}
print(JSON.stringify(made));
"""


def put(place, who):
    """who: an applet id, or 0 for every copy."""
    spots, leaving, extra = notes() + (extras(),)
    for p in read():
        for w in ours(p):
            if (who in (0, w)) and place in places(p) and named(p) != place:
                k = str(p["id"])
                extra[k] = json.loads(script(MOVE_JS % (p["id"], place, w, json.dumps(extra.get(k, [])))))
    panels = read()
    spots.update({str(p["id"]): spot(p) for p in panels if ours(p)})
    note(spots, leaving, extra)
    return panels


def needed(mode, panels, leaving=0):
    """The panels (ids) that must have a copy."""
    if mode == "all":
        return [p["id"] for p in panels]
    if mode in EDGES:
        return [p["id"] for p in panels if p["loc"] == mode]
    if mode.split("-")[0] == "smart":
        mine = lambda p: [w for w in ours(p) if w != leaving]
        first = min((p for p in panels if mine(p)), key=lambda p: min(mine(p)), default=None)
        screens = {p["screen"] for p in panels if mine(p)}
        if not screens or (mode == "smart" and len(screens) == 1):
            screens = {p["screen"] for p in panels}
        out = []
        for s in sorted(screens):
            here = [p for p in panels if p["screen"] == s]
            out.append(min(here, key=lambda p: (bool(mode[6:]) and p["loc"] != mode[6:], not mine(p), not first or p["loc"] != first["loc"], min(mine(p), default=0), p["id"]))["id"])
        return out
    return []


def classify(panels, leaving=0):
    """What the copies amount to: "all", an edge (each of its panels has one, no other does), "" (just one) or "manual"."""
    n = {p["id"]: len([w for w in ours(p) if w != leaving]) for p in panels}
    have = {i for i in n if n[i]}
    if len(panels) < 2 or not have:
        return "manual" if any(v > 1 for v in n.values()) else ""
    if any(v > 1 for v in n.values()):
        return "manual"
    if len(have) == len(panels):
        return "all"
    for e in EDGES:
        if have == {p["id"] for p in panels if p["loc"] == e}:
            return e
    return "" if len(have) == 1 else "manual"


def fits(mode, panels, leaving=0):
    """The choice for the copies as they are now. Smart stays while no screen has more than one."""
    if mode.split("-")[0] == "smart":
        per = {}
        for p in panels:
            per.setdefault(p["screen"], []).extend([p["loc"]] * len([w for w in ours(p) if w != leaving]))
        if all(len(v) < 2 for v in per.values()):
            e = mode[6:]
            off = any(v and v[0] != e and any(p["loc"] == e and p["screen"] == s for p in panels) for s, v in per.items())
            return "smart" if e and off else mode
    return classify(panels, leaving)


def plan(mode, panels, keep=0, leaving=0):
    """(panels to add a copy to, copies to take out, whether KEEP is one of those)"""
    want = needed(mode, panels, leaving)
    if not want:                     # no such panel: nothing changes
        return [], [], False
    add = [p["id"] for p in panels if p["id"] in want and not ours(p)]
    drop = [w for p in panels if p["id"] not in want for w in ours(p)]
    return add, [w for w in drop if w != keep], keep in drop


def place_for(p, panels, spots):
    """Where a new copy goes in this panel: where one was, else as in a panel at the same edge, else as the first one."""
    if str(p["id"]) in spots:
        return spots[str(p["id"])]
    like = [spots[str(q["id"])]["place"] for q in panels if q["loc"] == p["loc"] and str(q["id"]) in spots]
    return {"place": like[0] if like else place_of(panels), "before": 0}


BACK_JS = """
var p = panelById(%d), o = null, b = null;
if (p) p.widgets().forEach(function (w) { if (w.type == "%s") o = w; if (w.id == %d) b = w; });
if (o && b) o.index = o.index < b.index ? b.index - 1 : b.index;
"""


def remove(ids):
    import urllib.request
    for w in ids:
        script("panels().forEach(function (p) { p.widgets().forEach(function (w) { if (w.id == %d && w.type == '%s') w.remove(); }); });" % (w, ID))
        try:                                 # then the helper forgets it at once, not when its last question runs out
            urllib.request.urlopen("http://127.0.0.1:47239/gone?id=%08d" % w, timeout=3).close()
        except OSError:
            pass


def notes():
    """(spots, leaving) from panels.json"""
    try:
        with open(SPOTS) as f:
            d = json.load(f)
        return ({k: v for k, v in d["spots"].items() if isinstance(v["before"], int) and v["place"] in PLACES},
                int(d.get("leaving", 0)))
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        return {}, 0


def extras():
    """What put() added to a panel besides the copy: {panel: [ids]}"""
    try:
        with open(SPOTS) as f:
            return {k: [int(i) for i in v] for k, v in json.load(f)["extra"].items()}
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        return {}


def note(spots, leaving, extra=None):
    d = {"spots": spots, "leaving": leaving, "extra": extras() if extra is None else extra}
    with open(SPOTS + ".tmp", "w") as f:
        json.dump(d, f)
    os.replace(SPOTS + ".tmp", SPOTS)


def bare():
    """What a place needed goes from the panels that have no copy any more."""
    extra = extras()
    gone = {str(p["id"]): extra.pop(str(p["id"])) for p in read() if not ours(p) and extra.get(str(p["id"]))}
    for k, ids in gone.items():
        script("""var p = panelById(%s), g = %s; if (p) p.widgets().forEach(function (w) {
            if (g.indexOf(w.id) >= 0 && (w.type == "org.kde.plasma.panelspacer" || w.type == "org.kde.plasma.marginsseparator")) w.remove(); });""" % (k, json.dumps(ids)))
    if gone:
        spots, leaving = notes()
        note(spots, leaving, extra)


def tidy():
    spots, go = notes()
    if go:
        have = [w for p in read() for w in ours(p)]
        if go in have and len(have) > 1:         # never the only one
            remove([go])
        note(spots, 0)
        bare()


def settle():
    import laptop
    mode, (_, go), panels = laptop.prefs()["panels"], notes(), read()
    new = fits(mode, panels, go)
    same = new == mode or {new, mode} == {"", "manual"}
    return dict(say(panels), **({} if same else {"mode": new}))


def apply(mode, keep=0):
    """(the panels afterwards, whether KEEP is still to go)"""
    spots, leaving = notes()
    extra = extras()
    panels = read()
    spots.update({str(p["id"]): spot(p) for p in panels if ours(p)})
    add, drop, kept = plan(mode, panels, keep, leaving)
    note(spots, keep if kept else 0)
    for p in panels:
        if p["id"] in add:
            s, had = place_for(p, panels, spots), {w["id"] for w in p["w"]}
            script(ADD_JS % (p["id"], s["place"], ID))
            if s["before"]:
                script(BACK_JS % (p["id"], ID, s["before"]))
            for q in read():                 # a spacer or separator the place needed goes with the copy
                if q["id"] == p["id"]:
                    extra[str(p["id"])] = [w["id"] for w in q["w"] if w["id"] not in had and w["t"] != ID]
    if add:
        note(spots, keep if kept else 0, extra)
    if drop:
        if add:
            time.sleep(2.2)          # the new ones are on show and the old ones have folded away (main.qml, shown)
            panels = read()
            if plan(mode, panels, keep, leaving)[0]:
                raise RuntimeError("a copy couldn't be added: nothing taken out")
        else:
            time.sleep(0.9)
        remove(drop)
    bare()
    return read(), kept


def say(panels):
    return {"edges": [e for e in EDGES if any(p["loc"] == e for p in panels)], "n": len(panels),
            "screens": len({p["screen"] for p in panels}), "now": classify(panels, notes()[1]),
            "spots": {str(w): {"places": places(p), "now": named(p)} for p in panels for w in ours(p)}}


if __name__ == "__main__":
    a = sys.argv[1:]
    try:
        if a[:1] != ["list"]:                # one change at a time
            import fcntl
            sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
            os.makedirs(os.path.dirname(SPOTS), exist_ok=True)
            turn = open(os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "gpu-orbit-panels.lock"), "w")
            fcntl.flock(turn, fcntl.LOCK_EX)
        if a[:1] == ["apply"] and len(a) > 1 and a[1] in EDGES + ("smart", "all", "manual") + tuple("smart-" + e for e in EDGES):
            after, kept = apply(a[1], int(a[2]) if a[2:] and a[2].isdigit() else 0)
            print(json.dumps(dict(say(after), kept=kept)))
        elif a[:1] == ["place"] and len(a) == 3 and a[1] in PLACES and (a[2] == "all" or a[2].isdigit()):
            print(json.dumps(say(put(a[1], 0 if a[2] == "all" else int(a[2])))))
        else:
            if a[:1] == ["tidy"]:
                tidy()
            print(json.dumps(settle() if a[:1] == ["settle"] else say(read())))
    except Exception as e:
        print(json.dumps({"error": str(e)[:300]}))

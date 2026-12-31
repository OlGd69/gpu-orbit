#!/usr/bin/env python3
"""scripts.py and scripts_root.py with real scripts, in a temporary home. The root part runs its runner as this user, on copies in
that home; what needs a password (pkexec, the unit, the polkit rule) is not tested here."""
import base64, os, subprocess, sys, tempfile, time
H = tempfile.mkdtemp()
os.environ["HOME"] = H
os.environ["GPU_ORBIT_SIMULATE"] = ""
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../reference/gpu-orbit/contents/code"))
import scripts, scripts_root as R
bad = 0


def ok(what, v):
    global bad
    print("ok  " if v else "BAD ", what)
    bad += not v


def f(name, text, mode=0o644):
    p = os.path.join(H, name)
    with open(p, "wb") as g:
        g.write(text if isinstance(text, bytes) else text.encode())
    os.chmod(p, mode)
    return p


def until(s, bid, *phases, secs=8):
    t = time.time()
    while time.time() - t < secs:
        if s.phase.get(bid, "") in phases:
            return True
        time.sleep(0.03)
    return False


seen = []
s = scripts.Scripts(seen.append)


def add(path, **k):
    a = s.ask({"do": "pick", "file": path, "admin": k.get("admin", False)})
    return a if a.get("error") else s.ask(dict({"do": "save", "icon": "terminal", "color": "", "name": ""}, **k))


# files
ok("missing file", s.ask({"do": "pick", "file": H + "/no"})["error"] == "File not found")
ok("no script", s.ask({"do": "pick", "file": f("a.txt", "hello\n")})["error"] == "Not a script")
ok("binary with .sh", s.ask({"do": "pick", "file": f("b.sh", b"\x00\x01\x02")})["error"] == "Not a script")
ok("too big", s.ask({"do": "pick", "file": f("big.sh", "#" * 70000)})["error"] == "That file is too big")
ok("hidden characters are spelled out", "[U+202E]" in s.ask({"do": "pick", "file": f("rlo.sh", "echo \u202eevil\n")})["text"])
ok("a file:// name with a space", s.ask({"do": "pick", "file": "file://" + f("my tool.sh", "true\n").replace(" ", "%20")})["file"] == "my tool.sh")
ok("a program can't be admin", s.ask({"do": "pick", "file": "/usr/bin/true", "admin": True})["error"] == "Not a script")
# running
w = f("work.sh", "echo \"in $PWD\"; read x; echo \"stdin: [$x]\"; echo oops >&2\n")
a = add(w)["id"]
ok("name from the file", s.find(a)["name"] == "work")
s.ask({"do": "run", "id": a})
ok("runs", until(s, a, "done"))
o = open(s.output(s.find(a))).read()
ok("its folder, no input, both outputs, exit code", f"in {H}" in o and "stdin: []" in o and "oops" in o and "(exit code 0)" in o)
f("work.sh", "exit 3\n")
until(s, a, "", secs=3)
s.ask({"do": "run", "id": a})
ok("an edit counts at once; a failure shows", until(s, a, "failed") and "(exit code 3)" in open(s.output(s.find(a))).read())
p = add(f("t.py", "import sys; print(sys.argv[0]); sys.exit(0)\n"), name="Py")["id"]
s.ask({"do": "run", "id": p})
ok("python", until(s, p, "done"))
x = add(f("x.sh", "#!/usr/bin/env -S python3 -B\nprint('py by its first line')\n", 0o755))["id"]
s.ask({"do": "run", "id": x})
ok("first line decides", until(s, x, "done") and "py by" in open(s.output(s.find(x))).read())
l = add(f("long.sh", "sleep 60 & echo $! > child; wait\n"))["id"]
s.ask({"do": "run", "id": l})
until(s, l, "run")
time.sleep(0.4)
ok("runs only once at a time", s.ask({"do": "run", "id": l}).get("error") == "running")
ok("a running one isn't removed", s.ask({"do": "remove", "id": l}).get("error") == "running")
child = int(open(H + "/child").read())
s.ask({"do": "stop", "id": l})
ok("stops", until(s, l, "failed"))
time.sleep(0.1)
ok("with what it started", not os.path.exists(f"/proc/{child}") or open(f"/proc/{child}/stat").read().split()[2] == "Z")
g = add(f("bg.sh", "sleep 30 & echo $! > bgpid; echo left\n"))["id"]
t = time.time()
s.ask({"do": "run", "id": g})
ok("done when the script is, not what it started", until(s, g, "done") and time.time() - t < 3)
os.kill(int(open(H + "/bgpid").read()), 15)
os.unlink(w)
s.ask({"do": "run", "id": a})
ok("file gone", until(s, a, "gone"))
# keeping
ok("at most 8", [add(f(f"n{i}.sh", "true\n")).get("id") is not None for i in range(4)] == [True, True, True, False])
ok("kept over a restart", [b["id"] for b in scripts.Scripts(lambda v: 0).items] == [b["id"] for b in s.items])
ok("removed", s.ask({"do": "remove", "id": p}).get("ok") and not s.find(p))
ok("bad colour or icon refused", add(w.replace("work", "n1"), color="red").get("error") and add(w.replace("work", "n1"), icon="../x").get("error"))
ok("changing one keeps its place", (lambda i: (add(H + "/n1.sh", id=x, name="New"), s.items[i]["name"] == "New")[1])([b["id"] for b in s.items].index(x)))
# pictures
svg = '<svg xmlns="http://www.w3.org/2000/svg" width="40" height="20"><rect width="40" height="9" fill="%s"/>%s</svg>'
one = s.ask({"do": "icon", "file": f("one.svg", svg % ("#123456", ""))})
two = s.ask({"do": "icon", "file": f("two.svg", svg % ("#ff0000", '<rect y="11" width="40" height="9" fill="#00ff00"/>'))})
if one.get("error"):
    print("--   no SVG reader here")
else:
    ok("one colour takes the tile's", len(set(s.icons[one["icon"]].values())) == 3)
    ok("several keep theirs", len(set(s.icons[two["icon"]].values())) == 1)
    ok("the same picture once", s.ask({"do": "icon", "file": H + "/one.svg"})["icon"] == one["icon"])
    add(H + "/n1.sh", id=x, icon=one["icon"])
    ok("one in use stays", s.ask({"do": "unicon", "id": one["icon"]}).get("error") == "in use" and s.ask({"do": "unicon", "id": two["icon"]}).get("ok"))
ok("no picture", s.ask({"do": "icon", "file": f("no.png", "x")}).get("error"))
# the runner, as this user, on copies in the temporary home
me = scripts.user()
run = R.FILES[R.RUNNER][1].replace("/usr/local/lib/gpu-orbit", H + "/lib").replace("/run/gpu-orbit-scripts", H + "/out").replace("cd /root || cd /", "cd /")
rp = f("run-script", run, 0o755)
os.makedirs(f"{H}/lib/scripts/{me}")
os.makedirs(H + "/out", 0o755)
f(f"lib/scripts/{me}/0123abcd.sh", "echo $SUDO_USER $HOME; exit 4\n", 0o755)
f(f"lib/scripts/{me}/0123abce.py", "print('py')\n", 0o755)
r = lambda *a: subprocess.run(["sh", rp, *a], capture_output=True).returncode
ok("runner: exit code and output", r(me + "-0123abcd") == 4 and open(f"{H}/out/{me}-0123abcd.txt").read() == f"{me} /root\n\n(exit code 4)\n")
ok("runner: python", r(me + "-0123abce") == 0 and "py" in open(f"{H}/out/{me}-0123abce.txt").read())
ok("runner: nothing else", r(me + "-0123abcf") == 127 and r("../" + me + "-0123abcd") == 127 and r(me + "-../x") == 127 and r("") == 127 and r("a") == 127)
ok("runner: drops", r("--drop", me + "-0123abcd") == 0 and not os.path.exists(f"{H}/lib/scripts/{me}/0123abcd.sh"))
ok("root part refuses odd names", R.keep("xx", "sh") == 2 and R.keep("0123abcd", "exe") == 2)
# the polkit rule, by its own logic
js = R.FILES[R.RULE][1] + '''
var s = {user: "ann", local: true, active: true}, o = {user: "ann", local: false, active: true};
function t(u, v, x, id) { return RULE({id: id || "org.freedesktop.systemd1.manage-units", lookup: function (k) { return k == "unit" ? u : v; }}, x || s) === "yes"; }
var U = "gpu-orbit-script@ann-0123abcd.service", D = "gpu-orbit-script-drop@ann-0123abcd.service";
var want = [[t(U, "start"), 1], [t(U, "stop"), 1], [t(D, "start"), 1], [t(U, "restart"), 0], [t(U, "start", o), 0], [t("gpu-orbit-script@bob-0123abcd.service", "start"), 0],
  [t("gpu-orbit-script@ann-0123abcd.service.d", "start"), 0], [t("gpu-orbit-script@ann-x-0123abcd.service", "start"), 0], [t("sshd.service", "start"), 0], [t(U, "start", s, "org.freedesktop.systemd1.manage-unit-files"), 0]];
console.log(want.every(function (w) { return w[0] == !!w[1]; }));'''
js = js.replace("console.log(", "(")
try:
    from PySide6.QtCore import QCoreApplication
    from PySide6.QtQml import QJSEngine
    app = QCoreApplication([])
    v = QJSEngine().evaluate('var RULE, polkit = {Result: {YES: "yes"}, addRule: function (f) { RULE = f; }};\n' + js)
    ok("polkit rule: your own start, stop and drop, nothing else" + (" " + v.toString() if v.isError() else ""), v.isBool() and v.toBool())
except ImportError:
    print("--   no PySide6 here: polkit rule not tried")
subprocess.run(["rm", "-rf", H])
print("ALL GOOD" if not bad else f"{bad} BAD")
sys.exit(bad)

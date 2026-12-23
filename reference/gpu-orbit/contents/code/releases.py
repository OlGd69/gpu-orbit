#!/usr/bin/env python3
"""GPU Orbit (Linux): new versions from GitHub releases (port of the Windows helper's Releases.cs).

Only for the packaged builds (channel "" or "beta" in metadata.json; the dev build, a clone of the repository, takes
its builds from there: updates.py widget). Once a day the helper asks GitHub for the latest release (a beta build for
pre-releases too); the menu offers it when it is newer than what is here and "Orbit updates" is on. Nothing is downloaded
before the click. The package has to match the SHA-256 GitHub gives for it, then the system's own package manager
installs it, which asks for your password (polkit), as every system update does.

  releases.py check     ask GitHub now; prints the newest release this system can take, or {}
  releases.py update    download, check and install the offered one (the menu's click, through systemd-run --user)
"""
import hashlib, json, os, re, shutil, subprocess, sys, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
REPO = "OlGd69/gpu-orbit"
CACHE = os.path.expanduser("~/.cache/gpu-orbit")
LAST = os.path.join(CACHE, "release.json")
RESULT = os.path.join(CACHE, "release-update.json")
FOLDER = os.path.join(CACHE, "release")
TOO_BIG = 50_000_000
DAY = 24 * 3600


def load(path, default):
    try:
        with open(path) as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def save(path, obj):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "w") as f:
        json.dump(obj, f)
    os.replace(path + ".tmp", path)


def here():
    """(version, build, channel) of this copy."""
    try:
        with open(os.path.join(HERE, "..", "..", "metadata.json")) as f:
            j = json.load(f)
        return j["KPlugin"]["Version"], int(j.get("X-GPU-Orbit-Build", "0") or 0), j.get("X-GPU-Orbit-Channel", "dev")
    except (OSError, ValueError, KeyError):
        return "", 0, "dev"


def key(version, build):
    return tuple(int(x) for x in re.findall(r"\d+", version)) + (build,)


def name(version, build):
    return f"{version} build {build}" if build else version


def manager():
    """The package type this system installs, and how: (asset suffix, install command)."""
    if os.path.exists("/run/ostree-booted"):
        return "", []        # Fedora Atomic (Bazzite, Kinoite): layered with rpm-ostree and a reboot, not here
    if shutil.which("dnf5") or shutil.which("dnf"):
        return ".noarch.rpm", [shutil.which("dnf5") or shutil.which("dnf"), "install", "-y"]
    if shutil.which("zypper"):
        return ".noarch.rpm", ["zypper", "--non-interactive", "install", "--allow-unsigned-rpm"]
    if shutil.which("apt-get"):
        return "_all.deb", ["apt-get", "install", "-y"]
    if shutil.which("pacman"):
        return "-any.pkg.tar.zst", ["pacman", "-U", "--noconfirm"]
    return "", []


def asked_github():
    # the list, not GitHub's "latest": the Windows setup is a release in the same place, and the latest may be that one
    url = f"https://api.github.com/repos/{REPO}/releases?per_page=30"
    q = urllib.request.Request(url, headers={"Accept": "application/vnd.github+json", "User-Agent": "gpu-orbit"})
    try:
        with urllib.request.urlopen(q, timeout=30) as a:
            j = json.load(a)
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return []                         # no release yet
        raise
    return j if isinstance(j, list) else [j]


def check():
    """The newest release with a package for this system: {"version", "build", "url", "sha", "size"} or {}. Saved for a day."""
    _, _, ch = here()
    suffix, _ = manager()
    best = {}
    for r in asked_github():
        if r.get("draft") or (r.get("prerelease") and ch != "beta"):
            continue
        for a in r.get("assets", []):
            m = re.fullmatch(r"gpu-orbit[-_](\d+(?:\.\d+)*)[-_](\d+)\S*" + re.escape(suffix), a.get("name", "")) if suffix else None
            if not m:
                continue
            digest = a.get("digest") or ""
            cand = {"version": m.group(1), "build": int(m.group(2)), "url": a.get("browser_download_url", ""),
                    "sha": digest[7:] if digest.startswith("sha256:") else "", "size": a.get("size", 0), "asset": a["name"]}
            if not best or key(cand["version"], cand["build"]) > key(best["version"], best["build"]):
                best = cand
    save(LAST, {"t": time.time(), "newest": best})
    return best


def newest():
    return load(LAST, {}).get("newest") or {}


def due():
    return time.time() - load(LAST, {}).get("t", 0) > DAY


def offer(on):
    """For the menu: {"have", "new" (or ""), "result", "release": True}."""
    v, b, _ = here()
    n = newest()
    newer = bool(n) and key(n["version"], n["build"]) > key(v, b)
    return {"have": name(v, b), "new": name(n["version"], n["build"]) if (on and newer) else "",
            "result": load(RESULT, None), "release": True}


def update():
    v, b, _ = here()
    n = newest()
    res = {"t": time.time(), "from": name(v, b), "to": name(n["version"], n["build"]) if n else ""}

    def done(result, why=""):
        res.update(result=result, why=why, t=time.time())
        save(RESULT, res)
        subprocess.run(["logger", "-t", "gpu-orbit", f"Orbit update {res['from']} -> {res['to']}: {result} {why}"])
        print(json.dumps(res))
    if not n or key(n["version"], n["build"]) <= key(v, b):
        return done("failed", "nothing newer to install")
    if not n["sha"]:
        return done("failed", "GitHub gave no SHA-256 for it")
    if not n["url"].startswith("https://github.com/") or n["size"] > TOO_BIG:
        return done("failed", "not a package this can take")
    _, install = manager()
    if not install:
        return done("failed", "no package manager it knows")
    save(RESULT, dict(res, result="downloading"))
    os.makedirs(FOLDER, exist_ok=True)
    path = os.path.join(FOLDER, os.path.basename(n["asset"]))
    h = hashlib.sha256()
    try:
        q = urllib.request.Request(n["url"], headers={"User-Agent": "gpu-orbit"})
        with urllib.request.urlopen(q, timeout=300) as a, open(path, "wb") as f:
            got = 0
            while chunk := a.read(65536):
                got += len(chunk)
                if got > TOO_BIG:
                    return done("failed", "it is bigger than GitHub said")
                h.update(chunk)
                f.write(chunk)
    except OSError as e:
        return done("failed", "download: " + str(e))
    if h.hexdigest() != n["sha"].lower():
        os.remove(path)
        return done("failed", "it doesn't match GitHub's SHA-256")
    save(RESULT, dict(res, result="installing"))
    r = subprocess.run(["pkexec"] + install + [path], capture_output=True, text=True)
    if r.returncode != 0:
        return done("failed" if r.returncode not in (126, 127) else "cancelled", (r.stderr or r.stdout).strip().splitlines()[-1:][0] if (r.stderr or r.stdout).strip() else "")
    # the widget's files changed under Plasma: start it again, and the helper with its new code
    subprocess.run(["systemctl", "--user", "restart", "gpu-orbit-helper.service"], timeout=60)
    subprocess.run(["systemctl", "--user", "restart", "plasma-plasmashell"], timeout=60)
    done("ok")


if __name__ == "__main__":
    what = sys.argv[1] if len(sys.argv) > 1 else ""
    if what == "check":
        print(json.dumps(check()))
    elif what == "update":
        update()
    else:
        print(__doc__)

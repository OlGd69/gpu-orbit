#!/usr/bin/python3 -I
"""GPU Orbit: the files Linux and Windows share on the EFI partition. ROOT, and nothing else runs as root for it.

The EFI partition is the one place both systems can write and that is never encrypted, so drive C can be and Linux never
has to mount it. Two files, each written by one system only: EFI/Orbit/windows.json (Windows', read here) and
EFI/Orbit/linux.json (ours). The Windows half is helper/src/Esp.cs and Share.cs in the repo; this file does the same.

File format: 65536 bytes, two halves of 32768. Each half: "orbit 1 <number> <bytes> <SHA-256 of the JSON, hex>\\n", the
JSON (UTF-8), then "\\n" up to its end. Of the halves whose length and hash are right, the higher number counts.
A write goes over the half that doesn't count, with number + 1, in place (never truncate, rename or recreate), then is read
back. So a write cut short at any point leaves the one from before. Reads go past the page cache (O_DIRECT), since Windows
may have written since.

Windows keeps this partition open through hibernation and Fast Startup and may hold an older idea of its file table. Only
making the folder and the two files changes that table, so that happens once, at full size, and only when no Windows
partition is hibernated (ntfs-3g.probe says so); where that can't be read (BitLocker) only when the request says the user
confirmed Windows was shut down properly.

How it runs: systemd socket activation (gpu-orbit-esp.socket, Accept=yes), one connection per request, stdin/stdout are
the socket. A request is one JSON line:
    {"linux": {...}}            write ours (only the fields below, checked like Windows' Share.Clean), and answer
    {}                          only answer
    {"linux": {...}, "confirmed": true}   also allowed to make the files where hibernation can't be checked
The answer is one JSON line: {"error": "", "windows": {...} | null, "linux": {...} | null, "esp": "/boot/efi"}.
Only root and members of wheel / sudo / admin may ask (SO_PEERCRED).

  gpu-orbit-esp.py test       the format against a folder in /tmp, as any user (the spec's check line, cut-short writes)
"""
import grp, hashlib, json, mmap, os, pwd, re, socket, struct, subprocess, sys
from datetime import date

HALF, SIZE = 32768, 65536
FOLDER = "EFI/Orbit"
GROUPS = ("wheel", "sudo", "admin")


# ---------------------------------------------------------------- the file format
def blank(n):
    return b"\n" * n


def newest(b):
    """(json text, number, half) of the newest whole half; ("", 0, -1) when none is whole."""
    best, number, half = "", 0, -1
    for i in range(2):
        at = i * HALF
        if len(b) < at + HALF:
            break
        end = b.find(b"\n", at, at + 120)
        if end < 0:
            continue
        w = b[at:end].decode("ascii", "replace").split(" ")
        if len(w) != 5 or w[0] != "orbit" or w[1] != "1" or not w[2].isdigit() or not w[3].isdigit():
            continue
        n, ln = int(w[2]), int(w[3])
        if ln > at + HALF - end - 1 or (half >= 0 and n <= number):
            continue
        data = b[end + 1:end + 1 + ln]
        if hashlib.sha256(data).hexdigest() != w[4].lower():
            continue
        try:
            best, number, half = data.decode("utf-8"), n, i
        except UnicodeDecodeError:
            continue
    return best, number, half


def half_bytes(text, number):
    data = text.encode("utf-8")
    if len(data) > HALF - 128:
        raise OSError(f"too much to share ({len(data)} bytes)")
    head = f"orbit 1 {number} {len(data)} {hashlib.sha256(data).hexdigest()}\n".encode("ascii")
    return (head + data).ljust(HALF, b"\n")


def read_file(path):
    """The whole file, past the page cache. b"" when it isn't there."""
    try:
        fd = os.open(path, os.O_RDONLY | getattr(os, "O_DIRECT", 0))
    except FileNotFoundError:
        return b""
    except OSError:                                    # a filesystem without O_DIRECT: drop the cache, then read
        fd = os.open(path, os.O_RDONLY)
        os.posix_fadvise(fd, 0, 0, os.POSIX_FADV_DONTNEED)
    try:
        buf = mmap.mmap(-1, SIZE)                      # page aligned, as O_DIRECT needs
        n = os.preadv(fd, [buf], 0)
        return bytes(buf[:n])
    finally:
        os.close(fd)


def put(path, b, at):
    fd = os.open(path, os.O_WRONLY)                    # no O_TRUNC, no O_CREAT: in place
    try:
        if os.pwrite(fd, b, at) != len(b):
            raise OSError(f"short write to {os.path.basename(path)}")
        os.fsync(fd)
    finally:
        os.close(fd)


def make(dirpath):
    """The folder and both files, full of line ends. The only write that changes the partition's file table."""
    os.makedirs(dirpath, exist_ok=True)
    for who in ("linux", "windows"):
        f = os.path.join(dirpath, who + ".json")
        if os.path.exists(f):
            continue
        fd = os.open(f, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        try:
            os.write(fd, blank(SIZE))
            os.fsync(fd)
        finally:
            os.close(fd)
    fd = os.open(dirpath, os.O_RDONLY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def write(dirpath, text):
    f = os.path.join(dirpath, "linux.json")
    now = read_file(f)
    if len(now) < SIZE:                                # cut short while being made
        put(f, blank(SIZE), 0)
        now = blank(SIZE)
    _, n, at = newest(now)
    put(f, half_bytes(text, n + 1), HALF if at == 0 else 0)
    back, m, _ = newest(read_file(f))
    if back != text or m != n + 1:
        raise OSError("what was written to the EFI partition doesn't read back")


# ---------------------------------------------------------------- what may be shared (Windows: Share.Clean)
def clean(j):
    if not isinstance(j, dict):
        return None
    o = {}
    os_name = j.get("os")
    if isinstance(os_name, str) and re.fullmatch(r"[A-Za-z0-9 .+-]{1,40}", os_name):
        o["os"] = os_name
    if j.get("state") in ("started", "installed"):
        o["state"] = j["state"]
    o["wants"] = j.get("wants") is True
    orbit = j.get("orbit")
    if isinstance(orbit, str) and re.fullmatch(r"\d{1,4}(\.\d{1,4}){1,3}", orbit):
        o["orbit"] = orbit

    def num(v):
        return float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else None
    lim, rev = num(j.get("limit")), num(j.get("rev"))
    if lim is not None and 40 <= lim <= 100 and rev is not None and 0 <= rev < 1e9:
        o["limit"], o["rev"] = int(lim), int(rev)
    gpu, gpu_rev = j.get("gpu"), num(j.get("gpuRev"))
    if gpu in ("eco", "hybrid") and gpu_rev is not None and 1 <= gpu_rev < 1e9:
        o["gpu"], o["gpuRev"] = gpu, int(gpu_rev)
    days, design = {}, 0
    h = j.get("history")
    if isinstance(h, dict):
        for k, v in h.items():
            mwh = num(v)
            if mwh is None or not 1000 <= mwh <= 200000:
                continue
            if k == "design":
                design = int(mwh)
            elif isinstance(k, str) and re.fullmatch(r"\d{4}-\d{2}-\d{2}", k):
                try:
                    date.fromisoformat(k)
                except ValueError:
                    continue
                days[k] = int(round(mwh))
    hist = {k: days[k] for k in sorted(days)[-730:]}       # two years: 16 KB
    if design > 0:
        hist["design"] = design
    o["history"] = hist
    charge = {}
    c = j.get("charge") if isinstance(j.get("charge"), dict) else {}
    for src in ("adapter", "usbc"):
        to, frm = {}, c.get(src) if isinstance(c.get(src), dict) else {}
        for pct in range(101):
            a = frm.get(str(pct))
            if isinstance(a, list) and len(a) == 2:
                w, n = num(a[0]), num(a[1])
                if w is not None and 0.3 <= w <= 250 and n is not None and n >= 1:
                    to[str(pct)] = [round(w, 2), int(min(n, 9999))]
        charge[src] = to
    o["charge"] = charge
    return o


def parse(text):
    if not text:
        return None
    try:
        return clean(json.loads(text))
    except ValueError:
        return None


def compact(o):
    return json.dumps(o, separators=(",", ":"), ensure_ascii=False)


# ---------------------------------------------------------------- where, and whether it's safe to make the files
def find_esp():
    """The mounted EFI partition Windows starts from (it has EFI/Microsoft/Boot); None when there is none mounted."""
    seen = []
    try:
        with open("/proc/self/mounts") as f:
            for line in f:
                dev, mnt, fs = line.split()[:3]
                if fs == "vfat":
                    seen.append(mnt.replace("\\040", " "))
    except OSError:
        pass
    for mnt in sorted(seen, key=lambda m: (m not in ("/boot/efi", "/efi", "/boot"), m)):
        if os.path.isdir(os.path.join(mnt, "EFI", "Microsoft", "Boot")):
            return mnt
    return None


def windows_resting(confirmed):
    """(ok, why): no Windows partition is hibernated (or the user says Windows was shut down properly)."""
    try:
        out = subprocess.run(["lsblk", "-rpno", "NAME,FSTYPE"], capture_output=True, text=True, timeout=10).stdout
    except (OSError, subprocess.SubprocessError):
        return confirmed, "can't list the disks"
    mounted_rw = set()
    with open("/proc/self/mounts") as f:
        for line in f:
            dev, mnt, fs, opts = line.split()[:4]
            if fs in ("fuseblk", "ntfs3") and "rw" in opts.split(","):
                mounted_rw.add(os.path.realpath(dev))
    unknown = False
    for line in out.splitlines():
        p = line.split(" ")
        if len(p) < 2:
            continue
        dev, fs = p[0], p[1]
        if fs == "BitLocker":
            unknown = True
        elif fs == "ntfs":
            if os.path.realpath(dev) in mounted_rw:     # ntfs-3g / ntfs3 mount a hibernated volume read-only only
                continue
            r = subprocess.run(["ntfs-3g.probe", "--readwrite", dev], capture_output=True, text=True, timeout=20)
            if r.returncode == 14:
                return False, f"Windows is hibernated or wasn't shut down fully ({dev})"
            if r.returncode == 16:                      # mounted read-only somewhere: assume the worst
                return False, f"{dev} is mounted read-only, maybe because Windows is hibernated"
    if unknown and not confirmed:
        return False, "Windows' drive is encrypted, so whether it is hibernated can't be read"
    return True, ""


# ---------------------------------------------------------------- one request
def allowed(uid):
    if uid == 0:
        return True
    try:
        name = pwd.getpwuid(uid).pw_name
        gid = pwd.getpwuid(uid).pw_gid
    except KeyError:
        return False
    for g in GROUPS:
        try:
            e = grp.getgrnam(g)
        except KeyError:
            continue
        if name in e.gr_mem or e.gr_gid == gid:
            return True
    return False


def serve():
    s = socket.socket(fileno=os.dup(0))
    pid, uid, gid = struct.unpack("3i", s.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))
    out = {"error": "", "windows": None, "linux": None, "esp": "", "knows": "gpu"}     # knows: what clean() passes beyond the first version

    def answer():
        s.sendall((compact(out) + "\n").encode())
    if not allowed(uid):
        out["error"] = "not allowed"
        return answer()
    s.settimeout(10)
    raw = b""
    while b"\n" not in raw and len(raw) < 128 * 1024:
        chunk = s.recv(65536)
        if not chunk:
            break
        raw += chunk
    try:
        req = json.loads(raw.decode("utf-8") or "{}")
        if not isinstance(req, dict):
            raise ValueError
    except ValueError:
        out["error"] = "not a request"
        return answer()
    esp = find_esp()
    if not esp:
        out["error"] = "no EFI partition with Windows on it is mounted"
        return answer()
    out["esp"] = esp
    d = os.path.join(esp, FOLDER)
    try:
        out["windows"] = parse(newest(read_file(os.path.join(d, "windows.json")))[0])
        before = parse(newest(read_file(os.path.join(d, "linux.json")))[0])
        out["linux"] = before
        if "linux" in req:
            ours = clean(req["linux"])
            if ours is None:
                out["error"] = "nothing to write"
            elif ours != before:
                if not (os.path.exists(os.path.join(d, "linux.json")) and os.path.exists(os.path.join(d, "windows.json"))):
                    ok, why = windows_resting(req.get("confirmed") is True)
                    if not ok:
                        out["error"] = "can't make Orbit's files yet: " + why
                        return answer()
                    make(d)
                    log(f"made {d} for uid {uid}")
                write(d, compact(ours))
                out["linux"] = ours
                log(f"linux.json written for uid {uid}: limit {ours.get('limit')} (rev {ours.get('rev')}), "
                    f"{ours.get('state', '-')}, {len(ours['history'])} history entries")
    except OSError as e:
        out["error"] = str(e)
        log("error:", e)
    answer()


def log(*a):
    print("gpu-orbit-esp:", *a, file=sys.stderr, flush=True)


# ---------------------------------------------------------------- test, on a folder
def test():
    import tempfile
    j = {"os": "Fedora", "state": "started", "wants": True, "orbit": "1.86"}
    text = json.dumps(j)
    line = half_bytes(text, 1).split(b"\n", 1)[0].decode()
    want = "orbit 1 1 68 f0906f222cdd9e9256308604d94e48c055f51f688f329ddff8b02e0c26af914a"
    assert line == want, line
    print("check line:", line == want)
    d = tempfile.mkdtemp(prefix="orbit-esp-", dir="/var/tmp")
    make(d)
    f = os.path.join(d, "linux.json")
    assert os.path.getsize(f) == SIZE and newest(read_file(f))[2] == -1
    write(d, text)
    assert newest(read_file(f))[:2] == (text, 1)
    # cut a write short at every 512 bytes: always the old one or the new one
    new = json.dumps(dict(j, state="installed", limit=80, rev=7))
    old_b = read_file(f)
    _, n, at = newest(old_b)
    nb = half_bytes(new, n + 1)
    target = HALF if at == 0 else 0
    results = set()
    for cut in range(0, HALF + 1, 512):
        b = bytearray(old_b)
        b[target:target + cut] = nb[:cut]
        got = newest(bytes(b))[0]
        assert got in (text, new), cut
        results.add("new" if got == new else "old")
    print("cut short at every 512 bytes:", sorted(results), "never nothing")
    write(d, new)
    write(d, compact(clean(json.loads(new))))
    print("third write:", newest(read_file(f))[1], "size", os.path.getsize(f))
    bad = {"os": "Fedora; rm -rf /", "limit": 101, "rev": -1, "history": {"x": 5, "2026-12-20": 61800}, "evil": 1}
    print("clean drops:", compact(clean(bad)))
    ok = clean({"gpu": "eco", "gpuRev": 3})
    assert (ok["gpu"], ok["gpuRev"]) == ("eco", 3)
    for no in ({"gpu": "eco"}, {"gpuRev": 3}, {"gpu": "ultimate", "gpuRev": 3}, {"gpu": "eco", "gpuRev": 0}, {"gpu": "eco", "gpuRev": 1e9},
               {"gpu": ["eco"], "gpuRev": 3}, {"gpu": "eco", "gpuRev": True}):
        assert "gpu" not in clean(no) and "gpuRev" not in clean(no), no
    print("gpu: both or neither, and only eco or hybrid")
    for who in ("linux", "windows"):
        os.remove(os.path.join(d, who + ".json"))
    os.rmdir(d)
    print("ok")


if __name__ == "__main__":
    if sys.argv[1:] == ["test"]:
        test()
    else:
        serve()

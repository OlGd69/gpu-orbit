using System.Diagnostics;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace GpuOrbit;

/// <summary>Software updates for the menu's Updates tile (port of Plasma's updates.py).
/// Apps come from winget's own list, never the Microsoft Store; system updates from what Windows Update last found.
/// Apps are installed one by one with winget, as the user: an installer that needs admin asks for itself. System
/// updates are only counted, as installing them needs admin: the tile opens Windows Update.</summary>
static class Updates
{
    public record App(string Id, string Name, string From, string To);

    public static Action<JsonObject> Send = _ => { };
    public static Action<JsonObject> EmitJob = _ => { };
    public static Func<string> CurrentMode = () => "hybrid";
    /// <summary>Runs winget: arguments, each output line, called twice a second meanwhile. Returns the exit code.</summary>
    public static Func<string[], Action<string>, Action, int> Winget = (args, line, tick) => RunWinget(UserWinget, args, line, tick);
    /// <summary>Asks for admin once, for these apps. Null: declined.</summary>
    public static Func<string[], Func<string, Action<string>, Action, int>?> Elevate = ElevatedUpdates.Start;
    public static Func<(int count, bool reboot)> WindowsUpdate = AskWindowsUpdate;
    public static Func<bool> UacShowing = () => Process.GetProcessesByName("consent").Length > 0;

    static string TimesFile => Path.Combine(Log.Dir, "updates-times.json");
    static string RebootFile => Path.Combine(Log.Dir, "updates-reboot.txt");    // when Windows had started, as an update asked for a restart
    static string BootStamp => DateTimeOffset.UtcNow.AddMilliseconds(-Environment.TickCount64).ToUnixTimeSeconds().ToString();
    static string HeldFile => Path.Combine(Log.Dir, "updates-held.json");
    public static string LogFile => Path.Combine(Log.Dir, "updates.log");

    static readonly object gate = new();
    static List<App> apps = new();
    static HashSet<string> mine = new();                      // apps installed for this user only: they need no admin
    static Dictionary<string, string> held = new();            // id -> the version that wouldn't install
    static Dictionary<string, double> times = new();          // id -> seconds its last updates took
    static int system, heldNow, done, total, failed, left = -1;
    static bool appReboot, winReboot, cantCheck, asked;
    static string phase = "", step = "", name = "", checkedAt = "", lastSent = "";
    static readonly AutoResetEvent wake = new(false);
    static volatile bool wantRun;

    public static bool Running { get { lock (gate) return phase == "run"; } }
    public static bool RebootWanted { get { lock (gate) return appReboot || winReboot; } }
    public static JsonObject? Latest { get { lock (gate) return checkedAt == "" && phase == "" && (Sim.On ? Sim.Offer.version : WidgetUpdate.State.version) == "" ? null : Record(); } }

    // G-Helper and the ASUS and NVIDIA drivers are never updated from here. Edge is removed and blocked on this
    // computer, but left an entry behind that winget still offers to update.
    static bool OffLimitsId(string id) => Regex.IsMatch(id, @"^(seerge\.|nvidia|asus|Microsoft\.Edge(\.|$))", RegexOptions.IgnoreCase);
    static bool OffLimits(App a) => OffLimitsId(a.Id) || Regex.IsMatch(a.Name, @"\b(G-Helper|NVIDIA|ASUS)", RegexOptions.IgnoreCase);
    // the runtime this helper runs on, and Windhawk, may close GPU Orbit: after everything else
    static bool TouchesUs(App a) => Regex.IsMatch(a.Id, @"DotNet\.(Desktop)?Runtime\.8(\.|$)|Windhawk", RegexOptions.IgnoreCase);

    static bool On => Laptop.Store is null or { AppUpdates: true };

    /// <summary>The settings window's switch: look at once, or forget what was found.</summary>
    public static void Switched(bool on)
    {
        if (on) { wake.Set(); return; }
        lock (gate)
        {
            if (phase == "run") return;                      // finishes; the hour's check then won't come
            apps = new(); system = heldNow = 0; phase = checkedAt = ""; asked = appReboot = winReboot = cantCheck = false;
        }
        Publish();
    }

    public static void Start(CancellationToken stop)
    {
        if (Sim.On) return;
        try { held = JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(HeldFile)) ?? new(); } catch { }
        try
        {
            // still the same start of Windows: the restart is still to come, though the helper itself was restarted
            if (Math.Abs(long.Parse(File.ReadAllText(RebootFile).Trim()) - long.Parse(BootStamp)) < 60) appReboot = true;
            else File.Delete(RebootFile);
        }
        catch { }
        try { times = JsonSerializer.Deserialize<Dictionary<string, double>>(File.ReadAllText(TimesFile)) ?? new(); } catch { }
        new Thread(() =>
        {
            int wait = 60_000;                                   // sign-in is busy enough
            while (!stop.IsCancellationRequested)
            {
                if (WaitHandle.WaitAny(new[] { wake, stop.WaitHandle }, wait) == 1) return;
                wait = 60 * 60_000;
                if (!On) continue;
                try { Work(); }
                catch (Exception e)
                {
                    Log.Warn("updates: " + e.Message);
                    lock (gate) { phase = ""; asked = false; cantCheck = true; }
                    Publish();
                }
            }
        }) { IsBackground = true, Name = "updates" }.Start();
    }

    public static string Command(string arg)
    {
        if (Sim.On) return arg == "widget" ? Sim.Update() : "simulated: nothing to update";
        if (!On && arg is "check" or "run") return "refused: app updates are off";
        switch (arg)
        {
            case "check":
                lock (gate) { if (phase is "run" or "check") return "busy"; asked = true; }
                wake.Set();
                Releases.Look();
                return "ok";
            case "run":
                if (WidgetUpdate.Busy) return "busy";
                lock (gate) { if (phase == "run") return "busy"; if (apps.Count == 0) return "refused: nothing to update"; }
                wantRun = true; wake.Set();
                return "ok";
            case "widget":                                       // a new version of the widget itself
                lock (gate) if (phase == "run") return "busy";
                return WidgetUpdate.Request();
            case "system": return Open("ms-settings:windowsupdate");
            case "log":
                lock (gate) if (phase == "failed") phase = "";      // seen
                Publish();
                return File.Exists(LogFile) ? Open(LogFile) : "no log";
            default: return "usage: updates check|run|system|log|widget";
        }
    }

    static string Open(string what)
    {
        try { using var p = Process.Start(new ProcessStartInfo(what) { UseShellExecute = true }); return "ok"; }
        catch (Exception e) { return "error: " + e.Message; }
    }

    /// <summary>What was asked for since the last time: a run, else a check.</summary>
    public static void Work()
    {
        bool run = wantRun;
        wantRun = false;
        if (run) Run();
        else Check();
    }

    public static void Check()
    {
        bool keepFailed;
        lock (gate) { keepFailed = phase == "failed" && !asked; phase = "check"; }
        Publish();
        var t0 = Stopwatch.StartNew();
        Look();
        bool clicked;
        lock (gate) clicked = asked;
        if (clicked && t0.ElapsedMilliseconds < 1600) Thread.Sleep((int)(1600 - t0.ElapsedMilliseconds));     // so it can be read
        lock (gate) { phase = keepFailed ? "failed" : ""; asked = false; }
        Publish();
    }

    static void Look()
    {
        var text = new StringBuilder();
        List<App>? found = null;
        try
        {
            int code = Winget(new[] { "upgrade", "--source", "winget", "--disable-interactivity" }, l => text.Append(l).Append('\n'), () => { });
            found = Parse(text.ToString());
            if (found == null && code == 0) found = new();                      // no table: nothing to update
            if (found == null) Log.Warn($"updates: winget 0x{code:x8}: {text.ToString().Trim().Split('\n')[^1]}");
        }
        catch (Exception e) { Log.Warn("updates: winget: " + e.Message); }
        HashSet<string>? own = null;
        try
        {
            text.Clear();
            if (Winget(new[] { "list", "--source", "winget", "--scope", "user", "--disable-interactivity" }, l => text.Append(l).Append('\n'), () => { }) == 0) own = Ids(text.ToString());
        }
        catch (Exception e) { Log.Warn("updates: winget list: " + e.Message); }
        int sys = 0; bool reboot = false;
        try { (sys, reboot) = WindowsUpdate(); }
        catch (Exception e) { Log.Warn("updates: Windows Update: " + e.Message); sys = -1; }
        lock (gate)
        {
            cantCheck = found == null;
            if (own != null) mine = own;
            if (found != null)
            {
                foreach (var a in found.Where(OffLimits)) Log.Info($"updates: leaving out {a.Id}");
                found.RemoveAll(OffLimits);
                heldNow = found.RemoveAll(a => held.TryGetValue(a.Id, out var v) && v == a.To);
                apps = found.OrderBy(TouchesUs).ToList();                       // a stable sort: otherwise winget's order
            }
            if (sys >= 0) { system = sys; winReboot = reboot; }
            checkedAt = DateTime.Now.ToString("HH:mm");
            Log.Info($"updates: apps {apps.Count}, held back {heldNow}, system {sys}, reboot {appReboot || winReboot}{(cantCheck ? ", winget unreadable" : "")}");
        }
    }

    /// <summary>winget's table: the header's words give the columns. Null if there is no table.</summary>
    public static List<App>? Parse(string text)
    {
        var lines = text.Split('\n').Select(l => l.TrimEnd('\r')).Select(l => l[(l.LastIndexOf('\r') + 1)..]).ToList();
        int bar = lines.FindIndex(l => Regex.IsMatch(l, @"^-{20,}\s*$"));
        if (bar < 1) return null;
        var at = Regex.Matches(lines[bar - 1], @"\S+").Select(m => m.Index).ToList();
        if (at.Count < 4) return null;
        var list = new List<App>();
        for (int i = bar + 1; i < lines.Count; i++)
        {
            string l = lines[i];
            if (l.Trim() == "") break;
            string Cut(int k) => l.Length <= at[k] ? "" : l[at[k]..(k + 1 < at.Count ? Math.Min(l.Length, at[k + 1]) : l.Length)].Trim();
            var a = new App(Cut(1), Cut(0), Cut(2), Cut(3));
            if (!Good(a))
            {
                // wide letters in a name push the columns along: take the last ones instead
                var m = Regex.Match(l, @"^(.*?)\s+([^\s.]+\.\S+)\s+((?:< )?\S+)\s+(\S+)\s*$");
                if (!m.Success) continue;                       // the "13 upgrades available." line, or cut short
                a = new App(m.Groups[2].Value, m.Groups[1].Value.Trim(), m.Groups[3].Value, m.Groups[4].Value);
                if (!Good(a)) continue;
            }
            list.Add(a);
        }
        return list;
    }
    /// <summary>The Id column alone, of any of winget's tables.</summary>
    public static HashSet<string> Ids(string text)
    {
        var ids = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var lines = text.Split('\n').Select(l => l.TrimEnd('\r')).Select(l => l[(l.LastIndexOf('\r') + 1)..]).ToList();
        int bar = lines.FindIndex(l => Regex.IsMatch(l, @"^-{20,}\s*$"));
        if (bar < 1) return ids;
        int at = Regex.Matches(lines[bar - 1], @"\S+").Select(m => m.Index).ElementAtOrDefault(1);
        foreach (string l in lines.Skip(bar + 1))
            if (at > 0 && l.Length > at && l[at - 1] == ' ' && l[at..].Split(' ')[0] is var id && GoodId(id)) ids.Add(id);
        return ids;
    }

    static bool GoodId(string id) => Regex.IsMatch(id, @"^[\w+-]+(\.[\w+-]+)+$");
    /// <summary>What the admin copy may install: checked again there, on its own.</summary>
    public static bool Allowed(string id) => GoodId(id) && !OffLimitsId(id);
    // no --accept-package-agreements: terms are the user's to accept, so such a package fails and says so
    public static string[] UpgradeArgs(string id) => new[] { "upgrade", "--id", id, "--exact", "--source", "winget", "--silent", "--disable-interactivity" };
    static bool Good(App a) => GoodId(a.Id) && Regex.IsMatch(a.To, @"^[^\s\u2026]*\d[^\s\u2026]*$");

    // winget's own codes (`winget error <code>`)
    const int NeedsReboot = unchecked((int)0x8A150109);
    static readonly HashSet<int> Later = new()                   // not the update's fault: offer it again next time
    {
        unchecked((int)0x8A150101), unchecked((int)0x8A150102), unchecked((int)0x8A150103), unchecked((int)0x8A150111),   // in use
        unchecked((int)0x8A15010A),                                                                                      // reboot first
        unchecked((int)0x8A15010C), unchecked((int)0x800704C7), 1223,                                                    // declined
    };

    /// <summary>Seconds left, from app `at` on, `elapsed` into it, from what each app took before. -1 when that can't be
    /// relied on: an app still to come was never timed (its size is unknown), this one is well past its usual time (a slow
    /// or stuck download), or the run so far (`took` against `usual` seconds) is far off its usual pace.</summary>
    public static double Estimate(IReadOnlyList<string> ids, int at, double elapsed, IReadOnlyDictionary<string, double> known, double took = 0, double usual = 0)
    {
        if (at >= ids.Count) return 0;
        double sum = 0;
        for (int i = at; i < ids.Count; i++)
        {
            if (!known.TryGetValue(ids[i], out var s)) return -1;
            sum += s;
        }
        if (elapsed > known[ids[at]] * 1.5 + 15) return -1;
        if (took > usual * 1.5 + 30) return -1;
        return Math.Max(sum - Math.Min(elapsed, known[ids[at]]), 0);
    }

    /// <summary>Only as fine as the guess is good: 0 under a minute, then minutes, 5 minutes, quarters of an hour.</summary>
    public static int Coarse(double s) => s < 0 ? -1 : s < 50 ? 0
        : (int)Math.Round(s / (s < 570 ? 60 : s < 3450 ? 300 : 900)) * (s < 570 ? 60 : s < 3450 ? 300 : 900);

    public static void Run()
    {
        List<App> todo;
        lock (gate)
        {
            todo = apps.ToList();
            if (todo.Count == 0) return;
            phase = "run"; step = "download"; done = failed = 0; total = todo.Count; name = todo[0].Name; left = -1;
        }
        // those that need admin first, while you are here to approve them; within that, never timed ones first, so the
        // time left can be told as early as possible
        bool Admin(App a) => !mine.Contains(a.Id);
        todo = todo.OrderBy(a => !Admin(a)).ThenBy(TouchesUs).ThenBy(a => times.ContainsKey(a.Id)).ToList();
        var ids = todo.Select(a => a.Id).ToList();
        double ranFor = 0, usual = 0;                            // of the apps timed before
        Func<string, Action<string>, Action, int>? asAdmin = null;
        var admin = todo.Where(Admin).Select(a => a.Id).ToArray();
        if (admin.Length > 0)
        {
            lock (gate) { step = "approve"; name = admin.Length == 1 ? todo[0].Name : $"Once for {admin.Length} apps"; }
            Publish();
            Log.Info($"updates: asking for admin once, for {admin.Length}");
            asAdmin = Elevate(admin);
            if (asAdmin == null)
            {
                Log.Info("updates: declined, nothing installed");
                lock (gate) phase = "";
                Publish();
                EmitJob(new JsonObject { ["kind"] = "cancel", ["fin"] = CurrentMode(), ["kbd"] = "" });
                return;
            }
        }
        Log.Info($"updates: installing {todo.Count}: {string.Join(", ", todo.Select(a => a.Id))}");
        EmitJob(new JsonObject { ["kind"] = "updating", ["fin"] = CurrentMode(), ["kbd"] = "" });
        var log = new StringBuilder($"App updates, {DateTime.Now:yyyy-MM-dd HH:mm}\r\n");
        foreach (var a in todo)
        {
            var took = Stopwatch.StartNew();                     // stands still while Windows waits for an answer
            lock (gate) { step = "download"; name = a.Name; left = Coarse(Estimate(ids, done, 0, times, ranFor, usual)); }
            Publish();
            string under = "download";
            var said = new List<string>();
            int code;
            try
            {
                void Line(string l)
                {
                    if (l.Contains("://")) under = "download";
                    else if (l.Trim() != "" && said.Any(x => x.Contains("://"))) under = "install";
                    if (l.Trim() != "") lock (said) said.Add(l.Trim());
                }
                void Tick()
                {
                    string now = UacShowing() ? "approve" : under;
                    if (now == "approve") took.Stop(); else took.Start();
                    int l = Coarse(Estimate(ids, done, took.Elapsed.TotalSeconds, times, ranFor, usual));
                    bool changed;
                    lock (gate) { changed = step != now || left != l; step = now; left = l; }
                    if (changed) Publish();
                }
                code = asAdmin != null && Admin(a) ? asAdmin(a.Id, Line, Tick) : Winget(UpgradeArgs(a.Id), Line, Tick);
            }
            catch (Exception e) { code = -1; said.Add(e.Message); }
            // winget mostly says it in words and still returns 0
            if (code == 0) lock (said) if (said.Any(l => Regex.IsMatch(l, @"\brestart your (PC|computer|device)", RegexOptions.IgnoreCase))) code = NeedsReboot;
            bool ok = code is 0 or NeedsReboot;
            if (ok)
            {
                double s = took.Elapsed.TotalSeconds;
                if (times.TryGetValue(a.Id, out var before)) { ranFor += s; usual += before; }
                times[a.Id] = Math.Round(times.TryGetValue(a.Id, out var was) ? (was + s) / 2 : s, 1);
                try { File.WriteAllText(TimesFile, JsonSerializer.Serialize(times)); } catch { }
            }
            if (code == NeedsReboot) try { File.WriteAllText(RebootFile, BootStamp); } catch { }
            lock (gate)
            {
                done++;
                if (code == NeedsReboot) appReboot = true;
                if (ok) held.Remove(a.Id);
                else { failed++; if (!Later.Contains(code)) held[a.Id] = a.To; }
            }
            Log.Info($"updates: {a.Id} {a.From} -> {a.To}: {(ok ? "ok" : $"failed 0x{code:x8}")}");
            log.Append($"\r\n{(ok ? "Updated" : "FAILED ")}  {a.Name}  {a.From} -> {a.To}\r\n");
            if (!ok) lock (said) foreach (var l in said.TakeLast(6)) log.Append("    ").Append(l).Append("\r\n");
            if (!ok && !Later.Contains(code)) log.Append($"    Held back until a newer version than {a.To} comes out.\r\n");
            try { File.WriteAllText(LogFile, log.ToString()); } catch { }
        }
        try { File.WriteAllText(HeldFile, JsonSerializer.Serialize(held)); } catch { }
        Look();
        int bad;
        lock (gate) { bad = failed; phase = bad > 0 ? "failed" : ""; }
        Publish();
        EmitJob(bad == 0
            ? new JsonObject { ["kind"] = "updated", ["fin"] = CurrentMode(), ["kbd"] = "" }
            : new JsonObject { ["kind"] = "failed", ["name"] = bad == 1 ? "1 app update" : $"{bad} app updates", ["to"] = CurrentMode(), ["fin"] = CurrentMode(), ["kbd"] = "once " + Engine.LedFail });
    }

    static JsonObject Record() => new()
    {
        ["t"] = "updates",
        ["apps"] = apps.Count, ["system"] = system, ["held"] = heldNow, ["checked"] = checkedAt,
        ["cant"] = cantCheck,
        ["phase"] = phase,                      // "" | check | run | failed (until its log is opened)
        ["asked"] = asked,                      // that check came from a click
        ["step"] = step,                        // download | install | approve (Windows is asking for admin)
        ["name"] = name, ["done"] = done, ["total"] = total, ["failed"] = failed,
        ["left"] = left,                        // seconds to go, rounded to what the guess is worth; -1 can't be relied on
        ["reboot"] = appReboot || winReboot,
        ["widget"] = Sim.On ? Sim.Offer.version : WidgetUpdate.State.version, ["widgetPhase"] = Sim.On ? Sim.Offer.phase : WidgetUpdate.State.phase,      // ready | download | compile | approve | apply | failed
    };

    public static void Publish()
    {
        JsonObject r;
        lock (gate)
        {
            r = Record();
            string s = r.ToJsonString();
            if (s == lastSent) return;
            lastSent = s;
        }
        Send(r);
    }

    static string UserWinget => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), @"Microsoft\WindowsApps\winget.exe");

    public static int RunWinget(string exe, string[] args, Action<string> line, Action tick)
    {
        var si = new ProcessStartInfo(exe)
        {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true,
            StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8,
        };
        foreach (var a in args) si.ArgumentList.Add(a);
        using var p = Process.Start(si) ?? throw new Exception("winget didn't start");
        p.OutputDataReceived += (_, e) => { if (e.Data != null) line(e.Data); };
        p.ErrorDataReceived += (_, e) => { if (e.Data != null) line(e.Data); };
        p.BeginOutputReadLine();
        p.BeginErrorReadLine();
        var t0 = Stopwatch.StartNew();
        var most = args.Contains("--id") ? TimeSpan.FromMinutes(30) : TimeSpan.FromMinutes(2);
        while (!p.WaitForExit(500))
        {
            tick();
            if (t0.Elapsed < most) continue;
            try { p.Kill(); } catch { }                         // winget only: an installer still at work is left to finish
            throw new TimeoutException($"winget took over {most.TotalMinutes} minutes");
        }
        p.WaitForExit();                                         // the rest of its output
        return p.ExitCode;
    }

    /// <summary>What Windows Update's own last scan found (no scan from here, no admin): not optional ones, nor
    /// Defender's definitions, which come several times a day and install themselves.</summary>
    static (int, bool) AskWindowsUpdate()
    {
        dynamic session = Activator.CreateInstance(Type.GetTypeFromProgID("Microsoft.Update.Session", true)!)!;
        dynamic searcher = session.CreateUpdateSearcher();
        searcher.Online = false;
        dynamic found = searcher.Search("IsInstalled=0 and IsHidden=0 and BrowseOnly=0").Updates;
        int n = 0;
        for (int i = 0; i < found.Count; i++)
        {
            bool defs = false;
            dynamic cats = found.Item(i).Categories;
            for (int c = 0; c < cats.Count; c++) if (((string)cats.Item(c).CategoryID).Equals("e0789628-ce08-4437-be74-2495b842f43b", StringComparison.OrdinalIgnoreCase)) defs = true;
            if (!defs) n++;
        }
        dynamic info = Activator.CreateInstance(Type.GetTypeFromProgID("Microsoft.Update.SystemInfo", true)!)!;
        return (n, (bool)info.RebootRequired);
    }
}

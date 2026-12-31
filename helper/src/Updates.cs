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

    public static Func<string, long> AskSize = UpdateTime.Ask;

    static string PastFile => Path.Combine(Log.Dir, "updates-past.json");
    static string TimesFile => Path.Combine(Log.Dir, "updates-times.json");
    static string RebootFile => Path.Combine(Log.Dir, "updates-reboot.txt");    // when Windows had started, as an update asked for a restart
    static string BootStamp => DateTimeOffset.UtcNow.AddMilliseconds(-Environment.TickCount64).ToUnixTimeSeconds().ToString();
    public static string LogFile => Path.Combine(Log.Dir, "updates.log");

    static readonly object gate = new();
    static List<App> apps = new();
    static HashSet<string> mine = new();                      // apps installed for this user only: they need no admin

    /// <summary>What winget found out about an update it can't do, for one version of it. Yours: there is a newer version, but
    /// it has to be installed by hand. Otherwise nothing newer fits what is installed, and it isn't offered.</summary>
    public record Cant(string To, string Name, bool Yours, string Page, bool Seen);
    static Dictionary<string, Cant> cant = new();
    static List<string> yours = new();                        // of those, the ones to tell about: listed now, not opened yet
    static string CantFile => Path.Combine(Log.Dir, "updates-yours.json");
    static Dictionary<string, double> times = new();          // id -> seconds, download and all: only read, from before UpdateTime
    static UpdateTime.Past past = new();
    static int system, done, total, failed, left = -1;
    static double part;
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
            apps = new(); yours = new(); system = 0; phase = checkedAt = ""; asked = appReboot = winReboot = cantCheck = false;
        }
        Publish();
    }

    public static void Start(CancellationToken stop)
    {
        if (Sim.On) return;
        try { File.Delete(Path.Combine(Log.Dir, "updates-held.json")); } catch (IOException) { }      // up to build 21: updates not offered again
        try
        {
            // still the same start of Windows: the restart is still to come, though the helper itself was restarted
            if (Math.Abs(long.Parse(File.ReadAllText(RebootFile).Trim()) - long.Parse(BootStamp)) < 60) appReboot = true;
            else File.Delete(RebootFile);
        }
        catch { }
        try { times = JsonSerializer.Deserialize<Dictionary<string, double>>(File.ReadAllText(TimesFile)) ?? new(); } catch { }
        try { past = JsonSerializer.Deserialize<UpdateTime.Past>(File.ReadAllText(PastFile)) ?? new(); } catch { }
        LoadCant();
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
        if (arg.StartsWith("yours ")) return Yourself(arg[6..].Trim());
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
            default: return "usage: updates check|run|system|log|widget|yours <id>";
        }
    }

    /// <summary>Opens the page an app winget can't update is downloaded from. Not told about again until its next version.</summary>
    static string Yourself(string id)
    {
        Cant? c;
        lock (gate) if (!yours.Contains(id) || !cant.TryGetValue(id, out c)) return "refused: not waiting for you";
        string said = Open(c.Page.StartsWith("https://") ? c.Page : "ms-settings:appsfeatures");
        Log.Info($"updates: {id}: opened {(c.Page == "" ? "Installed apps" : c.Page)}: {said}");
        if (said != "ok") return said;
        lock (gate) { cant[id] = c with { Seen = true }; yours.Remove(id); SaveCant(); }
        Publish();
        return said;
    }

    public static void LoadCant()
    {
        try { lock (gate) cant = JsonSerializer.Deserialize<Dictionary<string, Cant>>(File.ReadAllText(CantFile)) ?? new(); } catch { }
    }
    static void SaveCant()
    {
        try { File.WriteAllText(CantFile, JsonSerializer.Serialize(cant)); } catch (IOException e) { Log.Warn("updates: " + e.Message); }
    }

    /// <summary>Where a new version is downloaded by hand, from `winget show`: the release on GitHub, else the app's homepage.</summary>
    public static string Page(string show)
    {
        var m = Regex.Match(show, @"https://github\.com/([\w.-]+/[\w.-]+)/releases/download/([^/\s]+)/");
        if (m.Success) return $"https://github.com/{m.Groups[1].Value}/releases/tag/{m.Groups[2].Value}";
        // winget's labels are in the language of Windows
        m = Regex.Match(show, "^(?=\\S)[^:\uFF1A\n]*(home ?page|startseite|accueil|p[a\u00E1]gina|\u30DB\u30FC\u30E0|\u4E3B\u9875|\u4E3B\u9801|\u9996\u9875|\u9996\u9801|ana sayfa)[^:\uFF1A\n]*[:\uFF1A]\\s*(https://\\S+)", RegexOptions.IgnoreCase | RegexOptions.Multiline);
        return m.Success ? m.Groups[2].Value : "";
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
                yours = found.Where(a => cant.TryGetValue(a.Id, out var c) && c.To == a.To && c.Yours && !c.Seen).Select(a => a.Id).ToList();
                found.RemoveAll(a => cant.TryGetValue(a.Id, out var c) && c.To == a.To);        // a newer one is tried again
                apps = found.OrderBy(TouchesUs).ToList();                       // a stable sort: otherwise winget's order
            }
            if (sys >= 0) { system = sys; winReboot = reboot; }
            checkedAt = DateTime.Now.ToString("HH:mm");
            Log.Info($"updates: apps {apps.Count}{(yours.Count > 0 ? $", by hand {yours.Count}" : "")}, system {sys}, reboot {appReboot || winReboot}{(cantCheck ? ", winget unreadable" : "")}");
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
    // It won't replace one kind of installer (MSI) with another (EXE), nor accept an app's terms for you: yours to do.
    const int OtherInstaller = unchecked((int)0x8A15008E), Terms = unchecked((int)0x8A150041);
    // Newer, but not for what is installed here: often another edition of the app, which updates itself.
    const int NotForThis = unchecked((int)0x8A15002B);

    /// <summary>Finds out how much each app has to download, a few at a time, while the first are already on their way.</summary>
    static void LookUpSizes(List<App> todo, UpdateTime time, CancellationToken stop) => new Thread(() =>
    {
        try
        {
            Parallel.ForEach(todo, new ParallelOptions { MaxDegreeOfParallelism = 3, CancellationToken = stop }, a =>
            {
                try
                {
                    var text = new StringBuilder();
                    Winget(new[] { "show", "--id", a.Id, "--exact", "--source", "winget", "--disable-interactivity" }, l => { lock (text) text.Append(l).Append('\n'); }, () => { });
                    string all; lock (text) all = text.ToString();
                    if (UpdateTime.Address(all) is string url && AskSize(url) is > 0 and long n) time.Sizes.TryAdd(a.Id, n);
                }
                catch (Exception e) { Log.Info($"updates: size of {a.Id}: {e.Message}"); }
            });
        }
        catch (OperationCanceledException) { }
        Log.Info($"updates: sizes known for {time.Sizes.Count} of {todo.Count}");
    }) { IsBackground = true, Name = "update sizes" }.Start();
    public static void Run()
    {
        List<App> todo;
        lock (gate)
        {
            todo = apps.ToList();
            if (todo.Count == 0) return;
            phase = "run"; step = "download"; done = failed = 0; total = todo.Count; name = todo[0].Name; left = -1; part = 0;
        }
        // those that need admin first, while you are here to approve them; within that, never timed ones first, as the
        // time left is only a rough guess until they are done
        bool Admin(App a) => !mine.Contains(a.Id);
        todo = todo.OrderBy(a => !Admin(a)).ThenBy(TouchesUs).ThenBy(a => past.Apps.ContainsKey(a.Id)).ToList();
        var ids = todo.Select(a => a.Id).ToList();
        var time = new UpdateTime(ids, past, times);
        using var over = new CancellationTokenSource();
        LookUpSizes(todo, time, over.Token);                     // also while Windows asks for approval
        var clock = Stopwatch.StartNew();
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
                over.Cancel();
                lock (gate) phase = "";
                Publish();
                EmitJob(new JsonObject { ["kind"] = "cancel", ["fin"] = CurrentMode(), ["kbd"] = "" });
                return;
            }
        }
        Log.Info($"updates: installing {todo.Count}: {string.Join(", ", todo.Select(a => a.Id))}");
        EmitJob(new JsonObject { ["kind"] = "updating", ["fin"] = CurrentMode(), ["kbd"] = "" });
        int good = 0;
        var log = new StringBuilder($"App updates, {DateTime.Now:yyyy-MM-dd HH:mm}\r\n");
        foreach (var a in todo)
        {
            var took = Stopwatch.StartNew();                     // stands still while Windows waits for an answer
            var began = DateTime.UtcNow.AddSeconds(-1);
            time.Start(done);
            lock (gate) { step = "download"; name = a.Name; part = 0; left = time.Shown(clock.Elapsed.TotalSeconds); }
            Publish();
            string under = "download";
            var said = new List<string>();
            int code;
            try
            {
                void Line(string l)
                {
                    if (l.Contains("://"))
                    {
                        under = "download";
                        // the address it really uses may be another than the one looked up
                        if (Regex.Match(l, @"https?://\S+") is { Success: true } m) Task.Run(() => { if (AskSize(m.Value) is > 0 and long n) time.Sizes[a.Id] = n; });
                    }
                    else if (l.Trim() != "" && said.Any(x => x.Contains("://"))) under = "install";
                    if (l.Trim() != "") lock (said) said.Add(l.Trim());
                }
                void Tick()
                {
                    string now = UacShowing() ? "approve" : under;
                    if (now == "approve") took.Stop(); else took.Start();
                    time.Step(took.Elapsed.TotalSeconds, UpdateTime.Written(a.Id, a.To, began), under == "install");
                    int l = time.Shown(clock.Elapsed.TotalSeconds);
                    double far = Math.Round(time.Part, 2);
                    bool changed;
                    lock (gate) { changed = step != now || left != l || part != far; step = now; left = l; part = far; }
                    if (changed) Publish();
                }
                code = asAdmin != null && Admin(a) ? asAdmin(a.Id, Line, Tick) : Winget(UpgradeArgs(a.Id), Line, Tick);
            }
            catch (Exception e) { code = -1; said.Add(e.Message); }
            // winget mostly says it in words and still returns 0
            if (code == 0) lock (said) if (said.Any(l => Regex.IsMatch(l, @"\brestart your (PC|computer|device)", RegexOptions.IgnoreCase))) code = NeedsReboot;
            bool ok = code is 0 or NeedsReboot, never = code is OtherInstaller or Terms or NotForThis;
            if (ok) good++;
            if (never)
            {
                string page = "";
                if (code != NotForThis)
                    try
                    {
                        var text = new StringBuilder();
                        Winget(new[] { "show", "--id", a.Id, "--exact", "--source", "winget", "--disable-interactivity" }, l => text.Append(l).Append('\n'), () => { });
                        page = Page(text.ToString());
                    }
                    catch (Exception e) { Log.Info($"updates: page of {a.Id}: {e.Message}"); }
                lock (gate) { cant[a.Id] = new Cant(a.To, a.Name, code != NotForThis, page, false); SaveCant(); }
            }
            time.Step(took.Elapsed.TotalSeconds, -1, under == "install");
            string pace = time.Finish(ok);
            try { File.WriteAllText(PastFile, JsonSerializer.Serialize(past)); } catch { }
            if (code == NeedsReboot) try { File.WriteAllText(RebootFile, BootStamp); } catch { }
            lock (gate)
            {
                done++; part = 0;
                if (code == NeedsReboot) appReboot = true;
                if (!ok && !never) failed++;
            }
            Log.Info($"updates: {a.Id} {a.From} -> {a.To}: {(ok ? "ok" : $"{(never ? "winget can't" : "failed")} 0x{code:x8}")}, {pace}");
            log.Append($"\r\n{(ok ? "Updated" : never ? "By hand" : "FAILED ")}  {a.Name}  {a.From} -> {a.To}\r\n");
            if (!ok) lock (said) foreach (var l in said.TakeLast(6)) log.Append("    ").Append(l).Append("\r\n");
            try { File.WriteAllText(LogFile, log.ToString()); } catch { }
        }
        over.Cancel();
        time.End();
        try { File.WriteAllText(PastFile, JsonSerializer.Serialize(past)); } catch { }
        Look();
        int bad;
        lock (gate) { bad = failed; phase = bad > 0 ? "failed" : ""; }
        Publish();
        if (bad == 0 && good == 0) return;                       // only ones winget can't do: the tile says so
        EmitJob(bad == 0
            ? new JsonObject { ["kind"] = "updated", ["fin"] = CurrentMode(), ["kbd"] = "" }
            : new JsonObject { ["kind"] = "failed", ["name"] = bad == 1 ? "1 app update" : $"{bad} app updates", ["to"] = CurrentMode(), ["fin"] = CurrentMode(), ["kbd"] = "once " + Engine.LedFail });
    }

    static JsonObject Record() => new()
    {
        ["t"] = "updates",
        ["apps"] = apps.Count, ["system"] = system, ["checked"] = checkedAt,
        ["cant"] = cantCheck,
        ["yours"] = yours.Count, ["yoursId"] = yours.FirstOrDefault() ?? "", ["yoursName"] = yours.Count > 0 ? cant[yours[0]].Name : "",      // for you to update
        ["phase"] = phase,                      // "" | check | run | failed (until its log is opened)
        ["asked"] = asked,                      // that check came from a click
        ["step"] = step,                        // download | install | approve (Windows is asking for admin)
        ["name"] = name, ["done"] = done, ["total"] = total, ["failed"] = failed,
        ["part"] = part,                        // how far that app is, 0..1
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
        var most = args[0] == "upgrade" && args.Contains("--id") ? TimeSpan.FromMinutes(30) : TimeSpan.FromMinutes(2);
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

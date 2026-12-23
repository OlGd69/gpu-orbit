using System.Diagnostics;
using System.Net;
using System.Security.Cryptography;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace GpuOrbit;

/// <summary>
/// New versions of GPU Orbit from its GitHub releases. Once a day this asks for them; WidgetUpdate offers it in
/// the menu if it is newer than the widget here. Nothing is downloaded before the click. A release is the setup itself
/// (OrbitSetup.exe): it has to match the SHA-256 GitHub gives for it, then it unpacks the helper and the compiled widget.
/// The widget goes first, as WidgetUpdate does it; if it stays, this helper is replaced too (see Swap).
/// </summary>
static class Releases
{
    public sealed record Release(string Version, string Url, string Sha, long Size);

    public const string Repo = "OlGd69/gpu-orbit", Asset = "OrbitSetup.exe";
    const long TooBig = 50_000_000;
    // replaced in tests
    public static bool Early = Channel.Beta;                                 // pre-releases too
    // the list, not GitHub's "latest": the Linux packages are releases in the same place, and the latest may be one of those
    public static string Api = $"https://api.github.com/repos/{Repo}/releases?per_page=30", From = $"https://github.com/{Repo}/releases/download/";
    public static Func<string, string, bool> Unpack = RunUnpack;             // the setup, the folder
    public static Func<bool> On = () => !Channel.Dev && Laptop.Store is { OrbitUpdates: true };
    public static int FirstMs = 180_000, DayMs = 24 * 3600_000, RetryMs = 3600_000;

    static string Folder => Path.Combine(Log.Dir, "release");
    static string LastFile => Path.Combine(Log.Dir, "release.json");
    static readonly AutoResetEvent wake = new(false);
    static volatile Release? newest;
    /// <summary>The latest one GitHub has, whether or not it is newer than what is here. Null: none, not asked, or switched off.</summary>
    public static Release? Newest => On() ? newest : null;

    static readonly Lazy<HttpClient> web = new(() =>
    {
        var c = new HttpClient { Timeout = TimeSpan.FromMinutes(5) };        // follows GitHub's own redirects, but never to plain http
        c.DefaultRequestHeaders.UserAgent.ParseAdd("gpu-orbit");
        return c;
    });

    public static void Start(CancellationToken stop)
    {
        if (Sim.On) return;
        new Thread(() =>
        {
            int wait = FirstMs;
            // a restart of the helper is no reason to ask again
            try
            {
                var age = DateTime.UtcNow - File.GetLastWriteTimeUtc(LastFile);
                if (File.Exists(LastFile) && age > TimeSpan.Zero && age.TotalMilliseconds < DayMs)
                {
                    newest = Parse(File.ReadAllText(LastFile));
                    wait = Math.Max(FirstMs, (int)(DayMs - age.TotalMilliseconds));
                }
            }
            catch (Exception e) { Log.Warn("release.json: " + e.Message); }
            while (WaitHandle.WaitAny(new[] { wake, stop.WaitHandle }, wait) != 1)
                wait = !On() || Check() ? DayMs : RetryMs;
        }) { IsBackground = true, Name = "releases" }.Start();
    }

    /// <summary>Look now: the switch was turned on, or "Updates" was clicked.</summary>
    public static void Look() => wake.Set();

    /// <summary>False: couldn't ask, try again sooner.</summary>
    public static bool Check()
    {
        try
        {
            using var q = new HttpRequestMessage(HttpMethod.Get, Api);
            q.Headers.Accept.ParseAdd("application/vnd.github+json");
            using var late = new CancellationTokenSource(30_000);
            using var a = web.Value.Send(q, late.Token);
            string said = a.StatusCode == HttpStatusCode.NotFound ? "{}" : "";       // no release yet
            if (said == "")
            {
                if (!a.IsSuccessStatusCode) { Log.Info($"releases: GitHub answered {(int)a.StatusCode}"); return false; }
                using var r = new StreamReader(a.Content.ReadAsStream(late.Token));
                said = r.ReadToEnd();
            }
            var found = Parse(said);
            if (found?.Version != newest?.Version || found == null) Log.Info("releases: latest is " + (found?.Version ?? "none"));
            newest = found;
            File.WriteAllText(LastFile, said);
            return true;
        }
        catch (Exception e) when (e is HttpRequestException or OperationCanceledException or IOException or System.Text.Json.JsonException)
        { Log.Info("releases: " + e.Message); return false; }                         // offline is normal
    }

    /// <summary>Null when it isn't one we could install. Of a list: the newest one that is.</summary>
    static Release? Parse(string json)
    {
        var n = JsonNode.Parse(json);
        if (n is not JsonArray list) return One(n);
        Release? best = null;
        foreach (var x in list) if (One(x) is { } r && (best == null || Newer(r.Version, best.Version))) best = r;
        return best;
    }
    static Release? One(JsonNode? n)
    {
        if (n is not JsonObject j) return null;
        var v = Regex.Match((string?)j["tag_name"] ?? "", @"^v?(\d{1,4}(\.\d{1,4}){1,3})$");
        if (!v.Success || (bool?)j["draft"] == true || (bool?)j["prerelease"] == true && !Early || j["assets"] is not JsonArray all) return null;
        foreach (var x in all)
        {
            if ((string?)x?["name"] != Asset) continue;
            string url = (string?)x["browser_download_url"] ?? "";
            var sha = Regex.Match((string?)x["digest"] ?? "", "^sha256:([0-9a-fA-F]{64})$");
            long size = (long?)x["size"] ?? 0;
            if (!url.StartsWith(From, StringComparison.Ordinal) || !sha.Success || size is <= 0 or > TooBig) break;
            return new(v.Groups[1].Value, url, sha.Groups[1].Value.ToUpperInvariant(), size);
        }
        Log.Warn($"releases: {v.Groups[1].Value} has no usable {Asset}");
        return null;
    }

    public static bool Newer(string a, string b) => Pad(a) is Version x && Pad(b) is Version y && x > y;
    static Version? Pad(string s) => Version.TryParse(s, out var v) ? new(v.Major, v.Minor, Math.Max(0, v.Build), Math.Max(0, v.Revision)) : null;

    /// <summary>Downloads and unpacks it. Returns the folder with helper.exe, widget.dll and widget.wh.cpp.</summary>
    public static string Fetch(Release r)
    {
        string dir = Folder, setup = Path.Combine(dir, Asset), outTo = Path.Combine(dir, "unpacked");
        Directory.CreateDirectory(dir);
        if (!File.Exists(setup) || Sha(setup) != r.Sha)
        {
            var t = Stopwatch.StartNew();
            using var late = new CancellationTokenSource(300_000);
            using var q = new HttpRequestMessage(HttpMethod.Get, r.Url);
            using var a = web.Value.Send(q, HttpCompletionOption.ResponseHeadersRead, late.Token);
            a.EnsureSuccessStatusCode();
            using (var from = a.Content.ReadAsStream(late.Token))
            using (var to = new FileStream(setup, FileMode.Create))
            {
                var buf = new byte[81920];
                int n;
                while ((n = from.Read(buf)) > 0)
                {
                    to.Write(buf, 0, n);
                    if (to.Length > r.Size) throw new Exception("the download is bigger than it should be");
                    late.Token.ThrowIfCancellationRequested();
                }
            }
            if (Sha(setup) != r.Sha) { File.Delete(setup); throw new Exception("the download isn't what GitHub says it is"); }
            Log.Info($"releases: {r.Version} downloaded in {t.Elapsed.TotalSeconds:0.0} s");
        }
        if (Directory.Exists(outTo)) Directory.Delete(outTo, true);
        Directory.CreateDirectory(outTo);
        if (!Unpack(setup, outTo)) throw new Exception("the setup didn't unpack");
        foreach (string f in new[] { "helper.exe", "widget.dll", "widget.wh.cpp" }) if (!File.Exists(Path.Combine(outTo, f))) throw new Exception(f + " isn't in the setup");
        string v = File.ReadAllText(Path.Combine(outTo, "version")).Trim();
        if (v != r.Version) throw new Exception($"the setup is {v}, not {r.Version}");
        return outTo;
    }

    static bool RunUnpack(string setup, string dir)
    {
        var si = new ProcessStartInfo(setup) { UseShellExecute = false, CreateNoWindow = true };
        si.ArgumentList.Add("--unpack");
        si.ArgumentList.Add(dir);
        using var p = Process.Start(si);
        if (p == null) return false;
        if (p.WaitForExit(60_000)) return p.ExitCode == 0;
        p.Kill();
        return false;
    }

    public static string Sha(string file) { using var s = File.OpenRead(file); return Convert.ToHexString(SHA256.HashData(s)); }
}

/// <summary>
/// The helper replaces itself. A running exe can't be written to but can be renamed: this one becomes
/// GpuOrbitHelper.previous.exe, the new one takes its name, and the previous one is started once more as a guard: it
/// waits for this process to end, starts the logon task, and if the new helper doesn't answer, puts itself back.
/// </summary>
static class Swap
{
    public const string Switch = "--swap", Task = "GPU Orbit Helper";
    // replaced in tests
    public static Action Quit = () => { };
    public static Func<bool> Hold = () => false;                              // something is under way that a restart would cut off
    public static Action<string, string> StartGuard = (exe, args) => { using var p = Process.Start(new ProcessStartInfo(exe, args) { UseShellExecute = false, CreateNoWindow = true }); };
    public static Func<string, bool> StartNew = RunTask;
    public static Func<bool> Alive = Pings;
    public static int AnswerMs = 25_000, ShowMs = 7_000, HoldTries = 600;

    static string Previous(string exe) => Path.Combine(Path.GetDirectoryName(exe)!, "GpuOrbitHelper.previous.exe");

    /// <summary>from: the unpacked release; setup: its exe, kept for removing GPU Orbit later.</summary>
    public static void To(string from, string setup, string exe, string bin)
    {
        if (!string.Equals(Path.GetDirectoryName(exe), bin, StringComparison.OrdinalIgnoreCase)) { Log.Info("helper: not the installed one, so it stays"); return; }
        string fresh = Path.Combine(from, "helper.exe");
        try { File.Copy(setup, Path.Combine(bin, "OrbitSetup.exe"), true); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Log.Warn("setup copy: " + e.Message); }
        if (Releases.Sha(fresh) == Releases.Sha(exe)) return;
        Thread.Sleep(ShowMs);                                                 // the widget is still saying "Updated"
        for (int i = 0; Hold(); i++, Thread.Sleep(1000))
            if (i >= HoldTries) { File.WriteAllText(Later(from), ""); Log.Info("helper: busy, so it is replaced after the next start"); return; }
        string next = Path.Combine(bin, "GpuOrbitHelper.next.exe"), before = Previous(exe);
        File.Copy(fresh, next, true);
        File.Move(exe, before, true);
        try
        {
            File.Move(next, exe);
            StartGuard(before, $"{Switch} {Environment.ProcessId}");
        }
        catch { File.Move(before, exe, true); throw; }
        Log.Info("helper: replaced, restarting");
        Quit();
    }

    static string Later(string from) => Path.Combine(Path.GetDirectoryName(from)!, "helper-later");
    /// <summary>What a shutdown or a long job put off, tried once.</summary>
    public static void Resume()
    {
        string dir = Path.Combine(Log.Dir, "release"), from = Path.Combine(dir, "unpacked"), exe = Environment.ProcessPath!;
        if (Sim.On || !File.Exists(Later(from))) return;
        File.Delete(Later(from));
        _ = System.Threading.Tasks.Task.Delay(60_000).ContinueWith(_ =>
        { try { To(from, Path.Combine(dir, Releases.Asset), exe, Path.Combine(Log.Dir, "bin")); } catch (Exception e) { Log.Warn("helper update: " + e.Message); } });
    }

    /// <summary>The guard. exe: where the helper belongs.</summary>
    public static int Guard(int pid, string exe)
    {
        try { using var old = Process.GetProcessById(pid); if (!old.WaitForExit(15_000)) { Log.Warn("swap: the old helper doesn't stop"); return 1; } }
        catch (ArgumentException) { }                                         // gone already
        if (StartNew(exe) && Answers()) { Log.Info("swap: the new helper runs"); return 0; }
        Log.Warn("swap: the new helper doesn't answer; the previous one is put back");
        foreach (var p in Process.GetProcessesByName("GpuOrbitHelper"))
            using (p) try { if (string.Equals(p.MainModule?.FileName, exe, StringComparison.OrdinalIgnoreCase)) { p.Kill(); p.WaitForExit(3000); } } catch { }
        for (int i = 0; ; i++)
            try { File.Copy(Previous(exe), exe, true); break; }
            catch (IOException) when (i < 20) { Thread.Sleep(250); }
        StartNew(exe);
        return 1;
    }
    static bool Answers()
    {
        for (var t = Stopwatch.StartNew(); t.ElapsedMilliseconds < AnswerMs; Thread.Sleep(400)) if (Alive()) return true;
        return false;
    }

    /// <summary>Through the logon task, so it runs as it does after signing in; started directly if there is no such task.</summary>
    static bool RunTask(string exe)
    {
        var si = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "schtasks.exe")) { UseShellExecute = false, CreateNoWindow = true };
        foreach (string a in new[] { "/run", "/tn", Task }) si.ArgumentList.Add(a);
        using (var p = Process.Start(si)) if (p != null && p.WaitForExit(10_000) && p.ExitCode == 0) return true;
        try { using var p = Process.Start(new ProcessStartInfo(exe) { UseShellExecute = false }); return p != null; } catch (Exception e) { Log.Warn("swap: " + e.Message); return false; }
    }

    static bool Pings()
    {
        try
        {
            using var p = new System.IO.Pipes.NamedPipeClientStream(".", "gpu-orbit", System.IO.Pipes.PipeDirection.InOut, System.IO.Pipes.PipeOptions.Asynchronous);
            p.Connect(300);
            p.Write("ping\n"u8);
            using var r = new StreamReader(p);
            using var late = new CancellationTokenSource(2000);
            while (r.ReadLineAsync(late.Token).AsTask().GetAwaiter().GetResult() is string l) if (l.Contains("\"pong\"")) return true;
        }
        catch (Exception e) when (e is IOException or TimeoutException or OperationCanceledException or UnauthorizedAccessException) { }
        return false;
    }

    public static void Tidy()
    {
        string f = Previous(Environment.ProcessPath!);
        if (Environment.ProcessPath != f && File.Exists(f)) _ = System.Threading.Tasks.Task.Delay(60_000).ContinueWith(_ => { try { File.Delete(f); } catch { } });
    }
}

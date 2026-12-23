using System.ComponentModel;
using System.Diagnostics;
using System.IO.Pipes;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using Microsoft.Win32;

namespace GpuOrbit;

/// <summary>
/// Puts a new version of the taskbar widget in place without Windhawk's editor. It comes from a GitHub
/// release, compiled already (see Releases), or in the dev build (Channel) from `orbit.ps1 widget`, which
/// leaves its source in widget\ next to our log; the menu then offers it. A click there compiles it here, not elevated,
/// with Windhawk's compiler. Then a copy of this exe with admin rights is started: by the task `orbit.ps1 autoupdate on`
/// sets up once, or else with one approval in Windows. It does what Windhawk's own "Compile" does: the DLL into
/// Engine\Mods\64, the source into ModsSource, and the mod's registry entry pointed at the DLL. Windhawk watches that entry and swaps
/// the widget at once: neither Windows nor explorer is restarted.
/// The admin copy then waits. Unless the new widget says hello within 45 s, stays for 8 s and reports no taskbar
/// problem, it points the entry back at the old DLL.
/// </summary>
static class WidgetUpdate
{
    public const string Switch = "--install-widget", TaskSwitch = "--install-widget-task", ModId = "local@gpu-orbit", TaskName = "GPU Orbit Widget Update";

    // replaced in tests
    public static string Dir = Path.Combine(Log.Dir, "widget");
    public static string Windhawk = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "Windhawk");
    public static Func<bool, RegistryKey?> Entry = write =>
        RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64).OpenSubKey(@"SOFTWARE\Windhawk\Engine\Mods\" + ModId, write);
    public static Func<string[], bool> StartAdmin = RunAs;           // false: declined
    public static Func<string, bool> Task = w => Schtasks(w, TaskName);                // "/query" or "/run"
    public static Func<string[], (int code, string said)> Compiler = Clang;
    public static bool Local = Channel.Dev;                          // take what orbit.ps1 widget offers
    public static int HelloMs = 45_000, StayMs = 8_000, PromptMs = 500, TaskMs = 10_000;
    public static Action Changed = () => { };
    public static Action<bool> Done = _ => { };

    static readonly object gate = new();
    static string version = "", phase = "", srcHash = "", builtFrom = "", dllHash = "";
    static string[] flags = Array.Empty<string>();
    static Releases.Release? release;                                // where the offered version comes from; null: widget.json
    static string unpacked = "";
    static DateTime seen;
    static string hello = "", problem = "";

    /// <summary>The version waiting to be put in place ("" none), and: ready | download | compile | approve | apply | failed.</summary>
    public static (string version, string phase) State { get { lock (gate) return (version, phase); } }
    public static bool Busy { get { lock (gate) return phase is "download" or "compile" or "approve" or "apply"; } }

    /// <summary>The version Windhawk has, "" none.</summary>
    public static string Installed() { using var k = Entry(false); return k?.GetValue("Version") as string is string i && Version.TryParse(i, out _) ? i : ""; }

    /// <summary>Every 2 s: is there a newer one than the installed?</summary>
    public static void Tick()
    {
        if (Busy) return;
        string file = Path.Combine(Dir, "widget.json");
        var at = Local && File.Exists(file) ? File.GetLastWriteTimeUtc(file) : default;
        string v = "", s = "", installed = "";
        var found = Releases.Newest;
        if (at == default && found == null && version == "") return;
        using (var k = Entry(false)) if (k != null) installed = k.GetValue("Version") as string is string i && Version.TryParse(i, out _) ? i : "0.0";
        string[] f = Array.Empty<string>();
        if (at != default)
            try
            {
                var j = JsonNode.Parse(File.ReadAllText(file))!;
                (v, s) = ((string)j["version"]!, (string)j["source"]!);
                f = j["flags"]!.AsArray().Select(x => (string)x!).ToArray();
                if (installed == "" || !Releases.Newer(v, installed)) v = "";
            }
            catch { v = ""; }                                  // being written, or not ours
        if (found != null && installed != "" && Releases.Newer(found.Version, v == "" ? installed : v)) v = found.Version;
        else found = null;
        lock (gate)
        {
            bool same = v == version && at == seen && found == release;
            if (same) return;
            seen = at; version = v; srcHash = s; flags = f; release = found;
            phase = v == "" ? "" : "ready";
        }
        if (v != "") Log.Info($"widget {v} is ready to put in place");
        Changed();
    }

    public static string Request()
    {
        lock (gate)
        {
            if (phase is not ("ready" or "failed")) return "refused: nothing to put in place";
            phase = release != null ? "download" : "compile";
        }
        Changed();
        new Thread(() =>
        {
            string end;
            try { end = Run(); }
            catch (Exception e) { Log.Warn("widget update: " + e.Message); end = "failed"; }
            lock (gate) { phase = end; if (end == "") version = ""; }
            Changed();
            if (end != "ready") Done(end == "");
            if (end == "" && release != null)
                try { Helper(unpacked); } catch (Exception e) { Log.Warn("helper update: " + e.Message); }
        }) { IsBackground = true, Name = "widget update" }.Start();
        return "ok";
    }

    /// <summary>The widget of a release is in place: the helper's turn.</summary>
    public static Action<string> Helper = from =>
        Swap.To(from, Path.Combine(Path.GetDirectoryName(from)!, Releases.Asset), Environment.ProcessPath!, Path.Combine(Log.Dir, "bin"));

    /// <summary>The compiled widget of a release into widget\, where the admin part takes it from.</summary>
    static void Fetch(Releases.Release r)
    {
        unpacked = Releases.Fetch(r);
        Directory.CreateDirectory(Dir);
        string dll = Path.Combine(Dir, "widget.dll"), src = Path.Combine(Dir, "widget.wh.cpp");
        File.Copy(Path.Combine(unpacked, "widget.dll"), dll, true);
        File.Copy(Path.Combine(unpacked, "widget.wh.cpp"), src, true);
        dllHash = Sha(File.ReadAllBytes(dll));
        srcHash = Sha(File.ReadAllBytes(src));
        builtFrom = "";
    }

    /// <summary>A widget connected and said which version it is.</summary>
    public static void Hello(string v) { lock (gate) { hello = v; Trouble = ""; } }
    /// <summary>What the connected widget couldn't do in the taskbar, "" when nothing.</summary>
    public static string Trouble { get; private set; } = "";
    /// <summary>It couldn't get into the taskbar. A failed symbol lookup is the network's fault, not the version's.</summary>
    public static void Problem(string code) { if (code is not ("none" or "backup" or "symbols")) lock (gate) problem = Trouble = code; }

    static string Run()
    {
        if (release is { } r0) Fetch(r0);
        else if (!Compile()) return "failed";
        string name = "gpu-orbit-widget-" + Guid.NewGuid().ToString("N"), v;
        string[] args;
        bool task = Task("/query");
        lock (gate) phase = task ? "apply" : "approve";
        Changed();
        lock (gate)
        {
            v = version;
            args = new[] { Switch, name, Dir, v, dllHash, srcHash };
            hello = problem = "";
        }
        var pipe = NewPipe(name);
        if (task && !(StartTask(args) && Came(pipe, TaskMs)))
        {
            Log.Warn("widget update: the update task didn't start; asking Windows instead");
            task = false;
            pipe.Dispose();
            pipe = NewPipe(args[1] = name + "-2");      // the task, if it still comes, finds nobody
            lock (gate) phase = "approve";
            Changed();
        }
        using var _ = pipe;
        if (!task)
        {
            Thread.Sleep(PromptMs);                    // the widget lets our prompt come to the front when it hears this
            if (!StartAdmin(args)) { Log.Info("widget update: not approved"); return "ready"; }
            if (!Came(pipe, 30_000)) throw new Exception("the admin part didn't start");
            lock (gate) phase = "apply";
            Changed();
        }
        using var r = new StreamReader(pipe, new UTF8Encoding(false), false, 1024, leaveOpen: true);
        using var w = new StreamWriter(pipe, new UTF8Encoding(false), 1024, leaveOpen: true) { AutoFlush = true };
        string? said = r.ReadLine();
        if (said != "installed") { Log.Warn("widget update: " + (said ?? "the admin part stopped")); return "failed"; }

        // the old widget leaves, the new one comes and says its version
        var t = Stopwatch.StartNew();
        long since = -1;
        string why = "";
        while (true)
        {
            string h, p;
            lock (gate) (h, p) = (hello, problem);
            if (p != "") { why = "the taskbar problem \"" + p + "\""; break; }
            if (h == v && since < 0) since = t.ElapsedMilliseconds;
            if (since >= 0 && t.ElapsedMilliseconds - since >= StayMs) break;
            if (since < 0 && t.ElapsedMilliseconds > HelloMs) { why = "it didn't start"; break; }
            // it was there and left again: explorer or the widget crashed
            if (since >= 0 && Gone()) { why = "it stopped again"; break; }
            Thread.Sleep(100);
        }
        w.WriteLine(why == "" ? "keep" : "back");
        said = r.ReadLine();
        if (why == "") { Log.Info($"widget {v} is in place"); return ""; }
        Log.Warn($"widget {v}: {why}; {(said == "restored" ? "the previous one is back" : "putting the previous one back failed: " + (said ?? "no answer"))}");
        return "failed";
    }
    static NamedPipeServerStream NewPipe(string name) => new(name, PipeDirection.InOut, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous);
    static bool Came(NamedPipeServerStream pipe, int ms)
    {
        using var late = new CancellationTokenSource(ms);
        try { pipe.WaitForConnectionAsync(late.Token).GetAwaiter().GetResult(); return true; }
        catch (OperationCanceledException) { return false; }
    }

    /// <summary>The task takes no arguments: what to do is in install.json, in the folder it was set up with.</summary>
    static bool StartTask(string[] args)
    {
        File.WriteAllText(Path.Combine(Dir, "install.json"), new JsonArray(args[1], args[3], args[4], args[5]).ToJsonString());
        return Task("/run");
    }

    public static bool Schtasks(string what, string name)
    {
        var si = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "schtasks.exe"))
        { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true };
        foreach (string a in new[] { what, "/tn", name }) si.ArgumentList.Add(a);
        using var p = Process.Start(si);
        if (p == null || !p.WaitForExit(10_000)) return false;
        return p.ExitCode == 0;
    }

    /// <summary>No widget is connected.</summary>
    public static Func<bool> Gone = () => false;

    /// <summary>The source into widget.dll. Not again if that was done already (the approval was declined).</summary>
    static bool Compile()
    {
        string src = Path.Combine(Dir, "widget.wh.cpp"), dll = Path.Combine(Dir, "widget.dll"), want;
        string[] a;
        lock (gate) (want, a) = (srcHash, flags);
        Checked(src, want);
        if (builtFrom == want && File.Exists(dll) && Sha(File.ReadAllBytes(dll)) == dllHash) return true;
        var t = Stopwatch.StartNew();
        var (code, said) = Compiler(a.Select(x => x == "{source}" ? src : x == "{dll}" ? dll : x).ToArray());
        if (code != 0)
        {
            Log.Warn($"widget update: compiling failed ({code})");
            foreach (string l in said.Split('\n').Where(l => l.Contains("error")).Take(5)) Log.Warn("  " + l.Trim());
            return false;
        }
        dllHash = Sha(File.ReadAllBytes(dll));
        builtFrom = want;
        Log.Info($"widget {State.version}: compiled in {t.Elapsed.TotalSeconds:0} s");
        return true;
    }

    static (int, string) Clang(string[] args)
    {
        string home = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "Windhawk");
        // an update of Windhawk leaves its library in a new folder
        string lib = Directory.GetDirectories(Path.Combine(home, "Engine")).Select(d => Path.Combine(d, "64", "windhawk.lib")).Where(File.Exists)
            .OrderBy(File.GetLastWriteTimeUtc).LastOrDefault() ?? throw new Exception("Windhawk's library isn't there");
        var si = new ProcessStartInfo(Path.Combine(home, "Compiler", "bin", "clang++.exe"))
        { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, WorkingDirectory = Dir };
        foreach (string x in args) si.ArgumentList.Add(x == "{lib}" ? lib : x);
        using var p = Process.Start(si) ?? throw new Exception("the compiler didn't start");
        try { p.PriorityClass = ProcessPriorityClass.BelowNormal; } catch { }        // the menu is animating meanwhile
        var said = p.StandardError.ReadToEndAsync();
        if (!p.WaitForExit(300_000)) { p.Kill(true); throw new Exception("the compiler took over 5 minutes"); }
        return (p.ExitCode, said.Result);
    }

    static bool RunAs(string[] args)
    {
        var si = new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute = true, Verb = "runas", WindowStyle = ProcessWindowStyle.Hidden };
        foreach (var a in args) si.ArgumentList.Add(a);
        try { using var p = Process.Start(si); return true; }
        catch (Win32Exception e) when (e.NativeErrorCode == 1223) { return false; }
    }

    // ---------------- the admin copy ----------------

    /// <summary>Started by the task, as Windows itself (SYSTEM), so nothing in the user's own environment reaches it.</summary>
    public static int WorkFromTask(string[] args)
    {
        if (args.Length != 1) return 2;
        string file = Path.Combine(args[0], "install.json");
        var j = JsonNode.Parse(File.ReadAllText(file))!.AsArray().Select(x => (string)x!).ToArray();
        return j.Length == 4 ? Work(new[] { j[0], args[0], j[1], j[2], j[3] }) : 2;
    }

    /// <summary>args: the pipe's name, the folder, the version, and the SHA-256 of the DLL and of the source. Only this mod's
    /// own files and two values of its own entry are written.</summary>
    public static int Work(string[] args)
    {
        if (args.Length != 5) return 2;
        using var pipe = new NamedPipeClientStream(".", args[0], PipeDirection.InOut, PipeOptions.None, TokenImpersonationLevel.Anonymous);
        pipe.Connect(10_000);
        using var r = new StreamReader(pipe, new UTF8Encoding(false), false, 1024, leaveOpen: true);
        var w = new StreamWriter(pipe, new UTF8Encoding(false), 1024, leaveOpen: true) { AutoFlush = true };     // not disposed: that writes too, and the helper may be gone
        Action? back = null;
        string mods = Path.Combine(Windhawk, "Engine", "Mods", "64"), source = Path.Combine(Windhawk, "ModsSource", ModId + ".wh.cpp");
        try
        {
            string v = args[2];
            if (!Regex.IsMatch(v, @"^\d{1,4}(\.\d{1,4}){1,3}$")) throw new Exception("bad version");
            // read once, checked, and written from memory: what was checked is what is installed
            byte[] dll = Checked(Path.Combine(args[1], "widget.dll"), args[3]), src = Checked(Path.Combine(args[1], "widget.wh.cpp"), args[4]);
            using var k = Entry(true) ?? throw new Exception("Windhawk has no entry for the widget");
            // whoever can start us can choose the DLL, so it must never get further than the user's own explorer
            if (k.GetValue("Include") as string != "explorer.exe") throw new Exception("the widget's entry isn't for explorer.exe alone");
            string oldDll = k.GetValue("LibraryFileName") as string ?? "", oldVersion = k.GetValue("Version") as string ?? "";
            if (!Ours(oldDll) || !File.Exists(Path.Combine(mods, oldDll))) throw new Exception("the installed widget isn't where it should be");
            byte[] oldSrc = File.ReadAllBytes(source);
            string newDll = $"{ModId}_{v}_{Random.Shared.Next(100_000, 1_000_000)}.dll", path = Path.Combine(mods, newDll);
            back = () =>
            {
                k.SetValue("Version", oldVersion);
                k.SetValue("LibraryFileName", oldDll);
                File.WriteAllBytes(source, oldSrc);
                for (int i = 0; i < 20 && File.Exists(path); i++)        // still loaded for a moment
                    try { File.Delete(path); } catch { Thread.Sleep(250); }
            };
            using (var f = new FileStream(path, FileMode.CreateNew)) f.Write(dll);
            File.WriteAllBytes(source, src);
            k.SetValue("Version", v);
            k.SetValue("LibraryFileName", newDll);                       // last: this is what Windhawk acts on
            w.WriteLine("installed");

            var answer = r.ReadLineAsync();
            bool keep = answer.Wait(HelloMs + StayMs + 15_000) && answer.Result == "keep";
            if (!keep) { back(); back = null; w.WriteLine("restored"); return 1; }
            foreach (string old in Directory.GetFiles(mods, ModId + "_*.dll"))       // as Windhawk does
                if (Path.GetFileName(old) != newDll && Ours(Path.GetFileName(old))) try { File.Delete(old); } catch { }
            back = null;
            w.WriteLine("kept");
            return 0;
        }
        catch (Exception e)
        {
            string msg = e.Message;
            try { back?.Invoke(); } catch (Exception b) { msg += "; putting it back: " + b.Message; }
            try { w.WriteLine(msg.ReplaceLineEndings(" ")); } catch { }
            return 1;
        }
    }

    static bool Ours(string dll) => Regex.IsMatch(dll, "^" + Regex.Escape(ModId) + @"_[\d.]+_\d+\.dll$");

    static byte[] Checked(string file, string sha)
    {
        byte[] b = File.ReadAllBytes(file);
        if (!Sha(b).Equals(sha, StringComparison.OrdinalIgnoreCase)) throw new Exception(Path.GetFileName(file) + " has changed since it was made ready");
        return b;
    }
    static string Sha(byte[] b) => Convert.ToHexString(SHA256.HashData(b));
}

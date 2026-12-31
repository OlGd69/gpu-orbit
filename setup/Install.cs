using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.IO.Pipes;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using Microsoft.Win32;

namespace OrbitSetup;

/// <summary>A problem to show as it is: Key is one of Strings', Arg fills its {0}.</summary>
class Trouble : Exception { public readonly string Key, Arg; public Trouble(string key, string arg = "") : base(key + " " + arg) { Key = key; Arg = arg; } }

class Part { public string Key, Name, State, Version = ""; }                 // State: here | get | included
class Choices { public bool Silent, Apps, Queue, Dual, LinuxToo; public string Language = "", OnLinux = ""; }      // Language: "" = none chosen, "auto" = as Windows, or a code (Strings.Codes)
/// <summary>key: a part's, or "approve". state: run | ok | fail</summary>
delegate void Tell(string key, string state);

/// <summary>What the window works with: the real thing, or the demo that only pretends.</summary>
abstract class Job
{
    public abstract bool Asus { get; }
    public abstract Choices Now();
    public abstract List<Part> Look();
    public abstract void Install(Choices c, Tell tell);
    public abstract void Remove(bool keepSettings, Tell tell);
    public virtual DualBoot Dual() => OrbitSetup.Dual.Look();
    /// <summary>What Linux left on the EFI partition, which takes Windows' approval. The same approval then serves for installing.</summary>
    public virtual DualBoot DualApproved() => OrbitSetup.Dual.Look();
}

/// <summary>Nothing is read or changed: a laptop without any of it, and steps that take about as long as they feel.</summary>
class DemoJob : Job
{
    readonly string fail;
    int tries;
    public DemoJob(string fail) { this.fail = fail; }
    public override bool Asus => fail != "asus";
    public override Choices Now() => new Choices { Queue = true };
    public override List<Part> Look() => new List<Part> {
        new Part { Key = "ghelper", Name = "G-Helper", State = "get" }, new Part { Key = "dotnet", Name = ".NET 8", State = "here", Version = "8.0" },
        new Part { Key = "windhawk", Name = "Windhawk", State = "get" }, new Part { Key = "orbit", Name = "Orbit", State = "included" } };
    public override void Install(Choices c, Tell tell)
    {
        bool bad = fail != "" && tries++ == 0;                              // Try again works
        tell("approve", "run"); Thread.Sleep(1500);
        if (bad && fail == "declined") throw new Trouble("err.declined");
        tell("approve", "ok");
        foreach (var (k, ms) in new[] { ("dotnet", 300), ("windhawk", 3200), ("ghelper", 1800), ("orbit", 2600) })
        {
            tell(k, "run"); Thread.Sleep(ms);
            if (bad && fail == "download" && k == "windhawk") { tell(k, "fail"); throw new Trouble("err.download", "Windhawk"); }
            if (bad && fail == "widget" && k == "orbit") { tell(k, "fail"); throw new Trouble("err.widget"); }
            tell(k, "ok");
        }
    }
    public override DualBoot Dual() => fail == "both" ? new DualBoot { Linux = true, Name = "Fedora", Other = "installed", Mine = "installed", Wants = true } : new DualBoot { Linux = fail != "single", Unknown = true };
    public override DualBoot DualApproved() { Thread.Sleep(700); return new DualBoot { Linux = true, Name = fail == "again" ? "Fedora" : "Linux", Other = fail == "again" ? "started" : "" }; }
    public override void Remove(bool keep, Tell tell) { tell("orbit", "run"); Thread.Sleep(2200); tell("orbit", "ok"); }
}

/// <summary>The files inside this exe (see Invoke-Setup in orbit.ps1).</summary>
static class Payload
{
    public static byte[] Get(string name)
    {
        using (var s = typeof(Payload).Assembly.GetManifestResourceStream(name) ?? throw new Exception(name + " isn't in this setup"))
        using (var z = new GZipStream(s, CompressionMode.Decompress))
        using (var m = new MemoryStream()) { z.CopyTo(m); return m.ToArray(); }
    }
    public static string WidgetVersion => Encoding.UTF8.GetString(Get("version")).Trim();
}

/// <summary>What kind of build this is (Channels in orbit.ps1): "" for everyone, "beta" for those who want new versions early, "dev"
/// from this source tree. The helper and the widget in it are of the same kind.</summary>
static class Channel
{
    static readonly string kind = Encoding.UTF8.GetString(Payload.Get("channel")).Trim();
    public static string Name => kind == "dev" ? "Orbit Dev" : kind == "beta" ? "Orbit Beta" : "Orbit";
    /// <summary>"0.48 build 8", as in the widget's settings.</summary>
    public static string Version
    {
        get
        {
            var v = System.Version.Parse(Payload.WidgetVersion);
            return v.ToString(v.Build > 0 ? 3 : 2) + (v.Revision > 0 ? " " + Strings.Of("build") + " " + v.Revision : "");
        }
    }
}

/// <summary>Where things go. Tests point these somewhere else.</summary>
static class Places
{
    public static string Data = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "gpu-orbit");
    public static string Roaming = Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData);
    public static string Programs = Environment.GetEnvironmentVariable("ProgramW6432") ?? Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
    public static string Common = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
    public static Func<RegistryKey> Machine = () => RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64);
    public static Func<RegistryKey> User = () => Registry.CurrentUser;
    public static string Windhawk => Path.Combine(Programs, "Windhawk");
    public static string WindhawkData => Path.Combine(Common, "Windhawk");
    public const string ModId = "local@gpu-orbit", ModKey = @"SOFTWARE\Windhawk\Engine\Mods\" + ModId;
    public const string HelperTask = "GPU Orbit Helper", UpdateTask = "GPU Orbit Widget Update", ShareTask = "GPU Orbit Shared Files", ScriptsTask = "GPU Orbit Scripts";
    /// <summary>Only administrators can write here: what the two tasks run, and what Linux left (Share in the helper).</summary>
    public static string Safe => Path.Combine(Programs, "GPU Orbit");
    public const string UninstallKey = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\GPU Orbit";
    public static string Helper => Path.Combine(Data, "bin", "GpuOrbitHelper.exe");
}

static class Log
{
    static readonly object gate = new object();
    public static void Line(string s)
    {
        try { lock (gate) { Directory.CreateDirectory(Places.Data); File.AppendAllText(Path.Combine(Places.Data, "setup.log"), DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss.fff ") + s + "\r\n"); } }
        catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { }
    }
}

// ==================== as the user ====================

/// <summary>
/// Two processes: this one, never elevated, does what is the user's own (G-Helper, the helper, its logon task); a second
/// copy of this exe, started once with Windows' approval, does the rest (.NET, Windhawk, the widget: see Admin).
/// The widget runs inside explorer, so it stays only if it says hello and is still there a few seconds later.
/// </summary>
class RealJob : Job
{
    // replaced in tests
    public static Func<string, bool> StartAdmin = RunAs;                     // false: declined
    public static Func<string, string, bool> Winget = RunWinget;             // package id, file that has to be there afterwards ("" none)
    public static Action<string> RegisterTask = Tasks.RegisterHelper;
    public static Action<string> StartHelper = exe => Tasks.Run(Places.HelperTask);
    public static Action StopHelper = Tasks.StopHelper;
    public static Action RemoveTask = () => Tasks.Delete(Places.HelperTask);
    public static Func<bool> GHelperRuns = () => Process.GetProcessesByName("GHelper").Length > 0;
    public static string PipeName = "gpu-orbit";
    public static int HelloMs = 90_000, StayMs = 8_000, HelperMs = 20_000;   // the first start fetches the taskbar's symbols

    public override bool Asus
    {
        get
        {
            using (var k = Registry.LocalMachine.OpenSubKey(@"HARDWARE\DESCRIPTION\System\BIOS"))
                return ((k?.GetValue("SystemManufacturer") as string) ?? "").StartsWith("ASUS", StringComparison.OrdinalIgnoreCase);
        }
    }

    static string State()
    {
        try { return File.ReadAllText(Path.Combine(Places.Data, "state.json")); } catch (IOException) { return ""; } catch (UnauthorizedAccessException) { return ""; }
    }
    static bool? Flag(string state, string name)
    {
        var m = Regex.Match(state, "\"" + name + "\"\\s*:\\s*(true|false)");
        return m.Success ? m.Groups[1].Value == "true" : (bool?)null;
    }

    static string Word(string state, string name) => Regex.Match(state, "\"" + name + "\"\\s*:\\s*\"([A-Za-z-]*)\"").Groups[1].Value;

    public override Choices Now()
    {
        string s = State(), model;
        using (var k = Registry.LocalMachine.OpenSubKey(@"HARDWARE\DESCRIPTION\System\BIOS")) model = (k?.GetValue("SystemProductName") as string) ?? "";
        // as Services.Defaults in the helper: an older install without the setting had it on
        return new Choices
        {
            Silent = Tasks.Exists(Places.UpdateTask),
            Language = Word(s, "Language"),
            Apps = Flag(s, "AppUpdates") ?? s != "",
            Queue = Flag(s, "QueueUltimate") ?? (s != "" || model.IndexOf("GA403W", StringComparison.OrdinalIgnoreCase) >= 0),
        };
    }

    // ---- what is here ----
    static bool GHelperHere => GHelperRuns() || File.Exists(Path.Combine(Places.Roaming, "GHelper", "config.json"));
    public static string DotNet
    {
        get
        {
            string dir = Path.Combine(Places.Programs, "dotnet", "shared", "Microsoft.NETCore.App");
            if (!Directory.Exists(dir)) return "";
            return Directory.GetDirectories(dir, "8.*").Select(Path.GetFileName).Where(n => Version.TryParse(n, out _)).OrderBy(n => new Version(n)).LastOrDefault() ?? "";
        }
    }
    public static string WindhawkVersion
    {
        get
        {
            string exe = Path.Combine(Places.Windhawk, "windhawk.exe");
            if (!File.Exists(exe)) return "";
            return FileVersionInfo.GetVersionInfo(exe).ProductVersion is string v && v != "" ? v : "?";
        }
    }
    public static string WidgetHere
    {
        get
        {
            using (var m = Places.Machine()) using (var k = m.OpenSubKey(Places.ModKey))
                return k != null && k.GetValue("Disabled") is int d && d == 0 && k.GetValue("LibraryFileName") is string dll &&
                    File.Exists(Path.Combine(Places.WindhawkData, "Engine", "Mods", "64", dll)) ? k.GetValue("Version") as string ?? "" : "";
        }
    }

    public override List<Part> Look()
    {
        string net = DotNet, wh = WindhawkVersion;
        return new List<Part> {
            new Part { Key = "ghelper", Name = "G-Helper", State = GHelperHere ? "here" : "get" },
            new Part { Key = "dotnet", Name = ".NET 8", State = net != "" ? "here" : "get", Version = net },
            new Part { Key = "windhawk", Name = "Windhawk", State = wh != "" ? "here" : "get", Version = wh == "?" ? "" : wh },
            new Part { Key = "orbit", Name = "Orbit", State = "included", Version = Payload.WidgetVersion } };
    }

    AdminLink early;
    public override DualBoot DualApproved()
    {
        early?.Dispose();
        early = AdminLink.Start("install", "?");
        try { return OrbitSetup.Dual.Look(early.Get("linux", (k, s) => { })); }
        catch (Trouble) { early.Dispose(); early = null; throw; }
    }

    static bool Newer(string a, string b) => Version.TryParse(a, out var x) && Version.TryParse(b, out var y) && x > y;

    // ---- installing ----
    public override void Install(Choices c, Tell tell)
    {
        if (!Asus) throw new Trouble("err.asus");
        string widget = WidgetHere, mine = Payload.WidgetVersion;
        bool net = DotNet == "", wh = WindhawkVersion == "", put = widget != mine && !Newer(widget, mine), silent = c.Silent != Tasks.Exists(Places.UpdateTask), share = c.Dual && Tasks.Exists(Places.ShareTask) is var shares && (c.LinuxToo ? !shares : shares && c.OnLinux != "installed");
        // no longer wanted, but Orbit is on Linux: the task stays, so Linux hears that and doesn't take Orbit here for removed
        Log.Line($"install {mine}: widget here \"{widget}\", needs{(net ? " .NET" : "")}{(wh ? " Windhawk" : "")}{(put ? " widget" : "")}{(silent ? " update-task" : "")}{(share ? " share-task" : "")}");
        AdminLink admin = early; early = null;
        try
        {
            if (admin != null || net || wh || put || silent || share)
            {
                string flags = (net ? "n" : "") + (wh ? "w" : "") + (put ? "p" : "") + (silent ? c.Silent ? "u" : "x" : "") + (share ? c.LinuxToo ? "s" : "z" : "") + ".";
                if (admin != null) admin.Say(flags);                         // approved already, for DualApproved
                else { tell("approve", "run"); admin = AdminLink.Start("install", flags); tell("approve", "ok"); }
                admin.Until("ready", tell);
            }
            tell("dotnet", "ok"); tell("windhawk", "ok");

            tell("ghelper", "run");
            if (!GHelperHere) { if (!Winget("seerge.g-helper", "")) { tell("ghelper", "fail"); throw new Trouble("err.download", "G-Helper"); } StartGHelper(); }
            tell("ghelper", "ok");

            tell("orbit", "run");
            bool older = Newer(widget, mine);                                // opened again after an update: what is newer stays
            try { Helper(c, older); }
            catch (Exception e) when (!(e is Trouble)) { Log.Line("helper: " + e.Message); throw new Trouble("err.helper"); }
            if (put)
            {
                admin.Say("go");
                admin.Until("installed", tell);
                string why = Watch(mine);
                admin.Say(why == "" ? "keep" : "back");
                admin.Until("end", tell);
                if (why != "") { Log.Line("widget: " + why); throw new Trouble("err.widget"); }
            }
            else if (admin != null) { admin.Say("go"); admin.Until("end", tell); }
            if (!older) Registered();
            if (c.Dual) OrbitSetup.Dual.Write("installed", c.LinuxToo, c.OnLinux);
            Ask("dualboot");                                                 // the helper reads the notes again
            tell("orbit", "ok");
            Log.Line("installed");
        }
        catch (Trouble e) { Log.Line("failed: " + e.Message); if (e.Key == "err.widget" || e.Key == "err.helper") tell("orbit", "fail"); throw; }
        finally { admin?.Dispose(); }
    }

    static void StartGHelper()
    {
        // winget keeps a portable program's path in its uninstall entry
        try
        {
            string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Microsoft", "WinGet", "Packages");
            string exe = Directory.GetFiles(dir, "GHelper.exe", SearchOption.AllDirectories).FirstOrDefault();
            if (exe != null) Process.Start(new ProcessStartInfo(exe) { UseShellExecute = true })?.Dispose();
        }
        catch (Exception e) { Log.Line("starting G-Helper: " + e.Message); }     // the widget says so too, with a Start button
    }

    static void Helper(Choices c, bool keep)
    {
        string exe = Places.Helper, dir = Path.GetDirectoryName(exe), fonts = Path.Combine(Places.Data, "fonts");
        Directory.CreateDirectory(dir);
        Directory.CreateDirectory(fonts);
        StopHelper();
        if (!keep || !File.Exists(exe)) Replace(exe, Payload.Get("helper"));
        string font = Path.Combine(fonts, "GoogleSansFlex.ttf");
        if (!File.Exists(font)) File.WriteAllBytes(font, Payload.Get("font"));       // the widget may have it open
        string me = Process.GetCurrentProcess().MainModule.FileName, copy = Path.Combine(dir, "OrbitSetup.exe");
        if (!string.Equals(me, copy, StringComparison.OrdinalIgnoreCase)) File.Copy(me, copy, true);
        RegisterTask(exe);
        StartHelper(exe);
        var t = Stopwatch.StartNew();
        while (Ask("ping") != "pong") { if (t.ElapsedMilliseconds > HelperMs) throw new Trouble("err.helper"); Thread.Sleep(300); }
        Ask("service appUpdates " + (c.Apps ? 1 : 0));
        Ask("service queueUltimate " + (c.Queue ? 1 : 0));
        if (c.Language != "") Ask("language " + c.Language);                 // the widget speaks what the setup spoke
    }

    static void Replace(string file, byte[] data)
    {
        for (int i = 0; ; i++)
            try { File.WriteAllBytes(file, data); return; }
            catch (IOException) when (i < 20) { Thread.Sleep(200); }          // the old one is just leaving
    }

    /// <summary>"" when the new widget is in the taskbar and stays there; otherwise why not.</summary>
    static string Watch(string version)
    {
        var t = Stopwatch.StartNew();
        long since = -1;
        while (true)
        {
            string s = Ask("widget");                                        // "0.48.0.5" | "none", and a problem after a space
            bool there = s == version || s.StartsWith(version + " ");
            string problem = s.IndexOf(' ') is int i && i > 0 && there ? s.Substring(i + 1) : "";
            if (problem != "") return "taskbar problem " + problem;
            if (there && since < 0) since = t.ElapsedMilliseconds;
            if (!there && since >= 0) return "it stopped again";
            if (since >= 0 && t.ElapsedMilliseconds - since >= StayMs) return "";
            if (since < 0 && t.ElapsedMilliseconds > HelloMs) return "no hello";
            Thread.Sleep(250);
        }
    }

    /// <summary>One command to the helper; "" when it isn't there.</summary>
    public static string Ask(string cmd)
    {
        try
        {
            using (var p = new NamedPipeClientStream(".", PipeName, PipeDirection.InOut, PipeOptions.Asynchronous))
            {
                p.Connect(500);
                byte[] b = Encoding.UTF8.GetBytes(cmd + "\n");
                if (!p.WriteAsync(b, 0, b.Length).Wait(1000)) return "";
                var r = new StreamReader(p, new UTF8Encoding(false));
                var until = Stopwatch.StartNew();
                while (until.ElapsedMilliseconds < 3000)
                {
                    var line = r.ReadLineAsync();
                    if (!line.Wait(3000) || line.Result == null) return "";
                    if (!line.Result.Contains("\"t\":\"reply\"")) continue;
                    var m = Regex.Match(line.Result, "\"msg\":\"((?:[^\"\\\\]|\\\\.)*)\"");
                    return m.Success ? Regex.Unescape(m.Groups[1].Value) : "";
                }
            }
        }
        catch (Exception e) when (e is IOException || e is TimeoutException || e is AggregateException || e is UnauthorizedAccessException) { }
        return "";
    }

    /// <summary>In Windows' list of apps, so it can be removed there.</summary>
    static void Registered()
    {
        using (var u = Places.User()) using (var k = u.CreateSubKey(Places.UninstallKey))
        {
            string exe = Path.Combine(Places.Data, "bin", "OrbitSetup.exe");
            k.SetValue("DisplayName", "GPU Orbit");
            k.SetValue("DisplayVersion", Payload.WidgetVersion);
            k.SetValue("Publisher", "GPU Orbit");
            k.SetValue("DisplayIcon", exe);
            k.SetValue("UninstallString", "\"" + exe + "\" --uninstall");
            k.SetValue("InstallLocation", Places.Data);
            k.SetValue("NoModify", 1);
            k.SetValue("NoRepair", 1);
            k.SetValue("EstimatedSize", 8000);
        }
    }

    // ---- removing ----
    public override void Remove(bool keepSettings, Tell tell)
    {
        // a queued mode is the helper's to write or take back
        string s = State();
        foreach (string n in new[] { "MuxQueued", "MuxWritten" })
            if (Regex.Match(s, "\"" + n + "\"\\s*:\\s*(-?\\d+)") is Match m && m.Success && m.Groups[1].Value != "-1") throw new Trouble("err.queued");
        Log.Line("remove" + (keepSettings ? ", settings stay" : ""));
        bool widget; using (var hk = Places.Machine()) using (var k = hk.OpenSubKey(Places.ModKey)) widget = k != null;
        tell("orbit", "run");
        if (widget || Tasks.Exists(Places.UpdateTask) || Tasks.Exists(Places.ShareTask))
        {
            tell("approve", "run");
            using (var admin = AdminLink.Start("remove", ".")) { tell("approve", "ok"); admin.Until("end", tell); }
        }
        StopHelper();
        RemoveTask();
        using (var u = Places.User()) u.DeleteSubKeyTree(Places.UninstallKey, false);
        OrbitSetup.Dual.Forget();
        if (!keepSettings) Delete(Places.Data);
        else { Delete(Path.Combine(Places.Data, "bin")); Delete(Path.Combine(Places.Data, "widget")); }
        tell("orbit", "ok");
    }

    static void Delete(string dir)
    {
        for (int i = 0; i < 15 && Directory.Exists(dir); i++)
            try { Directory.Delete(dir, true); } catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { Thread.Sleep(200); }
    }

    static bool RunAs(string args)
    {
        try
        {
            Process.Start(new ProcessStartInfo(Process.GetCurrentProcess().MainModule.FileName, args) { UseShellExecute = true, Verb = "runas", WindowStyle = ProcessWindowStyle.Hidden })?.Dispose();
            return true;
        }
        catch (System.ComponentModel.Win32Exception e) when (e.NativeErrorCode == 1223) { return false; }
    }

    /// <summary>winget as whoever runs this. The install page says that this accepts the package's licence.</summary>
    public static bool RunWinget(string id, string has)
    {
        string exe = WingetPath();
        var si = new ProcessStartInfo(exe, $"install --id {id} --exact --source winget --silent --disable-interactivity --accept-source-agreements --accept-package-agreements")
        { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true };
        using (var p = Process.Start(si))
        {
            var said = p.StandardOutput.ReadToEndAsync();
            if (!p.WaitForExit(600_000)) { p.Kill(); Log.Line($"winget {id}: over 10 minutes"); return false; }
            bool ok = has != "" ? File.Exists(has) || Directory.Exists(has) : p.ExitCode == 0;
            Log.Line($"winget {id}: {p.ExitCode:x} {(ok ? "ok" : "failed: " + Regex.Replace(said.Result, @"\s+", " ").Trim())}");
            return ok;
        }
    }

    /// <summary>winget inside its package folder, which only Windows can write to (the one in the user's profile could be anything).</summary>
    static string WingetPath()
    {
        uint count = 0, len = 0;
        GetPackagesByPackageFamily("Microsoft.DesktopAppInstaller_8wekyb3d8bbwe", ref count, null, ref len, null);
        if (count == 0) throw new Trouble("err.winget");
        var names = new IntPtr[count];
        var buf = new char[len];
        var pin = GCHandle.Alloc(buf, GCHandleType.Pinned);                   // names point into it
        try
        {
            if (GetPackagesByPackageFamily("Microsoft.DesktopAppInstaller_8wekyb3d8bbwe", ref count, names, ref len, buf) == 0)
                foreach (var n in names)
                {
                    uint size = 1024;
                    var path = new StringBuilder((int)size);
                    if (GetPackagePathByFullName(Marshal.PtrToStringUni(n), ref size, path) != 0) continue;
                    string exe = Path.Combine(path.ToString(), "winget.exe");
                    if (File.Exists(exe)) return exe;
                }
        }
        finally { pin.Free(); }
        throw new Trouble("err.winget");
    }
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern int GetPackagesByPackageFamily(string family, ref uint count, [Out] IntPtr[] names, ref uint len, [Out] char[] buf);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern int GetPackagePathByFullName(string name, ref uint len, StringBuilder path);
}

/// <summary>Our end of the pipe to the admin copy.</summary>
class AdminLink : IDisposable
{
    readonly NamedPipeServerStream pipe;
    StreamReader r;
    StreamWriter w;
    AdminLink(string name) { pipe = new NamedPipeServerStream(name, PipeDirection.InOut, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous, 4096, 4096); }     // buffers: writes don't wait for the reader
    public static AdminLink Start(string what, string flags)
    {
        string name = "orbit-setup-" + Guid.NewGuid().ToString("N");
        var l = new AdminLink(name);
        try
        {
            string sid = WindowsIdentity.GetCurrent().User.Value;
            if (!RealJob.StartAdmin($"--admin {what} {name} {flags} {sid} \"{Places.Data}\"")) throw new Trouble("err.declined");
            var come = l.pipe.BeginWaitForConnection(null, null);
            if (!come.AsyncWaitHandle.WaitOne(30_000)) throw new Trouble("err.declined");
            l.pipe.EndWaitForConnection(come);
            l.r = new StreamReader(l.pipe, new UTF8Encoding(false));
            l.w = new StreamWriter(l.pipe, new UTF8Encoding(false)) { AutoFlush = true };
            return l;
        }
        catch { l.pipe.Dispose(); throw; }
    }
    public void Say(string s) { try { w.WriteLine(s); } catch (IOException) { } }
    public void Until(string word, Tell tell) => Get(word, tell);
    /// <summary>Waits for a line with this word, and gives what comes after it.</summary>
    public string Get(string word, Tell tell)
    {
        while (true)
        {
            string l;
            try { l = r.ReadLine(); } catch (IOException) { l = null; }
            if (l == null) throw new Trouble("err.admin");
            if (l == word || l.StartsWith(word + " ", StringComparison.Ordinal)) return l.Substring(word.Length).Trim();
            var p = l.Split(new[] { ' ' }, 3);
            if (p[0] == "step") tell(p[1], p[2]);
            else if (p[0] == "trouble") throw new Trouble(p[1], p.Length > 2 ? p[2] : "");
            else if (p[0] == "log") Log.Line("admin: " + l.Substring(4));
        }
    }
    public void Dispose() => pipe.Dispose();
}

static class Tasks
{
    static dynamic Folder()
    {
        dynamic s = Activator.CreateInstance(Type.GetTypeFromProgID("Schedule.Service"));
        s.Connect();
        return s.GetFolder("\\");
    }
    public static Func<string, bool> Exists = name =>
    {
        try { Folder().GetTask(name); return true; } catch (Exception e) when (e is COMException || e is IOException) { return false; }
    };
    public static void Run(string name) => Folder().GetTask(name).Run(null);
    public static void Delete(string name)
    {
        try { Folder().DeleteTask(name, 0); } catch (Exception e) when (e is COMException || e is IOException) { }
    }
    public static void StopHelper()
    {
        try { Folder().GetTask(Places.HelperTask).Stop(0); } catch (Exception e) when (e is COMException || e is IOException) { }
        foreach (var p in Process.GetProcessesByName("GpuOrbitHelper"))
            using (p) try { p.Kill(); p.WaitForExit(3000); } catch (Exception e) when (e is InvalidOperationException || e is System.ComponentModel.Win32Exception) { }
    }
    static string Xml(string s) => System.Security.SecurityElement.Escape(s);
    public static string HelperXml(string exe, string user) => $@"<?xml version=""1.0"" encoding=""UTF-16""?>
<Task version=""1.2"" xmlns=""http://schemas.microsoft.com/windows/2004/02/mit/task"">
  <RegistrationInfo><Description>GPU Orbit taskbar widget helper (state polling, keyboard sync).</Description></RegistrationInfo>
  <Triggers><LogonTrigger><Enabled>true</Enabled><UserId>{Xml(user)}</UserId></LogonTrigger></Triggers>
  <Principals><Principal id=""Author""><UserId>{Xml(user)}</UserId><LogonType>InteractiveToken</LogonType><RunLevel>LeastPrivilege</RunLevel></Principal></Principals>
  <Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><StartWhenAvailable>true</StartWhenAvailable><ExecutionTimeLimit>PT0S</ExecutionTimeLimit>
    <RestartOnFailure><Interval>PT1M</Interval><Count>3</Count></RestartOnFailure></Settings>
  <Actions Context=""Author""><Exec><Command>{Xml(exe)}</Command></Exec></Actions>
</Task>";
    /// <summary>At the user's logon, as the user, not elevated: the same task as orbit.ps1 install makes.</summary>
    public static void RegisterHelper(string exe)
    {
        string user = WindowsIdentity.GetCurrent().Name;
        Folder().RegisterTask(Places.HelperTask, HelperXml(exe, user), 6, user, null, 3);
    }
    const string UpdateSays = "Puts a new build of the GPU Orbit taskbar widget in place when asked from its menu.", ShareSays = "Exchanges the charge limit and battery history with Linux on the EFI partition for GPU Orbit.";
    public static string UpdateXml(string exe, string dir, string what = "--install-widget-task", string says = UpdateSays) => $@"<?xml version=""1.0"" encoding=""UTF-16""?>
<Task version=""1.2"" xmlns=""http://schemas.microsoft.com/windows/2004/02/mit/task"">
  <RegistrationInfo><Description>{Xml(says)}</Description></RegistrationInfo>
  <Principals><Principal id=""Author""><UserId>S-1-5-18</UserId><RunLevel>HighestAvailable</RunLevel></Principal></Principals>
  <Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><ExecutionTimeLimit>PT5M</ExecutionTimeLimit></Settings>
  <Actions Context=""Author""><Exec><Command>{Xml(exe)}</Command><Arguments>{what} ""{Xml(dir)}""</Arguments></Exec></Actions>
</Task>";
    /// <summary>ADMIN. As orbit.ps1 autoupdate on: runs as Windows itself, from a copy only administrators can change; the user may only start it.</summary>
    public static void RegisterUpdate(string exe, string dir, string sid) => Register(Places.UpdateTask, UpdateXml(exe, dir), sid);
    /// <summary>ADMIN. As orbit.ps1 share on.</summary>
    public static void RegisterShare(string exe, string dir, string sid) => Register(Places.ShareTask, UpdateXml(exe, dir, "--share-task", ShareSays), sid);
    static void Register(string name, string xml, string sid)
    {
        var f = Folder();
        f.RegisterTask(name, xml, 6, "SYSTEM", null, 5);
        f.GetTask(name).SetSecurityDescriptor($"D:P(A;;FA;;;BA)(A;;FA;;;SY)(A;;GRGX;;;{sid})", 0);
    }
}

// ==================== with Windows' approval ====================

static class Admin
{
    public static Action<string, string, string> AddUpdateTask = Tasks.RegisterUpdate, AddShareTask = Tasks.RegisterShare;
    public static Action<string> DropTask = Tasks.Delete;
    public static Action StartService = () => Quiet("sc.exe", "start Windhawk");
    public static int AnswerMs = 180_000, UnloadMs = 2500;

    static void Quiet(string exe, string args)
    {
        using (var p = Process.Start(new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, exe), args) { UseShellExecute = false, CreateNoWindow = true })) p.WaitForExit(15_000);
    }

    /// <summary>args: install|remove, the pipe, flags, the user's SID, GPU Orbit's folder. Everything written comes out of this exe.</summary>
    public static int Work(string[] a)
    {
        if (a.Length != 5) return 2;
        using (var pipe = new NamedPipeClientStream(".", a[1], PipeDirection.InOut, PipeOptions.None, TokenImpersonationLevel.Anonymous))
        {
            pipe.Connect(10_000);
            var r = new StreamReader(pipe, new UTF8Encoding(false));
            var w = new StreamWriter(pipe, new UTF8Encoding(false)) { AutoFlush = true };
            void Say(string s) { try { w.WriteLine(Regex.Replace(s, @"[\r\n]+", " ")); } catch (IOException) { } }
            try
            {
                if (a[0] == "remove") Remove(Say);
                else Install(a[2], a[3], a[4], Say, r);
                Say("end");
                return 0;
            }
            catch (Trouble e) { Say("trouble " + e.Message); return 1; }
            catch (Exception e) { Say("log " + e.GetType().Name + ": " + e.Message); Say("trouble err.admin"); return 1; }
        }
    }

    static void Install(string flags, string sid, string data, Action<string> say, StreamReader r)
    {
        if (!Regex.IsMatch(sid, @"^S-1-[\d-]+$") || !Path.IsPathRooted(data) || data.Contains("\"") || Path.GetFileName(data) != "gpu-orbit") throw new Exception("bad arguments");
        if (flags == "?")                                                     // first: is Orbit on Linux already? What to do is said later
        {
            string them = "";
            try { them = OrbitShared.Esp.Read("linux"); } catch (IOException e) { say("log " + e.Message); }
            say("linux " + them);
            flags = r.ReadLine();
            if (flags == null) return;
        }
        if (flags.Contains("n")) Get("dotnet", ".NET 8", "Microsoft.DotNet.Runtime.8", () => RealJob.DotNet != "", say);
        if (flags.Contains("w"))
        {
            Get("windhawk", "Windhawk", "RamenSoftware.Windhawk", () => RealJob.WindhawkVersion != "", say);
            StartService();
        }
        if (flags.Contains("u"))
        {
            string exe = Path.Combine(Places.Safe, "WidgetUpdate.exe");
            Directory.CreateDirectory(Places.Safe);
            File.WriteAllBytes(exe, Payload.Get("helper"));
            AddUpdateTask(exe, Path.Combine(data, "widget"), sid);
        }
        if (flags.Contains("x")) Drop(Places.UpdateTask, "WidgetUpdate.exe");
        if (flags.Contains("s"))
        {
            string exe = Path.Combine(Places.Safe, "SharedFiles.exe");
            Directory.CreateDirectory(Places.Safe);
            File.WriteAllBytes(exe, Payload.Get("helper"));
            AddShareTask(exe, data, sid);
        }
        if (flags.Contains("z")) DropShare(say);
        say("ready");
        if (r.ReadLine() != "go") return;                                    // the other half failed or was closed
        if (flags.Contains("p")) Put(say, r);
    }

    static void Get(string key, string name, string id, Func<bool> here, Action<string> say)
    {
        say($"step {key} run");
        if (!RealJob.Winget(id, "") && !here()) { say($"step {key} fail"); throw new Trouble("err.download", name); }
        if (!here()) { say($"step {key} fail"); throw new Trouble("err.download", name); }
        say($"step {key} ok");
    }

    static string Mods => Path.Combine(Places.WindhawkData, "Engine", "Mods", "64");
    static string Source => Path.Combine(Places.WindhawkData, "ModsSource", Places.ModId + ".wh.cpp");
    static bool Ours(string dll) => Regex.IsMatch(dll, "^" + Regex.Escape(Places.ModId) + @"_[\d.]+_\d+\.dll$");
    static void TryDelete(string f)
    {
        for (int i = 0; i < 20 && File.Exists(f); i++)                       // still loaded for a moment
            try { File.Delete(f); } catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { Thread.Sleep(250); }
    }

    /// <summary>What Windhawk's own "Compile" does, with a DLL compiled beforehand: the DLL, the source, the entry. Windhawk
    /// watches the entry and loads the widget into explorer at once. Taken back unless the answer is "keep".</summary>
    static void Put(Action<string> say, StreamReader r)
    {
        string v = Payload.WidgetVersion, dll = $"{Places.ModId}_{v}_{new Random().Next(100_000, 1_000_000)}.dll", path = Path.Combine(Mods, dll);
        Directory.CreateDirectory(Mods);
        Directory.CreateDirectory(Path.GetDirectoryName(Source));
        // the compiler's runtime: Windhawk puts it there with the first mod it compiles, and there may not have been one
        string bin = Path.Combine(Places.Windhawk, "Compiler", "x86_64-w64-mingw32", "bin");
        foreach (var (from, to) in new[] { ("libc++.dll", "libc++.whl"), ("libunwind.dll", "libunwind.whl"), ("windhawk-mod-shim.dll", "windhawk-mod-shim.dll") })
            if (!File.Exists(Path.Combine(Mods, to))) File.Copy(Path.Combine(bin, from), Path.Combine(Mods, to));
        File.WriteAllBytes(path, Payload.Get("widget.dll"));
        byte[] oldSource = File.Exists(Source) ? File.ReadAllBytes(Source) : null;
        using (var m = Places.Machine())
        {
            var before = new Dictionary<string, object>();
            using (var k = m.OpenSubKey(Places.ModKey)) if (k != null) foreach (string n in k.GetValueNames()) before[n] = k.GetValue(n);
            void Back()
            {
                if (before.Count == 0) m.DeleteSubKeyTree(Places.ModKey, false);
                else using (var k = m.CreateSubKey(Places.ModKey)) foreach (var x in before) k.SetValue(x.Key, x.Value);
                if (oldSource != null) File.WriteAllBytes(Source, oldSource); else TryDelete(Source);
                TryDelete(path);
            }
            try
            {
                File.WriteAllBytes(Source, Payload.Get("widget.wh.cpp"));
                using (var k = m.CreateSubKey(Places.ModKey))
                {
                    using (var s = k.OpenSubKey("Settings")) if (s == null)
                        using (var d = k.CreateSubKey("Settings"))            // the defaults in its ==WindhawkModSettings==
                        {
                            d.SetValue("position", "beforeTrayIcons");
                            d.SetValue("labelFont", "Google Sans Flex");
                            d.SetValue("labelFontWeight", "medium");
                            d.SetValue("followFullscreen", 1);
                        }
                    k.SetValue("LoggingEnabled", before.TryGetValue("LoggingEnabled", out object l) ? l : 0);
                    k.SetValue("Include", "explorer.exe");
                    k.SetValue("Exclude", "");
                    k.SetValue("Architecture", "x86-64");
                    k.SetValue("Version", v);
                    k.SetValue("SettingsChangeTime", (int)DateTimeOffset.UtcNow.ToUnixTimeSeconds());
                    k.SetValue("LibraryFileName", dll);
                    k.SetValue("Disabled", 0);                               // last: this is what Windhawk acts on
                }
                say("installed");
                string answer = null;
                var t = r.ReadLineAsync();
                try { if (t.Wait(AnswerMs)) answer = t.Result; } catch (AggregateException) { }
                if (answer != "keep") { Back(); return; }
            }
            catch { Back(); throw; }
        }
        foreach (string old in Directory.GetFiles(Mods, Places.ModId + "_*.dll"))
            if (Path.GetFileName(old) != dll && Ours(Path.GetFileName(old))) TryDelete(old);
    }

    static void DropShare(Action<string> say)
    {
        try { OrbitShared.Esp.Leave(); } catch (IOException e) { say("log " + e.Message); }
        Drop(Places.ShareTask, "SharedFiles.exe", "shared.json");
    }
    static void Drop(string task, params string[] files)
    {
        DropTask(task);
        string dir = Places.Safe;
        foreach (string f in files) TryDelete(Path.Combine(dir, f));
        if (Directory.Exists(dir) && !Directory.EnumerateFileSystemEntries(dir).Any()) Directory.Delete(dir);
    }

    /// <summary>The widget and the two tasks. Windhawk, .NET and G-Helper stay: other things may use them.</summary>
    static void Remove(Action<string> say)
    {
        using (var m = Places.Machine())
        {
            using (var k = m.OpenSubKey(Places.ModKey, true)) if (k != null) { k.SetValue("Disabled", 1); Thread.Sleep(UnloadMs); }     // it leaves the taskbar first
            m.DeleteSubKeyTree(Places.ModKey, false);
        }
        if (Directory.Exists(Mods)) foreach (string f in Directory.GetFiles(Mods, Places.ModId + "_*.dll")) if (Ours(Path.GetFileName(f))) TryDelete(f);
        TryDelete(Source);
        Drop(Places.UpdateTask, "WidgetUpdate.exe");
        string scripts = Path.Combine(Places.Safe, "scripts");                // the approved copies; the originals are the user's own
        if (Directory.Exists(scripts)) try { Directory.Delete(scripts, true); } catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { say("log " + e.Message); }
        if (Directory.Exists(Places.Safe)) foreach (string f in Directory.GetFiles(Places.Safe, "RunScript.*.old")) TryDelete(f);
        Drop(Places.ScriptsTask, "RunScript.exe");
        DropShare(say);
    }
}

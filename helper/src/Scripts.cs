using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace GpuOrbit;

/// <summary>
/// The menu's own buttons ("Add your own"): a script or program the user picked, run by its tile. The widget only ever names a
/// button; what that runs is kept here. Without admin the user's own file runs, as the user, with no window. With admin see
/// AdminScripts. On a simulated laptop nothing is run.
/// </summary>
static class Scripts
{
    public sealed class Button
    {
        public string Id { get; set; } = "";
        public string Name { get; set; } = "";
        public string Icon { get; set; } = "E756";
        public string Color { get; set; } = "";                 // "" the scheme's, "none" grey, or its own
        public bool Admin { get; set; }
        public bool Ask { get; set; }
        public string Path { get; set; } = "";
    }

    public const int Most = 8, TooBig = 64 * 1024;
    public static readonly string[] WithAdmin = { ".ps1", ".cmd", ".bat" }, Programs = { ".exe", ".lnk" };

    static string ListFile => Path.Combine(Log.Dir, "scripts.json");
    static string OutputOf(string id) => Path.Combine(Log.Dir, "scripts", id + ".txt");

    // replaced in tests
    public static Func<bool, string?> Dialog = admin => Fonts.PickFile("Choose a script",
        admin ? "Scripts (*.ps1, *.cmd, *.bat)\0*.ps1;*.cmd;*.bat\0\0" : "Scripts and programs (*.ps1, *.cmd, *.bat, *.exe, *.lnk)\0*.ps1;*.cmd;*.bat;*.exe;*.lnk\0\0");
    public static Func<string?> IconDialog = () => Fonts.PickFile("Choose an icon",
        "Pictures and programs (*.png, *.jpg, *.svg, *.ico, *.exe, *.lnk)\0*.png;*.jpg;*.jpeg;*.svg;*.ico;*.bmp;*.gif;*.webp;*.exe;*.lnk\0\0");
    public static Func<Button, byte[], string> Protect = AdminScripts.Protect;      // "": done
    public static Func<Button, byte[], bool> IsProtected = AdminScripts.Has;
    public static Action<string> Unprotect = AdminScripts.Forget;
    public static Func<Button, Run> StartAdmin = b => AdminScripts.Start(b.Id);

    static readonly object gate = new();
    static List<Button>? list;
    static readonly Dictionary<string, string> phase = new();    // run | done | failed | gone; none: at rest
    static readonly Dictionary<string, Run> running = new();
    static (string path, byte[] content)? picked;
    static int busy;                                             // a file window or an approval is open

    /// <summary>One that is going on: Wait gives its exit code, and the lines on the way.</summary>
    public sealed record Run(Func<Action<string>, int> Wait, Action Stop);

    static bool Fake => Sim.On && Sim.Apart == "";

    static List<Button> Buttons
    {
        get
        {
            if (list != null) return list;
            try { list = File.Exists(ListFile) ? JsonSerializer.Deserialize<List<Button>>(File.ReadAllText(ListFile)) ?? new() : new(); }
            catch (Exception e) when (e is IOException or JsonException or UnauthorizedAccessException) { Log.Warn("scripts: " + e.Message); list = new(); }
            list.RemoveAll(b => !Regex.IsMatch(b.Id ?? "", "^[0-9a-f]{8}$") || string.IsNullOrEmpty(b.Path));
            return list;
        }
    }

    static void Keep()
    {
        Directory.CreateDirectory(Log.Dir);
        string tmp = ListFile + ".tmp";
        File.WriteAllText(tmp, JsonSerializer.Serialize(list, new JsonSerializerOptions { WriteIndented = true }));
        File.Move(tmp, ListFile, true);
    }

    public static JsonObject Latest
    {
        get
        {
            lock (gate)
                return new()
                {
                    ["t"] = "scripts",
                    ["most"] = Most,
                    ["items"] = string.Join(",", Buttons.Select(b => b.Id)),
                    ["b"] = new JsonObject(Buttons.Select(b => KeyValuePair.Create(b.Id, (JsonNode?)new JsonObject
                    {
                        ["name"] = b.Name, ["icon"] = b.Icon, ["color"] = b.Color, ["admin"] = b.Admin, ["ask"] = b.Ask,
                        ["file"] = Path.GetFileName(b.Path), ["phase"] = phase.GetValueOrDefault(b.Id, ""),
                    }))),
                };
        }
    }

    public static string Summary { get { lock (gate) return Buttons.Count == 0 ? "none" : $"{Buttons.Count}, {Buttons.Count(b => b.Admin)} with admin"; } }

    /// <summary>pick 0|1 | load id | save id|icon|colour|admin|ask|name | run id | stop id | log id | remove id | icon | unicon id</summary>
    public static string Command(string arg, Action<JsonObject> send)
    {
        var kv = arg.Split(' ', 2);
        string rest = kv.Length > 1 ? kv[1] : "";
        switch (kv[0])
        {
            case "pick": return Apart(() => send(Pick(rest == "1")));
            case "save": return Apart(() => Save(rest, send));
            case "icon": return Apart(() => PickIcon(send));
            case "unicon":
                if (!Icons.Remove(rest, Used)) return "in use";
                send(Icons.Latest);
                return "ok";
        }
        Button? b;
        lock (gate) b = Buttons.Find(x => x.Id == rest);
        if (b == null) return "no such button";
        switch (kv[0])
        {
            case "load":
                try { send(Show(b.Path)); }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException) { send(Problem("File not found")); }
                return "ok";
            case "run": return Go(b, send);
            case "clear": lock (gate) if (phase.GetValueOrDefault(b.Id) == "run") return "running"; Set(b.Id, "", send); return "ok";        // seen
            case "stop": lock (gate) if (running.TryGetValue(b.Id, out var r)) ThreadPool.QueueUserWorkItem(_ => { try { r.Stop(); } catch (Exception e) { Log.Warn("scripts: stop: " + e.Message); } }); return "ok";
            case "log":
                Set(b.Id, "", send);
                return File.Exists(OutputOf(b.Id)) ? Open(OutputOf(b.Id)) : "nothing";
            case "remove":
                lock (gate) { if (phase.GetValueOrDefault(b.Id) == "run") return "running"; Buttons.Remove(b); phase.Remove(b.Id); Keep(); }
                try { File.Delete(OutputOf(b.Id)); } catch (IOException) { }
                if (b.Admin && !Fake) ThreadPool.QueueUserWorkItem(_ => Unprotect(b.Id));
                Log.Info($"scripts: {b.Id} removed");
                send(Latest);
                return "ok";
            default: return "usage: script pick|load|save|run|stop|log|remove";
        }
    }

    /// <summary>One window at a time, on a thread that may show one.</summary>
    static string Apart(Action what)
    {
        if (Interlocked.Exchange(ref busy, 1) == 1) return "already open";
        var t = new Thread(() =>
        {
            try { what(); }
            catch (Exception e) { Log.Error("scripts: " + e); }
            finally { Volatile.Write(ref busy, 0); }
        }) { IsBackground = true, Name = "scripts" };
        t.SetApartmentState(ApartmentState.STA);
        t.Start();
        return "ok";
    }

    // ---------------- choosing a file ----------------

    static JsonObject Problem(string why) => new() { ["t"] = "script", ["what"] = "file", ["error"] = why };

    static JsonObject Pick(bool admin)
    {
        if (Fake)
        {
            lock (gate) picked = (@"C:\simulated\close-browser.cmd", Encoding.ASCII.GetBytes("@echo off\r\ntaskkill /im firefox.exe /f\r\nexit /b 0\r\n"));
            return Shown();
        }
        string? path = Dialog(admin);
        if (path == null) return new() { ["t"] = "script", ["what"] = "file", ["cancelled"] = true };
        try { return Show(path, admin); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Log.Warn("scripts: " + e.Message); return Problem("Can\u2019t read that file"); }
    }

    static bool Used(string icon) { lock (gate) return Buttons.Exists(b => b.Icon == icon); }

    static void PickIcon(Action<JsonObject> send)
    {
        var m = new JsonObject { ["t"] = "script", ["what"] = "icon" };
        try
        {
            string? path = Fake ? "" : IconDialog();
            if (path == null) m["cancelled"] = true;
            else
            {
                m["icon"] = Fake ? Icons.Take(Sim.Picture(), Used) : Icons.Add(path, Used);
                send(Icons.Latest);
            }
        }
        catch (Icons.Bad e) { m["error"] = e.Message; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Log.Warn("icons: " + e.Message); m["error"] = "Can\u2019t read that file"; }
        send(m);
    }

    static JsonObject Show(string path, bool admin = false)
    {
        if (Fake) return Pick(false);
        string ext = Path.GetExtension(path).ToLowerInvariant();
        bool program = Programs.Contains(ext);
        if (!program && !WithAdmin.Contains(ext) || admin && program) return Problem("Not a script");
        byte[] content = Array.Empty<byte>();
        if (program) { if (!File.Exists(path)) return Problem("File not found"); }
        else
        {
            if (new FileInfo(path).Length > TooBig) return Problem("That file is too big");
            content = File.ReadAllBytes(path);
            if (TextOf(content) == null) return Problem("Not a script");
        }
        lock (gate) picked = (path, content);
        return Shown();
    }

    static JsonObject Shown()
    {
        lock (gate)
        {
            var (path, content) = picked!.Value;
            bool program = Programs.Contains(Path.GetExtension(path).ToLowerInvariant());
            return new() { ["t"] = "script", ["what"] = "file", ["file"] = Path.GetFileName(path), ["program"] = program, ["text"] = program ? path : TextOf(content) };
        }
    }

    /// <summary>All of it, to be read before it is added. What wouldn't show, or would show the rest in another order, is spelled out. Null: not text.</summary>
    public static string? TextOf(byte[] b)
    {
        string s;
        if (b.AsSpan().StartsWith(new byte[] { 0xFF, 0xFE })) s = Encoding.Unicode.GetString(b, 2, b.Length - 2);
        else if (b.AsSpan().StartsWith(new byte[] { 0xFE, 0xFF })) s = Encoding.BigEndianUnicode.GetString(b, 2, b.Length - 2);
        else s = Encoding.UTF8.GetString(b.AsSpan().StartsWith(new byte[] { 0xEF, 0xBB, 0xBF }) ? b[3..] : b);
        if (s.Contains('\0')) return null;
        var t = new StringBuilder();
        foreach (char c in s.ReplaceLineEndings("\n"))
            if (c == '\n') t.Append(c);
            else if (c == '\t') t.Append("    ");
            else if (char.IsControl(c) || char.GetUnicodeCategory(c) == System.Globalization.UnicodeCategory.Format || c is '\u2028' or '\u2029') t.Append($"[U+{(int)c:X4}]");
            else t.Append(c);
        return t.ToString();
    }

    // ---------------- adding one ----------------

    static void Save(string arg, Action<JsonObject> send)
    {
        void Say(string what, string error = "") { var m = new JsonObject { ["t"] = "script", ["what"] = what }; if (error != "") m["error"] = error; send(m); }
        var f = arg.Split('|', 6);
        if (f.Length != 6 || !(Regex.IsMatch(f[1], "^[0-9A-F]{4}$") || Icons.IsId(f[1]) && Icons.Has(f[1])) || !Regex.IsMatch(f[2], "^(none|[0-9a-f]{6})?$")) { Say("saved", "Couldn\u2019t add it"); return; }
        string path;
        byte[] content;
        var b = new Button { Icon = f[1], Color = f[2], Admin = f[3] == "1", Ask = f[4] == "1" };
        lock (gate)
        {
            if (picked == null) { Say("saved", "Choose a script"); return; }
            (path, content) = picked.Value;
            var old = Buttons.Find(x => x.Id == f[0]);
            if (old == null && f[0] != "" || old == null && Buttons.Count >= Most) { Say("saved", "Couldn\u2019t add it"); return; }
            b.Id = old?.Id ?? Convert.ToHexString(RandomNumberGenerator.GetBytes(4)).ToLowerInvariant();
        }
        b.Path = path;
        string name = new string(f[5].Where(c => !char.IsControl(c)).ToArray()).Trim();
        if (name == "") name = Path.GetFileNameWithoutExtension(path);
        b.Name = name.Length > 24 ? name[..24].TrimEnd() : name;
        if (b.Admin && !WithAdmin.Contains(Path.GetExtension(path).ToLowerInvariant())) { Say("saved", "Only scripts can run as admin"); return; }
        if (b.Admin && Fake) { Say("approve"); Thread.Sleep(2000); }
        else if (b.Admin && !IsProtected(b, content))
        {
            Say("approve");
            string why = Protect(b, content);
            if (why != "") { Log.Info($"scripts: {b.Id} not added: {why}"); Say("saved", why); return; }
        }
        bool drop;
        lock (gate)
        {
            int at = Buttons.FindIndex(x => x.Id == b.Id);
            drop = at >= 0 && Buttons[at].Admin && !b.Admin;
            if (at >= 0) Buttons[at] = b; else Buttons.Add(b);
            if (phase.GetValueOrDefault(b.Id) != "run") phase.Remove(b.Id);
            Keep();
        }
        if (drop && !Fake) Unprotect(b.Id);
        Log.Info($"scripts: {b.Id} saved, {Path.GetExtension(path)}{(b.Admin ? ", admin" : "")}");
        send(Latest);
        Say("saved");
    }

    // ---------------- running one ----------------

    static void Set(string id, string what, Action<JsonObject> send)
    {
        lock (gate) { if (what == "") { if (phase.GetValueOrDefault(id) == "run") return; phase.Remove(id); } else phase[id] = what; }
        send(Latest);
    }

    static string Go(Button b, Action<JsonObject> send)
    {
        lock (gate) { if (phase.GetValueOrDefault(b.Id) == "run") return "running"; phase[b.Id] = "run"; }
        send(Latest);
        new Thread(() =>
        {
            string end = "failed";
            var said = new StringBuilder();
            var t = Stopwatch.StartNew();
            try
            {
                if (Fake) { Thread.Sleep(1500); end = "done"; }
                else if (!b.Admin && !File.Exists(b.Path)) end = "gone";
                else if (Programs.Contains(Path.GetExtension(b.Path).ToLowerInvariant()))
                {
                    using var p = Process.Start(new ProcessStartInfo(b.Path) { UseShellExecute = true, WorkingDirectory = Path.GetDirectoryName(b.Path)! });
                    end = "done";
                }
                else
                {
                    var run = b.Admin ? StartAdmin(b) : Start(b.Path);
                    lock (gate) running[b.Id] = run;
                    int code = run.Wait(l => { lock (said) if (said.Length < 256 * 1024) said.Append(l).Append("\r\n"); });
                    end = code == 0 ? "done" : "failed";
                    lock (said) said.Append($"\r\n(exit code {code})\r\n");
                }
            }
            catch (Exception e) { Log.Warn($"scripts: {b.Id}: {e.Message}"); lock (said) said.Append(e.Message).Append("\r\n"); }
            lock (gate) { running.Remove(b.Id); phase[b.Id] = end; }
            Log.Info($"scripts: {b.Id} {end} after {t.Elapsed.TotalSeconds:0.0} s");
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(OutputOf(b.Id))!);
                lock (said) File.WriteAllText(OutputOf(b.Id), said.ToString());
            }
            catch (IOException e) { Log.Warn("scripts: " + e.Message); }
            send(Latest);
            if (end != "done") return;
            Thread.Sleep(2000);
            lock (gate) { if (phase.GetValueOrDefault(b.Id) != "done") return; phase.Remove(b.Id); }
            send(Latest);
        }) { IsBackground = true, Name = "script" }.Start();
        return "ok";
    }

    /// <summary>What runs a script: Windows' own, by its full path; no profile and no AutoRun, which are files and settings any program can write.</summary>
    public static (string exe, string args) With(string file) => Path.GetExtension(file).ToLowerInvariant() == ".ps1"
        ? (Path.Combine(Environment.SystemDirectory, @"WindowsPowerShell\v1.0\powershell.exe"), $"-NoProfile -ExecutionPolicy Bypass -File \"{file}\"")
        : (Path.Combine(Environment.SystemDirectory, "cmd.exe"), $"/d /s /c \"\"{file}\"\"");

    static Run Start(string file)
    {
        var (exe, args) = With(file);
        var p = Process.Start(new ProcessStartInfo(exe, args)
        {
            UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = Path.GetDirectoryName(file)!,
            RedirectStandardInput = true, RedirectStandardOutput = true, RedirectStandardError = true,
            StandardOutputEncoding = Oem, StandardErrorEncoding = Oem,
        }) ?? throw new Exception("it didn't start");
        p.StandardInput.Close();                                 // "pause" goes on by itself: there is no window to press a key in
        return new(line =>
        {
            p.OutputDataReceived += (_, e) => { if (e.Data != null) line(e.Data); };
            p.ErrorDataReceived += (_, e) => { if (e.Data != null) line(e.Data); };
            p.BeginOutputReadLine();
            p.BeginErrorReadLine();
            // not until the output ends: a program the script started keeps that open for as long as it runs
            while (!p.WaitForExit(1000)) { }
            Thread.Sleep(200);
            int code = p.ExitCode;
            p.CancelOutputRead();
            p.CancelErrorRead();
            p.Dispose();
            return code;
        }, () => p.Kill(true));
    }

    public static readonly Encoding Oem = OemEncoding();
    static Encoding OemEncoding()
    {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
        try { return Encoding.GetEncoding((int)GetOEMCP()); } catch (Exception e) when (e is ArgumentException or NotSupportedException) { return new UTF8Encoding(false); }
    }
    [DllImport("kernel32.dll")] static extern uint GetOEMCP();

    static string Open(string what)
    {
        try { using var p = Process.Start(new ProcessStartInfo(what) { UseShellExecute = true }); return "ok"; }
        catch (Exception e) { return "error: " + e.Message; }
    }
}

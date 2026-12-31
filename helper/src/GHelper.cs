using System.Diagnostics;

namespace GpuOrbit;

/// <summary>Talks to G-Helper only through its own user-facing hotkeys (RegisterHotKey, reachable from an
/// unelevated process: tested in phase 1). Never touches its files or settings.</summary>
static class GHelper
{
    const byte VK_F12 = 0x7B, VK_F14 = 0x7D, VK_F15 = 0x7E;

    static Process? Find() => Process.GetProcessesByName("GHelper").FirstOrDefault();

    public static bool Running => Sim.On || Find() != null;

    /// <summary>Neither running nor set up here: there is nothing to start.</summary>
    public static bool Missing => !Running && !File.Exists(GhConfig.PathName);

    /// <summary>The running one's, "" when not known.</summary>
    public static string Version
    {
        get
        {
            if (Sim.On) return "simulated";
            if (version == "" && Environment.TickCount64 >= versionAt)
            {
                versionAt = Environment.TickCount64 + 600_000;
                try
                {
                    using var p = Find();
                    string? exe = ExePath(p?.Id ?? 0);
                    if (exe != null) version = FileVersionInfo.GetVersionInfo(exe).FileVersion ?? "";
                    if (version.EndsWith(".0.0")) version = version[..^4];
                }
                catch (Exception e) { Log.Warn("G-Helper's version: " + e.Message); }
            }
            return version;
        }
    }
    static string version = "";
    static long versionAt;

    [System.Runtime.InteropServices.DllImport("kernel32.dll")] static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [System.Runtime.InteropServices.DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [System.Runtime.InteropServices.DllImport("kernel32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
    static extern bool QueryFullProcessImageNameW(IntPtr h, uint flags, char[] name, ref uint size);
    static string? ExePath(int pid)
    {
        IntPtr h = pid == 0 ? IntPtr.Zero : OpenProcess(0x1000, false, pid);      // QUERY_LIMITED_INFORMATION: allowed for elevated ones
        if (h == IntPtr.Zero) return null;
        try
        {
            var buf = new char[1024];
            uint n = (uint)buf.Length;
            return QueryFullProcessImageNameW(h, 0, buf, ref n) ? new string(buf, 0, (int)n) : null;
        }
        finally { CloseHandle(h); }
    }

    /// <summary>Where to get it.</summary>
    public static string Get()
    {
        try { using var p = Process.Start(new ProcessStartInfo("https://github.com/seerge/g-helper/releases/latest") { UseShellExecute = true }); return "ok"; }
        catch (Exception e) { return "error: " + e.Message; }
    }

    /// <summary>Starts G-Helper through its own logon task. A second instance closes the running one
    /// (its single-instance check), then loads config.json and applies its settings as at login.</summary>
    public static bool RestartViaTask()
    {
        if (Sim.On) return Sim.RestartGHelper();
        string? task = FindTask();
        if (task == null) { Log.Warn("restart: G-Helper's logon task not found"); return false; }
        try
        {
            // The task is still "running" from login and set to ignore a new start, so end that instance
            // first (it's the user's own task: no admin needed), wait for G-Helper to go, then start it.
            int? oldPid = Find()?.Id;
            int endRc = Schtasks($"/end /tn \"{task}\"");
            for (int i = 0; i < 20 && Find() != null; i++) Thread.Sleep(250);
            if (Find() != null) { Log.Warn($"restart: G-Helper still running after /end (rc {endRc})"); return false; }
            int runRc = Schtasks($"/run /tn \"{task}\"");
            for (int i = 0; i < 20 && Find() == null; i++) Thread.Sleep(250);
            var p = Find();
            Log.Info($"restart: G-Helper {oldPid} -> {p?.Id} via task {task} (end rc {endRc}, run rc {runRc})");
            return p != null;
        }
        catch (Exception e) { Log.Warn("restart: " + e.Message); return false; }
    }

    static int Schtasks(string args)
    {
        using var s = Process.Start(new ProcessStartInfo("schtasks.exe", args) { CreateNoWindow = true, UseShellExecute = false });
        if (s == null) return -1;
        s.WaitForExit(8000);
        return s.ExitCode;
    }

    public static string Open()
    {
        if (Sim.On) return "simulated: G-Helper would open";
        var p = Find();
        if (p == null)
        {
            // Start it the way it starts at logon: its own scheduled task (it runs elevated from there).
            string? task = FindTask();
            if (task == null) return "G-Helper isn't running and its logon task wasn't found";
            try
            {
                using var s = Process.Start(new ProcessStartInfo("schtasks.exe", $"/run /tn \"{task}\"")
                { CreateNoWindow = true, UseShellExecute = false });
                s?.WaitForExit(5000);
                Log.Info($"open: started G-Helper via task {task} (rc {s?.ExitCode})");
                return "started";
            }
            catch (Exception e) { return "start failed: " + e.Message; }
        }
        p.Refresh();
        IntPtr h = p.MainWindowHandle;
        if (h != IntPtr.Zero && Win.IsWindowVisible(h))
        {
            // Already shown: the hotkey would toggle it away, so just bring it forward.
            if (Win.IsIconic(h)) Win.ShowWindow(h, 9);     // SW_RESTORE
            Win.SetForegroundWindow(h);
            Log.Info("open: window already visible, brought forward");
            return "raised";
        }
        Win.Chord(VK_F12, Win.VK_CONTROL, Win.VK_SHIFT);        // keybind_app default: Ctrl+Shift+F12
        Log.Info("open: sent Ctrl+Shift+F12");
        return "hotkey";
    }

    /// <summary>G-Helper's own GPU hotkeys: Ctrl+Shift+Alt+F14 Eco, +F15 Standard.</summary>
    public static string SetGpu(string mode)
    {
        if (!Running) return "G-Helper isn't running";
        if (Sim.On) return Sim.SetGpu(mode);
        byte key = mode switch { "eco" => VK_F14, "standard" or "hybrid" => VK_F15, _ => (byte)0 };
        if (key == 0) return "unknown mode " + mode;
        Win.Chord(key, Win.VK_CONTROL, Win.VK_SHIFT, Win.VK_MENU);
        Log.Info($"gpu {mode}: sent Ctrl+Shift+Alt+F{(key == VK_F14 ? 14 : 15)}");
        return "sent";
    }

    /// <summary>G-Helper's profile hotkeys, Ctrl+Shift+Alt and F16 Silent, F17 Balanced, F18 Turbo, F19 and F20 its first two
    /// custom modes, unless its settings say otherwise. A profile picked while the last one is still being applied replaces it.</summary>
    public static string SetProfile(int id, GhConfig cfg)
    {
        if (!Running) return "G-Helper isn't running";
        if (id > 2 && !cfg.Customs().Any(c => c.Id == id)) return "refused: no such profile";
        byte key = cfg.ProfileKey(id);
        if (key == 0) return "refused: G-Helper has no hotkey for it";
        if (Sim.On) return Sim.SetProfile(id);
        var mods = cfg.ProfileModifiers.Select(m => m switch { "win" => (byte)0x5B, "shift" => Win.VK_SHIFT, "control" => Win.VK_CONTROL, "alt" => Win.VK_MENU, _ => (byte)0 }).Where(m => m != 0).ToArray();
        Win.Chord(key, mods);
        Log.Info($"profile {id}: sent {string.Join("+", cfg.ProfileModifiers)}+{(key is >= 0x70 and <= 0x87 ? "F" + (key - 0x6F) : $"0x{key:x2}")}");
        return "sent";
    }

    static string? FindTask()
    {
        try
        {
            using var s = Process.Start(new ProcessStartInfo("schtasks.exe", "/query /fo csv /nh")
            { CreateNoWindow = true, UseShellExecute = false, RedirectStandardOutput = true });
            string outp = s!.StandardOutput.ReadToEnd();
            s.WaitForExit(5000);
            foreach (var line in outp.Split('\n'))
            {
                var name = line.Split(',')[0].Trim().Trim('"').TrimStart('\\');
                if (name.StartsWith("GHelper", StringComparison.OrdinalIgnoreCase)) return name;
            }
        }
        catch { }
        return null;
    }
}

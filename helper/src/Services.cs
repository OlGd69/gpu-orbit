using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace GpuOrbit;

/// <summary>The parts with a switch in the widget's settings, the record that tells the widget what this laptop has,
/// and the text of "Copy diagnostics".</summary>
static class Services
{
    /// <summary>A new install starts with less than one from before these switches, which keeps what it had.</summary>
    public static void Defaults(Store s)
    {
        // before this version it started off on zones and single keys: on there means somebody switched it on
        if (s.Fresh) s.KeyboardSync = Laptop.Keyboard is not ("white" or "firmware");
        s.KeyboardAsked ??= !s.Fresh && s.KeyboardSync && Laptop.Keyboard is "zones" or "keys";
        s.AppUpdates ??= !s.Fresh;
        s.OrbitUpdates ??= true;                                               // only looks; installing takes a click
        s.LinuxSync ??= !s.Fresh;
        s.QueueUltimate ??= !s.Fresh || Laptop.Tested;
    }

    static readonly string[] languages = { "en", "de", "fr", "es", "pt", "zh-Hans", "zh-Hant", "ja", "tr" };
    /// <summary>"auto" or one of the widget's (kLangs in the mod). False: none of these.</summary>
    public static bool SetLanguage(Store s, string code)
    {
        string? n = code == "auto" ? "" : languages.FirstOrDefault(l => l.Equals(code, StringComparison.OrdinalIgnoreCase));
        if (n == null) return false;
        s.Language = n;
        Log.Info("language: " + code);
        s.Save();
        return true;
    }

    /// <summary>False: no such switch.</summary>
    public static bool Set(Store s, string name, bool on)
    {
        switch (name.ToLowerInvariant())
        {
            case "appupdates": s.AppUpdates = on; break;
            case "orbitupdates": s.OrbitUpdates = on; break;
            case "queueultimate": s.QueueUltimate = on; break;
            default: return false;
        }
        Log.Info($"service: {name} {(on ? "on" : "off")}");
        s.Save();
        return true;
    }

    public static JsonObject Device(Engine e)
    {
        var s = e.Store;
        return new JsonObject
        {
            ["t"] = "device",
            ["model"] = Laptop.Model, ["sim"] = Sim.On, ["tested"] = Laptop.Tested,
            ["dgpu"] = Laptop.HasDgpu, ["eco"] = e.HasEco, ["mux"] = e.HasMux,
            ["canQueue"] = e.HasMux && Laptop.MuxWritable, ["queue"] = e.CanQueue,
            ["keyboard"] = Laptop.Keyboard, ["gpu"] = Laptop.HasDgpu ? ShortGpu(DGpu.Name) : "",
            ["charger"] = Laptop.Has("charger", false), ["meter"] = Laptop.Has("meter", false),
            ["limits"] = ChargeLimit.Refused ? "0" : string.Join(",", Laptop.Limits()), ["lang"] = s.Language, ["linux"] = DualBoot.Wanted, ["dual"] = DualBoot.Row, ["linuxEco"] = GpuSync.EcoWaits(Share.Known),
            ["orbitUpdates"] = s.OrbitUpdates == true, ["appUpdates"] = s.AppUpdates == true,
            ["queueUltimate"] = s.QueueUltimate == true,
            ["helper"] = Version, ["ghelper"] = GHelper.Version, ["windows"] = Windows,
        };
    }

    /// <summary>"NVIDIA GeForce RTX 5070 Ti Laptop GPU" to "RTX 5070 Ti".</summary>
    static string ShortGpu(string n) => Regex.Replace(n, @"\b(NVIDIA|GeForce|AMD|Radeon|Laptop GPU|\(TM\))(?=\s|$)", "").Trim() is var s ? Regex.Replace(s, @"\s+", " ") : n;

    // ---------------- build info ----------------

    /// <summary>"0.2.0 (b6a915f)": the commit it was built from comes from the SDK.</summary>
    public static readonly string Version = Built();
    static string Built()
    {
        string v = FileVersionInfo.GetVersionInfo(Environment.ProcessPath ?? "").ProductVersion ?? "?";
        var m = Regex.Match(v, @"^([\d.]+)\+([0-9a-f]{7})");
        return m.Success ? $"{m.Groups[1].Value} ({m.Groups[2].Value})" : v;
    }

    public static readonly string Windows = WindowsBuild();
    static string WindowsBuild()
    {
        try
        {
            using var k = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"SOFTWARE\Microsoft\Windows NT\CurrentVersion");
            string build = k?.GetValue("CurrentBuildNumber") as string ?? "?";
            return $"{(int.TryParse(build, out int n) && n < 22000 ? "10" : "11")} {k?.GetValue("DisplayVersion")} ({build}.{k?.GetValue("UBR")})".Replace("  ", " ");
        }
        catch { return "?"; }
    }

    // ---------------- diagnostics ----------------

    /// <summary>For a bug report: no user name, serial number, battery history or names of apps.</summary>
    public static string Diagnostics(Engine e, BatteryMon battery, string widget)
    {
        var t = new StringBuilder();
        void Line(string name, string what) => t.Append($"{name,-16} {what}\r\n");
        string Yes(bool b) => b ? "yes" : "no";
        t.Append("GPU Orbit diagnostics\r\n\r\n");
        if (Sim.On) Line("SIMULATED", Sim.Name);
        Line("Laptop", Laptop.Model);
        Line("BIOS", Sim.On ? "-" : Laptop.Bios("BIOSVersion"));
        Line("Windows", Windows);
        Line("Widget", widget == "" ? "not connected" : widget);
        Line("Build", Channel.Name);
        Line("Shared with Linux", !Share.There ? "not set up" : Share.Linux is { } them ? $"{them["os"]} {them["orbit"]} {them["state"]}" : "nothing from there yet");
        Line("Helper", Version);
        Line("G-Helper", (GHelper.Version is var g && g != "" ? g : "version unknown") + (GHelper.Running ? ", running" : ", not running"));
        t.Append("\r\n");
        Line("dGPU", $"{Yes(Laptop.HasDgpu)}{(DGpu.Name != "" ? ", " + DGpu.Name : "")}");
        Line("Eco / MUX", $"{Yes(e.HasEco)} / {Yes(e.HasMux)}, {(Laptop.LastRead == "" ? "not asked" : Laptop.LastRead)}");
        Line("Keyboard", Laptop.Keyboard + (AuraHid.Found == "" ? "" : ", " + AuraHid.Found) + (Laptop.LampKeyboard ? ", lamp array: " + (Lamps.Found == "" ? "not asked yet" : Lamps.Found) : ""));
        Line("Charge limits", ChargeLimit.Refused ? "refused by the firmware" : string.Join(" ", Laptop.Limits()));
        Line("Power meter", PackagePower.Source == "" ? "none" : PackagePower.Source);
        Line("Cooling", Cooling.LastRead + (Cooling.Fault == "" ? "" : ", fault: " + Cooling.Fault));
        Line("Own buttons", Scripts.Summary);
        Line("Has worked", string.Join(" ", e.Store.Seen));
        Line("Services", $"keyboard {Yes(e.Store.Lights)}, Orbit updates {Yes(e.Store.OrbitUpdates == true)}, app updates {Yes(e.Store.AppUpdates == true)}, Linux {Yes(DualBoot.Sharing(e.Store))}, queue Ultimate {Yes(e.CanQueue)}");
        t.Append("\r\n");
        Line("State", e.StateRecord().ToJsonString());
        if (battery.Latest is JsonObject b) Line("Battery", b.ToJsonString());
        t.Append("\r\nRecent warnings\r\n");
        foreach (string l in Log.Warnings(25)) t.Append(l).Append("\r\n");
        return Clean(t.ToString());
    }

    /// <summary>Leaves out the user's name, wherever a path or message has it, and which apps were updated.</summary>
    public static string Clean(string s)
    {
        string home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), user = Environment.UserName;
        s = string.Join("\n", s.Split('\n').Where(l => !Regex.IsMatch(l, @" updates: ")));
        if (home.Length > 3) s = s.Replace(home, "%USERPROFILE%", StringComparison.OrdinalIgnoreCase);
        if (user.Length > 2) s = Regex.Replace(s, $@"(?<!\w){Regex.Escape(user)}(?!\w)", "<user>", RegexOptions.IgnoreCase);
        return s;
    }

    [DllImport("user32.dll", SetLastError = true)] static extern bool OpenClipboard(IntPtr w);
    [DllImport("user32.dll")] static extern bool EmptyClipboard();
    [DllImport("user32.dll")] static extern bool CloseClipboard();
    [DllImport("user32.dll", SetLastError = true)] static extern IntPtr SetClipboardData(uint format, IntPtr h);
    [DllImport("kernel32.dll")] static extern IntPtr GlobalAlloc(uint flags, UIntPtr size);
    [DllImport("kernel32.dll")] static extern IntPtr GlobalLock(IntPtr h);
    [DllImport("kernel32.dll")] static extern bool GlobalUnlock(IntPtr h);
    [DllImport("kernel32.dll")] static extern IntPtr GlobalFree(IntPtr h);

    public static bool Copy(string s)
    {
        for (int i = 0; ; i++)                                  // another program may hold it for a moment
        {
            if (OpenClipboard(IntPtr.Zero)) break;
            if (i == 10) return false;
            Thread.Sleep(30);
        }
        try
        {
            IntPtr h = GlobalAlloc(2, (UIntPtr)((s.Length + 1) * 2)), p = GlobalLock(h);
            if (p == IntPtr.Zero) return false;
            Marshal.Copy((s + "\0").ToCharArray(), 0, p, s.Length + 1);
            GlobalUnlock(h);
            EmptyClipboard();
            if (SetClipboardData(13, h) != IntPtr.Zero) return true;
            GlobalFree(h);
            return false;
        }
        finally { CloseClipboard(); }
    }
}

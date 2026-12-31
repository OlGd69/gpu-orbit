using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>
/// A laptop that isn't there: `GpuOrbitHelper --simulate strix` (use `orbit.ps1 simulate strix`). Everything that would read
/// or change this computer asks here instead, so firmware, keyboard, G-Helper, updates and restarts stay out of it, and
/// its files are in a temporary folder. Switches take about as long as on the real thing.
/// Capacity, keyboard and charger watts are from ASUS's spec pages where they give them; the readings are made up.
/// </summary>
static class Sim
{
    public sealed record Spec(string Model, string Gpu, bool Eco, bool Mux, double DesignWh, double Health, double Pct, int Limit,
        string Source, double ChargerW, bool ChargerKnown, bool Meter, double IdleW, int Profile, int KeyColor, bool Auto = false, bool Aura = true, int Backlight = 4);

    public static readonly Dictionary<string, Spec> All = new()
    {
        ["strix"] = new("ROG Strix G16 G614FR", "NVIDIA GeForce RTX 5070 Ti Laptop GPU", true, true, 90, 97.4, 64, 90, "adapter", 280, true, true, 28, 2, 0xff0000, Backlight: 2),
        ["scar"] = new("ROG Strix SCAR 18 G835LX", "NVIDIA GeForce RTX 5090 Laptop GPU", true, true, 90, 96.1, 73, 80, "adapter", 380, true, true, 41, 2, 0xff2a00, Backlight: 3),
        ["tuf"] = new("ASUS TUF Gaming A15 FA507UV", "NVIDIA GeForce RTX 4060 Laptop GPU", true, true, 90, 91.2, 41, 80, "usbc", 100, true, true, 19, 1, 0x00ff66),
        ["g14"] = new("ROG Zephyrus G14 GA401QM", "NVIDIA GeForce RTX 3060 Laptop GPU", true, false, 76, 71.8, 37, 60, "battery", 180, true, true, 11, 0, 0xffffff),
        ["zenbook"] = new("ASUS Zenbook 14 UM3406HA", "", false, false, 75, 98.9, 82, 80, "adapter", 65, false, true, 6, 1, 0xffffff),
        ["z13"] = new("ROG Flow Z13 GZ302EA", "", false, false, 70, 95.3, 55, 100, "adapter", 200, true, true, 17, 1, 0x00ffff),
        ["radeon"] = new("ASUS TUF Gaming A16 FA617XS", "AMD Radeon RX 7600S", true, true, 90, 88.6, 58, 75, "battery", 240, true, false, 13, 1, 0xff8800, true),
    };

    public static readonly string Name = Chosen();
    public static readonly bool On = Name != "";
    public static readonly Spec It = On ? All[Name] : All["strix"];
    public static readonly string Dir = Path.Combine(Path.GetTempPath(), "gpu-orbit-simulated", Name);

    /// <summary>For tests: beside the real helper, on a pipe of its own that no widget listens to.</summary>
    public static readonly string Apart = On && Environment.GetCommandLineArgs().Contains("--apart") ? "-simulated-" + Name : "";

    /// <summary>What a simulated laptop picks as an icon: an orange ring.</summary>
    public static (byte[], int, int) Picture()
    {
        const int s = 96;
        var px = new byte[s * s * 4];
        for (int i = 0; i < s * s; i++)
        {
            double d = Math.Sqrt(Math.Pow(i % s - 47.5, 2) + Math.Pow(i / s - 47.5, 2));
            if (d is < 46 and > 24) { px[i * 4] = 40; px[i * 4 + 1] = 140; px[i * 4 + 2] = 255; px[i * 4 + 3] = 255; }
        }
        return (px, s, s);
    }

    static string Chosen()
    {
        var a = Environment.GetCommandLineArgs();
        int i = Array.IndexOf(a, "--simulate");
        return i > 0 && i + 1 < a.Length && All.ContainsKey(a[i + 1]) ? a[i + 1] : "";
    }

    static readonly object gate = new();
    static readonly Random dice = new(7);
    static int eco, mux = 1, muxNext = -1;
    static string source = "", cooling = "ok";
    static double pct, watts;
    static long pctAt;
    static readonly DateTime started = DateTime.UtcNow;

    /// <summary>A fresh folder with a G-Helper config and a year of battery history.</summary>
    public static void Prepare()
    {
        // without --simulate the paths below are the real ones: G-Helper's settings and its log
        if (!On || !GhConfig.PathName.StartsWith(Dir, StringComparison.OrdinalIgnoreCase) || !GhSetting.LogPath.StartsWith(Dir, StringComparison.OrdinalIgnoreCase)) throw new InvalidOperationException("not a simulated laptop");
        if (Directory.Exists(Dir)) Directory.Delete(Dir, true);
        Directory.CreateDirectory(Dir);
        (source, pct) = (It.Source, It.Pct);
        if (It.Auto && It.Eco) eco = source == "battery" ? 1 : 0;
        SaveConfig(new JsonObject
        {
            ["gpu_mode"] = eco == 1 ? 0 : 1, ["gpu_auto"] = It.Auto ? 1 : 0, ["performance_mode"] = GhMode(It.Profile), ["charge_limit"] = It.Limit,
            // three custom modes on one of them; G-Helper has hotkeys for the first two
            ["mode_base_3"] = Name == "strix" ? 0 : -1, ["mode_name_3"] = "Custom 1", ["mode_base_4"] = Name == "strix" ? 1 : -1, ["mode_name_4"] = "Render overnight, fans up",
            ["mode_base_5"] = Name == "strix" ? 2 : -1, ["mode_name_5"] = "Library",
            ["fn_lock"] = 0, ["aura_mode"] = 0, ["backlight_type"] = It.Backlight, ["aura_color"] = unchecked((int)0xff000000) | It.KeyColor, ["keyboard_brightness"] = 2, ["keyboard_brightness_ac"] = 3,
        });
        File.WriteAllText(GhSetting.LogPath, "");
        var h = new SortedDictionary<string, int> { ["design"] = (int)(It.DesignWh * 1000) };
        for (int m = 12; m >= 0; m--)
        {
            double was = 100 - (100 - It.Health) * (1 - m / 24.0);         // half of the wear in the last year
            h[DateTime.Today.AddDays(-m * 30).ToString("yyyy-MM-dd", CultureInfo.InvariantCulture)] = (int)(It.DesignWh * 10 * was);
        }
        File.WriteAllText(Path.Combine(Dir, "battery-history.json"), JsonSerializer.Serialize(h));
        Log.Info($"simulated laptop: {Name} ({It.Model})");
    }

    static int GhMode(int profile) => profile switch { 0 => 2, 1 => 0, 2 => 1, _ => profile };
    static JsonObject Config() => (JsonObject)JsonNode.Parse(File.ReadAllText(GhConfig.PathName))!;
    static void SaveConfig(JsonObject j)
    {
        File.WriteAllText(GhConfig.PathName + ".tmp", j.ToJsonString());
        File.Move(GhConfig.PathName + ".tmp", GhConfig.PathName, true);
    }
    static void SetConfig(string key, int v) { lock (gate) { var j = Config(); j[key] = v; SaveConfig(j); } }
    static void Later(double s, Action what) => Task.Run(async () =>
    {
        await Task.Delay(TimeSpan.FromSeconds(s));
        try { what(); } catch (Exception e) { Log.Warn("simulated laptop: " + e.Message); }
    });

    // ---------------- firmware ----------------

    /// <summary>As Acpi.Get: negative where the laptop doesn't have it.</summary>
    public static int? Acpi(uint device) => device switch
    {
        GpuOrbit.Acpi.GPUEco => It.Eco ? eco : -65536,
        GpuOrbit.Acpi.GPUMux => It.Mux ? mux : -65536,
        0x00120094 => cooling is "cputemp" or "all" ? -65536 : cooling == "stopped" ? 91 : 52 + dice.Next(9),
        0x00110013 => cooling is "cpufan" or "fans" or "all" ? -65536 : cooling == "stopped" ? 0 : 24 + dice.Next(3),
        0x00110014 => It.Gpu == "" || cooling is "gpufan" or "fans" or "all" ? -65536 : 25 + dice.Next(3),
        0x0012006C => It.ChargerKnown ? (source == "usbc" ? 2 : source == "adapter" ? 1 : 0) : -65536,
        _ => -65536,
    };

    public static int? SetMux(int v) { muxNext = v; Log.Info($"simulated laptop: MUX {v} after the restart"); return It.Mux ? 1 : 0; }

    /// <summary>What the restart would bring, a moment later and without one.</summary>
    public static void Restart() => Later(3, () => { if (muxNext >= 0) (mux, muxNext) = (muxNext, -1); if (mux == 0) eco = 0; });

    // ---------------- dGPU, power, battery ----------------

    /// <summary>Awake for 20 s, asleep for 40, unless it runs the screen.</summary>
    public static DGpu.Reading Dgpu() => It.Gpu == "" || eco == 1 ? new(false, -1)
        : new(true, mux == 0 || (DateTime.UtcNow - started).TotalSeconds % 60 < 20 ? 0 : 3);

    public static bool OnAC => source != "battery";

    public static double? GpuWatts() => 24;
    static double Wobble(double w) => w * (0.94 + dice.NextDouble() * 0.12);
    static double Processor() => It.IdleW * 0.45 * (Config()["performance_mode"]!.GetValue<int>() switch { 1 => 1.8, 2 => 0.7, _ => 1 });
    public static double? Meter() => It.Meter ? Wobble(Processor()) : null;

    /// <summary>mWh and mW (+ charging), moved on since the last call.</summary>
    public static (int full, int now, int rate, bool ac) Battery()
    {
        lock (gate)
        {
            double full = It.DesignWh * It.Health / 100, draw = Processor() + It.IdleW * 0.55 + (Dgpu() is { Present: true, DState: 0 } ? 9 : 0);
            int limit = Config()["charge_limit"]!.GetValue<int>();
            long now = Environment.TickCount64;
            double spare = OnAC ? Math.Min(It.ChargerW - draw, full * 0.9) * (pct < 80 ? 1 : Math.Max(0.12, (100 - pct) / 25)) : -draw;
            if (OnAC && pct >= limit) spare = 0;
            watts = pctAt == 0 ? spare : watts + (spare - watts) * 0.3;
            if (pctAt > 0) pct = Math.Clamp(pct + watts * (now - pctAt) / 3.6e6 / full * 100, 0, 100);
            if (OnAC && spare > 0) pct = Math.Min(pct, limit);
            pctAt = now;
            return ((int)(full * 1000), (int)(full * 10 * pct), spare == 0 ? 0 : (int)(Wobble(watts) * 1000), OnAC);
        }
    }

    // ---------------- G-Helper ----------------

    public static string SetGpu(string mode)
    {
        bool toEco = mode == "eco";
        SetConfig("gpu_auto", 0);
        if (It.Eco) Later(toEco ? 3 : 7, () => { eco = toEco ? 1 : 0; SetConfig("gpu_mode", toEco ? 0 : 1); });
        return "sent";
    }

    static int profileAsks;
    public static string SetProfile(int id)
    {
        int ask = ++profileAsks;             // two in quick succession: the later one counts, whichever timer fires first
        Later(0.9, () => { if (ask == profileAsks) SetConfig("performance_mode", GhMode(id)); });
        return "sent";
    }

    /// <summary>G-Helper starting again: takes the limit its own way and says what it applied.</summary>
    public static bool RestartGHelper()
    {
        Thread.Sleep(2500);
        int n = Config()["charge_limit"]!.GetValue<int>(), fn = Config()["fn_lock"]!.GetValue<int>();
        n = Laptop.Snap(n);
        SetConfig("charge_limit", n);
        File.AppendAllText(GhSetting.LogPath, $"BatteryLimit = {n} : OK\r\n" + (Name == "z13" ? $"FnLock = {fn} : OK\r\n" : "FnLock Support: -65536\r\n"));
        return true;
    }

    /// <summary>"sim plug usbc|adapter|battery" and "sim charge 95", from orbit.ps1 send.</summary>
    /// <summary>A new version of GPU Orbit that isn't there either: `sim update` offers it.</summary>
    public static (string version, string phase) Offer = ("", "");
    public static string Update()
    {
        if (Offer.phase != "ready") return "refused: nothing to put in place";
        void Step(string phase) { Offer.phase = phase; Updates.Publish(); }
        Step("download");
        Later(4, () => Step("apply"));
        Later(8, () => { Offer = ("", ""); Updates.Publish(); WidgetUpdate.Done(true); });
        return "ok";
    }

    public static string Command(string arg)
    {
        var a = arg.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        if (a is ["plug", "usbc" or "adapter" or "battery"])
        {
            lock (gate) source = a[1];
            if (It.Eco && mux == 1 && Config()["gpu_auto"]!.GetValue<int>() == 1)
                Later(3, () => { eco = OnAC ? 0 : 1; SetConfig("gpu_mode", OnAC ? 1 : 0); });
        }
        else if (a is ["charge", var n] && double.TryParse(n, NumberStyles.Float, CultureInfo.InvariantCulture, out double p)) lock (gate) pct = Math.Clamp(p, 0, 100);
        else if (a is ["cooling", "ok" or "cpufan" or "gpufan" or "fans" or "cputemp" or "all" or "stopped"]) cooling = a[1];
        else if (a is ["update"]) { Offer = ("2.0", "ready"); Updates.Publish(); }
        else return "usage: sim plug usbc|adapter|battery, sim charge <percent>, sim cooling cpufan|gpufan|fans|cputemp|all|stopped|ok, or sim update";
        return "ok";
    }
}

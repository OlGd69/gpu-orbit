using System.Text.Json;
using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>G-Helper's config.json, read only, re-read when its mtime changes.</summary>
sealed class GhConfig
{
    public static readonly string PathName = Sim.On ? Path.Combine(Sim.Dir, "config.json") : Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "GHelper", "config.json");

    DateTime stamp;
    public JsonObject? Json { get; private set; }

    public int GpuMode => Int("gpu_mode", 1);          // 0 Eco, 1 Standard, 2 Ultimate (lags the hardware)
    public bool GpuAuto => Int("gpu_auto", 0) == 1;    // Optimized
    public int PerformanceMode => Int("performance_mode", 0);
    public bool FnLock => Int("fn_lock", 0) == 1;       // Fn+Esc: G-Helper toggles it and saves it here

    /// <summary>Ring index: 0 Silent, 1 Balanced, 2 Turbo. Custom modes (>=3) use mode_base_N.</summary>
    public int Profile
    {
        get
        {
            int m = PerformanceMode;
            if (m >= 3) m = Int("mode_base_" + m, 0);
            return m switch { 1 => 2, 2 => 0, _ => 1 };   // G-Helper: 0 Balanced, 1 Turbo, 2 Silent
        }
    }

    /// <summary>Ring index, or a custom mode's own number (3 and up).</summary>
    public int ProfileId => PerformanceMode >= 3 ? PerformanceMode : Profile;

    /// <summary>G-Helper's custom modes: 3..19, there if they have a base. Base is a ring index. Direct: G-Helper has a hotkey for
    /// it, which only its first two do; the others can only be stepped to.</summary>
    public record CustomMode(int Id, int Base, string Name, bool Direct);
    public List<CustomMode> Customs()
    {
        var all = new List<CustomMode>();
        for (int i = 3; i < 20; i++)
            if (Int("mode_base_" + i, -1) is >= 0 and int b)
                all.Add(new(i, b switch { 1 => 2, 2 => 0, _ => 1 }, Text("mode_name_" + i) is { Length: > 0 } n ? n : $"Custom {i - 2}", ProfileKey(i) != 0));
        return all;
    }

    /// <summary>The key G-Helper listens to for a profile, with ProfileModifiers. 0: none.</summary>
    public byte ProfileKey(int id)
    {
        var (mode, usual) = id switch { 0 => (2, 0x7F), 1 => (0, 0x80), 2 => (1, 0x81), 3 => (3, 0x82), 4 => (4, 0x83), _ => (-1, 0) };     // F16..F20
        return mode < 0 ? (byte)0 : Int("keybind_profile_" + mode, usual) is > 0 and < 255 and int k ? (byte)k : (byte)0;
    }
    public string[] ProfileModifiers => Text("modifier_keybind_alt") is { Length: > 0 } s && !string.IsNullOrWhiteSpace(s) ? s.ToLowerInvariant().Split('-') : new[] { "control", "shift", "alt" };

    string Text(string key) => Json?[key] is JsonValue v && v.TryGetValue(out string? s) ? s : "";

    public string AuraColor
    {
        get
        {
            if (Json?["aura_color"] is JsonValue v && v.TryGetValue(out long c)) return (c & 0xFFFFFF).ToString("x6");
            return "ffffff";
        }
    }
    public int AuraMode => Int("aura_mode", 0);
    public int AuraSpeed => Int("aura_speed", 1);
    public string AuraColor2
    {
        get
        {
            if (Json?["aura_color2"] is JsonValue v && v.TryGetValue(out long c)) return (c & 0xFFFFFF).ToString("x6");
            return "000000";
        }
    }
    /// <summary>The colours of G-Helper's Custom mode, a hex ARGB per LED; the rest get the main colour.</summary>
    public string[] KeyColors(int n)
    {
        var a = (Json?["aura_keys"] is JsonValue v && v.TryGetValue(out string? s) ? s : "").Split(',');
        return Enumerable.Range(0, n).Select(i => i < a.Length && int.TryParse(a[i], System.Globalization.NumberStyles.HexNumber, null, out int c)
            ? (c & 0xFFFFFF).ToString("x6") : AuraColor).ToArray();
    }
    /// <summary>0 off .. 3 high, for the current power source.</summary>
    public int KeyboardBrightness(bool ac)
    {
        if (ac && Json?["keyboard_brightness_ac"] is JsonValue) return Int("keyboard_brightness_ac", 3);
        return Int("keyboard_brightness", 3);
    }

    public int Int(string key, int fallback)
    {
        try
        {
            if (Json?[key] is JsonValue v)
            {
                if (v.TryGetValue(out int i)) return i;
                if (v.TryGetValue(out long l)) return (int)l;
                if (v.TryGetValue(out string? s) && int.TryParse(s, out i)) return i;
            }
        }
        catch { }
        return fallback;
    }

    // While the file can't be read the last values stay; before a first read they would all be made-up defaults.
    DateTime? failingSince;
    public bool Failing => failingSince != null;
    /// <summary>Never read, or not for 15 s: what we have can't be trusted.</summary>
    public bool Unreadable => failingSince is DateTime t && (Json == null || (DateTime.UtcNow - t).TotalSeconds >= 15);

    void Failed(string why)
    {
        if (failingSince != null) return;
        failingSince = DateTime.UtcNow;
        Log.Warn("config read: " + why);
    }

    /// <summary>Returns true when the file was (re)loaded.</summary>
    public bool Refresh()
    {
        try
        {
            var t = File.GetLastWriteTimeUtc(PathName);
            if (t == stamp && Json != null) { failingSince = null; return false; }
            // G-Helper may be mid-write: read with sharing, retry once on a parse error.
            for (int i = 0; i < 2; i++)
            {
                try
                {
                    using var fs = new FileStream(PathName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                    Json = JsonNode.Parse(fs) as JsonObject ?? throw new JsonException("not an object");
                    stamp = t;
                    failingSince = null;
                    return true;
                }
                catch (JsonException) { Thread.Sleep(50); }
            }
            Failed("not valid JSON");
        }
        catch (Exception e) { Failed(e.Message); }
        return false;
    }
}

/// <summary>GPU Orbit's own persisted settings and state (%LOCALAPPDATA%\gpu-orbit\state.json).</summary>
sealed class Store
{
    static readonly string file = Path.Combine(Log.Dir, "state.json");

    public bool KeyboardSync { get; set; } = true;
    /// <summary>Somebody has used that switch, so it counts on a keyboard nobody has tried too (Laptop.LightsUntried). null: from before this.</summary>
    public bool? KeyboardAsked { get; set; }
    [System.Text.Json.Serialization.JsonIgnore] public bool Lights => KeyboardSync && (KeyboardAsked == true || !Laptop.LightsUntried);
    public bool DgpuKeyboard { get; set; } = true;
    /// <summary>Mode queued for the next boot when we last ran ("" none), like Plasma's lastPending.</summary>
    public string LastPending { get; set; } = "";
    /// <summary>Last running mode we saw, to play "applied" after a G-Helper Ultimate switch (immediate reboot).</summary>
    public string LastMode { get; set; } = "";
    /// <summary>MUX value asked for at the next boot (0/1), or -1. Only a record: see Engine.CommitMux for the write.</summary>
    public int MuxQueued { get; set; } = -1;
    /// <summary>The boot it was asked in (Boot.Id): still waiting in a later one means it didn't happen.</summary>
    public string QueuedBoot { get; set; } = "";
    /// <summary>What we last wrote to the MUX and haven't seen applied or taken back, or -1 (reads return the booted value).</summary>
    public int MuxWritten { get; set; } = -1;
    /// <summary>GPU Orbit's own Optimized: Standard on AC, Eco on battery, through G-Helper's GPU hotkeys.</summary>
    public bool Optimized { get; set; }
    /// <summary>Eco picked while booted in Ultimate: MUX=1 is queued, and Eco is switched on after the reboot.</summary>
    public bool EcoAfterBoot { get; set; }
    /// <summary>"Charge to 100 % once": the limit to put back when the battery is full (0 = not active).</summary>
    public int OnceRestore { get; set; }
    /// <summary>The last change to the charge limit shared with Fedora that is in force here (see LimitSync).</summary>
    public int LimitSeen { get; set; }
    /// <summary>The GPU mode picked last on either system ("eco", "hybrid", or "" none), and the number of that change (see GpuSync).</summary>
    public string GpuPick { get; set; } = "";
    public int GpuRev { get; set; }
    /// <summary>Watts of the laptop without its processor and dGPU, learned on battery (see LaptopDraw).</summary>
    public double RestWatts { get; set; }

    // ---- the settings window's services (see Services.Defaults for what a new install starts with) ----
    public bool? AppUpdates { get; set; }
    /// <summary>Ask GitHub once a day for a new version of GPU Orbit itself.</summary>
    public bool? OrbitUpdates { get; set; }
    /// <summary>One charge limit and battery history with the Plasma version on the same laptop.</summary>
    public bool? LinuxSync { get; set; }
    /// <summary>Queue Ultimate for the next restart: a firmware write, made as Windows restarts.</summary>
    public bool? QueueUltimate { get; set; }
    /// <summary>The widget's language, picked in its settings or in the setup; "" the same as Windows.</summary>
    public string Language { get; set; } = "";
    /// <summary>What has worked on this laptop (see Laptop.Has).</summary>
    public string[] Seen { get; set; } = Array.Empty<string>();
    /// <summary>There was no state.json: the first start here.</summary>
    [System.Text.Json.Serialization.JsonIgnore] public bool Fresh { get; private set; }

    public static Store Load()
    {
        try
        {
            if (File.Exists(file)) return JsonSerializer.Deserialize<Store>(File.ReadAllText(file)) ?? new Store();
        }
        catch (Exception e) { Log.Warn("state.json: " + e.Message); return new Store(); }
        return new Store { Fresh = true };
    }

    public bool Save()
    {
        try
        {
            Directory.CreateDirectory(Log.Dir);
            var tmp = file + ".tmp";
            File.WriteAllText(tmp, JsonSerializer.Serialize(this, new JsonSerializerOptions { WriteIndented = true }));
            File.Move(tmp, file, true);
            return true;
        }
        catch (Exception e) { Log.Warn("state.json save: " + e.Message); return false; }
    }
}

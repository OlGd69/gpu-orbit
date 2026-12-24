using System.Text.RegularExpressions;

namespace GpuOrbit;

/// <summary>
/// What this laptop has. Found by reading the hardware; the model name only decides what can't be asked:
/// which keyboards are white or have zones, which limits G-Helper takes, which switches belong to a dGPU that isn't there.
/// "Never worked here" means the laptop doesn't have it. "Worked before, not now" is a fault. Store.Seen tells them apart.
/// </summary>
static class Laptop
{
    /// <summary>"ROG Zephyrus G14 GA403WR": the firmware's product name, without the repeat after the underscore.</summary>
    public static readonly string Model = Sim.On ? Sim.It.Model : Clean(Bios("SystemProductName"));
    public static string Bios(string value)
    {
        try
        {
            using var k = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"HARDWARE\DESCRIPTION\System\BIOS");
            return (k?.GetValue(value) as string ?? "").Trim();
        }
        catch { return ""; }
    }
    static string Clean(string s) => s.LastIndexOf('_') is > 0 and var i ? s[..i] : s;

    static bool Is(params string[] parts) => parts.Any(p => Model.Contains(p, StringComparison.OrdinalIgnoreCase));

    static readonly bool tuf = Is("TUF", "TX Gaming", "TX Air");
    static readonly bool vivo = Is("Vivobook", "Zenbook", "ProArt", "ExpertBook", " V16", "ASUSLaptop");

    /// <summary>Everything, the queued Ultimate included, was tried on one of these.</summary>
    public static readonly bool Tested = Is("GA403W");

    // the firmware has a dGPU's switches, but there is no dGPU
    static readonly bool noDgpu = Is("GZ302", "UX540", "UX5606", "M560", "FA401EA", "HN7306EA");

    /// <summary>
    /// rgb: one colour for all keys. zones: four parts with a colour each, or a Strix or Scar that hasn't said which it is.
    /// keys: a colour per key. white: one fixed colour, so no animations.
    /// firmware: colour set through ACPI, which would be a firmware write, so it's left alone. none: no keyboard found.
    /// </summary>
    public static string Keyboard
    {
        get
        {
            if (tuf || vivo) return "firmware";
            if (!found && Environment.TickCount64 >= lookAt)
            {
                lookAt = Environment.TickCount64 + 10_000;             // at sign-in it may not be there yet
                found = AuraHid.Exists();
            }
            if (!found && !Has("aura", false)) return "none";
            Has("aura", true);
            gh.Refresh();
            if (Is("GA401", "X13", "GZ301VIC", "GA502IU") || gh.Int("no_rgb", 0) == 1) return "white";
            // G-Helper asks the keyboard at its start and keeps the answer
            return gh.Int("backlight_type", 0) switch { 2 => "zones", 3 => "keys", 4 => "rgb", _ => Is("Strix", "Scar", "G703G") ? "zones" : "rgb" };
        }
    }
    static readonly GhConfig gh = new();
    /// <summary>Strix and SCAR from 2024 on: lit through a LampArray (G-Helper's IsLampArray, without the Zephyrus, which take the older packets).</summary>
    public static readonly bool LampKeyboard = Is("G614", "G615", "G634", "G635", "G814", "G815", "G834", "G835");
    /// <summary>Key animations nobody has tried on a real keyboard yet. Off until they are switched on.</summary>
    public static bool LightsUntried => Keyboard is "zones" or "keys" || LampKeyboard;
    /// <summary>Whether its colours can be animated at all.</summary>
    public static bool Animates => Keyboard is "rgb" or "zones" or "keys";
    static bool found;
    static long lookAt;

    /// <summary>G-Helper turns limits over 80 into 80 or 100 on these, and lets 60 to 80 through.</summary>
    public static readonly bool Limits6080 =
        Is("GU405", "GU606", "H760", "GA403", "GU605", "GA605", "GA503R") || (tuf && !Is("FX507Z", "FA617", "FA607", "FX607"));
    /// <summary>What G-Helper would make of this limit.</summary>
    public static int Snap(int n) => !Limits6080 ? n : n > 85 ? 100 : n >= 80 ? 80 : Math.Max(n, 60);
    /// <summary>Where the slider stops. On those only 80 and 100 are sure to hold (the tested G14 takes no others), so no finer
    /// ones are offered; the rest take whatever G-Helper sends.</summary>
    public static int[] Limits() => Limits6080 ? new[] { 80, 100 } : Enumerable.Range(8, 13).Select(i => i * 5).ToArray();

    // ---------------- what has worked here ----------------

    public static Store? Store;
    static readonly HashSet<string> session = new();

    /// <summary>works: it does right now, and that is remembered. Returns whether it ever did.</summary>
    public static bool Has(string what, bool works)
    {
        lock (session)
        {
            if (session.Contains(what)) return true;
            bool before = Store?.Seen.Contains(what) == true;
            if (!works && !before) return false;
            session.Add(what);
            if (!before && Store != null)
            {
                Store.Seen = Store.Seen.Append(what).Order().ToArray();
                Store.Save();
                Log.Info($"laptop: has {what}");
            }
            return true;
        }
    }

    // ---------------- the GPU switches ----------------

    /// <summary>Ok false: a switch this laptop has can't be read now. Without a switch, its value is the usual one (Eco 0, MUX 1).</summary>
    public readonly record struct Switches(bool Ok, bool HasEco, bool HasMux, int Eco, int Mux);

    // Vivobook, Zenbook and ProArt answer on their own ids
    const uint EcoVivo = 0x00090120, MuxVivo = 0x00090026;
    static uint ecoId, muxId;

    static int? Ask(ref uint id, uint first, uint second)
    {
        if (id != 0) return Acpi.Get(id);
        int? v = Acpi.Get(first);
        if (v is null) return null;
        if (v >= 0) { id = first; return v; }
        int? w = Acpi.Get(second);
        if (w >= 0) { id = second; return w; }
        return v;
    }

    public static Switches Read()
    {
        if (noDgpu) { LastRead = "not asked"; return new(true, false, false, 0, 1); }
        int? eco = Ask(ref ecoId, Acpi.GPUEco, EcoVivo), mux = Ask(ref muxId, Acpi.GPUMux, MuxVivo);
        bool hasEco = Has("eco", eco >= 0), hasMux = Has("mux", mux >= 0);
        // some have the switches and no dGPU: one has to have been there, or be off or running the screen
        HasDgpu = Has("dgpu", DGpu.Id != null || eco == 1 || mux == 0);
        bool ok = eco != null && mux != null && (eco >= 0 || !hasEco) && (mux >= 0 || !hasMux);
        LastRead = $"eco={eco?.ToString() ?? "no answer"}, mux={mux?.ToString() ?? "no answer"}";
        if (!HasDgpu) (hasEco, hasMux) = (false, false);
        return new(ok, hasEco, hasMux, hasEco && eco >= 0 ? eco.Value : 0, hasMux && mux >= 0 ? mux.Value : 1);
    }
    public static string LastRead { get; private set; } = "";

    /// <summary>The one MUX that may be written: not the Vivobook family's.</summary>
    public static bool MuxWritable => muxId == Acpi.GPUMux;

    /// <summary>As of the last Read.</summary>
    public static bool HasDgpu { get; private set; }

    public static void Restarted() { lock (session) session.Clear(); ecoId = muxId = 0; found = false; lookAt = 0; }   // for tests
}

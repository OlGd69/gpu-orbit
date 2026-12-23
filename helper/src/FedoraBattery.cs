using System.Globalization;
using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>
/// What Fedora has learned about the battery, read as the helper starts (Fedora can't write while Windows runs). It comes over the
/// EFI partition (Share). Until Fedora uses that too, from the files it leaves in our folder on C:, where each system writes only its own:
///   battery-history.json / battery-curve.json                ours, read by Fedora
///   battery-history-fedora.json / battery-curve-fedora.json  Fedora's, in its battery.py's own format
/// </summary>
static class FedoraBattery
{
    public static string HistoryFile = Path.Combine(Log.Dir, "battery-history-fedora.json");
    public static string CurveFile = Path.Combine(Log.Dir, "battery-curve-fedora.json");

    /// <summary>Adds the days only Fedora saw: {"2026-12-20": 61800, ..., "design": 73000} (mWh). Returns how many.</summary>
    public static int AddDays(SortedDictionary<DateTime, int> history, int design)
    {
        int n = 0;
        if (Read("history", HistoryFile) is not { } j) return 0;
        foreach (var (k, v) in j)
        {
            if (!DateTime.TryParseExact(k, "yyyy-MM-dd", CultureInfo.InvariantCulture, DateTimeStyles.None, out var day) || day > DateTime.Today) continue;
            if (v is not JsonValue x || !x.TryGetValue(out double mwh) || mwh < 1000 || mwh > 200_000) continue;
            if (design > 0 && (mwh < design * 0.2 || mwh > design * 1.3)) continue;      // not this battery, or a bad reading
            if (history.TryAdd(day, (int)Math.Round(mwh))) n++;
        }
        return n;
    }

    /// <summary>Charging speeds for percents we haven't learned: {"charge": {"adapter": {"62": [48.1, 120]}}}. They
    /// count as lightly learned, so our own readings soon take over. Returns how many.</summary>
    public static int AddSpeeds(Func<string, int, bool> known, Action<string, int, double, int> add)
    {
        int n = 0;
        if (Read("charge", CurveFile) is not { } charge) return 0;
        foreach (string source in new[] { "adapter", "usbc" })
        {
            if (charge[source] is not JsonObject speeds) continue;
            foreach (var (k, v) in speeds)
            {
                if (!int.TryParse(k, out int pct) || pct is < 0 or > 100 || v is not JsonArray { Count: 2 } a) continue;
                if (a[0] is not JsonValue w0 || !w0.TryGetValue(out double w) || a[1] is not JsonValue n0 || !n0.TryGetValue(out double seen)) continue;
                if (w is < 0.3 or > 250 || seen < 3 || known(source, pct)) continue;
                add(source, pct, w, (int)Math.Min(seen, 10));
                n++;
            }
        }
        return n;
    }

    static JsonObject? Read(string part, string file)
    {
        if (Laptop.Store is { } s && !DualBoot.Sharing(s)) return null;
        if (Share.Linux?[part] is JsonObject { Count: > 0 } o) return o;
        try
        {
            var j = File.Exists(file) ? JsonNode.Parse(File.ReadAllText(file)) as JsonObject : null;
            return part == "charge" ? j?["charge"] as JsonObject : j;
        }
        catch (Exception e) { Log.Warn($"{Path.GetFileName(file)}: {e.Message}"); return null; }
    }
}

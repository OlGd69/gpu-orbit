using System.Text.Json;

namespace GpuOrbit;

/// <summary>
/// Charge direction, time left and the USB-C rating: a port of the Fedora battery.py (Plasma v1.39-1.58).
///
/// Direction: on a weak Type-C charger the firmware can say "charging" while the battery drains, so the
/// stored energy over the last ~20 s sets the sign; the reported rate only decides until there is history.
///
/// Charging time: Li-ion takes near-constant power to ~80 %, then tapers, so "Wh left / W now" is badly
/// optimistic near the top. The charging power at each percent is learned per source (battery-curve.json)
/// and summed percent by percent to the limit, scaled by how this charge compares with it right now.
/// Percents not learned yet use nearby learned ones, or a typical taper.
/// Discharging time: energy used over the last 2-15 min, blended with the 1-min average early on and
/// 20 % of the long-run average on battery. Hysteresis keeps the shown time still.
///
/// Rating: Fedora rates a USB-C charger by the wattage it advertises. Windows gives apps no supported way
/// to read that, so here it is what the battery experiences (see Rate).
/// </summary>
sealed class BatteryTime
{
    public sealed class Bucket { public double W { get; set; } public int N { get; set; } }
    public sealed class Curve
    {
        public Dictionary<string, SortedDictionary<int, Bucket>> Charge { get; set; } = new();
        public double Discharge { get; set; }
    }

    static readonly string curvePath = Path.Combine(Log.Dir, "battery-curve.json");
    const double SlowW = 15;                             // below this, under 80 %, charging counts as slow

    readonly Curve curve;
    readonly Queue<(double t, double wh)> dir = new();    // last ~20 s, for the direction
    readonly List<(double t, double wh)> window = new();  // last 15 min, for the discharge rate
    double slow = double.NaN;                             // ~1 min average of the rate (W, + charging)
    double flowSince, savedAt, shownAt;
    int savedPct = -1, shown = -1, herePct = -1;
    double? here;                                         // the learned power at this percent, before this charge touched it
    string lastFlow = "", shownFlow = "", lastSource = "";

    public BatteryTime() => curve = Load();

    public void FromFedora()
    {
        int n = FedoraBattery.AddSpeeds(
            (source, pct) => curve.Charge.TryGetValue(source, out var b) && b.TryGetValue(pct, out var x) && x.N >= 3,
            (source, pct, w, seen) =>
            {
                if (!curve.Charge.TryGetValue(source, out var b)) curve.Charge[source] = b = new();
                b[pct] = new Bucket { W = w, N = seen };
            });
        if (n > 0) Log.Info($"charging speeds: {n} from Fedora");
    }

    /// <summary>{"adapter": {"62": [48.1, 120]}}: watts, and how often seen.</summary>
    public System.Text.Json.Nodes.JsonObject ForFedora()
    {
        var o = new System.Text.Json.Nodes.JsonObject();
        foreach (var (source, speeds) in curve.Charge)
        {
            var s = new System.Text.Json.Nodes.JsonObject();
            foreach (var (pct, b) in speeds) if (b.N >= 3) s[pct.ToString()] = new System.Text.Json.Nodes.JsonArray(Math.Round(b.W, 1), Math.Min(b.N, 10));      // counts past 10 change nothing there, but would be news each time
            o[source] = s;
        }
        return o;
    }

    static Curve Load()
    {
        try
        {
            if (File.Exists(curvePath)) return JsonSerializer.Deserialize<Curve>(File.ReadAllText(curvePath)) ?? new Curve();
        }
        catch (Exception e) { Log.Warn("battery-curve.json: " + e.Message); }
        return new Curve();
    }

    void Save()
    {
        try
        {
            string tmp = curvePath + ".tmp";
            File.WriteAllText(tmp, JsonSerializer.Serialize(curve));
            File.Move(tmp, curvePath, true);
        }
        catch (Exception e) { Log.Warn("battery-curve.json: " + e.Message); }
    }

    /// <summary>The rate (W) with its sign taken from the stored energy where that is clear.</summary>
    public double Signed(double t, double w, double nowWh)
    {
        // a gap (sleep, a stall) says nothing about the last 20 s
        if (dir.Count > 0 && t - dir.Last().t > 10) dir.Clear();
        while (dir.Count > 0 && t - dir.Peek().t > 20) dir.Dequeue();
        dir.Enqueue((t, nowWh));
        var first = dir.Peek();
        if (t - first.t < 6 || Math.Abs(w) <= 0.3) return w;
        double trend = (nowWh - first.wh) / ((t - first.t) / 3600);   // W, + charging
        return Math.Abs(trend) < 1 ? w : trend > 0 ? Math.Abs(w) : -Math.Abs(w);
    }

    static double Taper(double p) => p < 80 ? 1 : 1 - 0.65 * (p - 80) / 20;

    static double? CurveAt(SortedDictionary<int, Bucket> buckets, int p)
    {
        (int p, double w)? lo = null, hi = null;
        foreach (var (k, b) in buckets)
        {
            if (b.N < 3) continue;
            if (k <= p) lo = (k, b.W);
            if (k >= p && hi == null) hi = (k, b.W);
        }
        if (lo is { } a && hi is { } c)
        {
            if (c.p - a.p > 12) return null;             // too far apart to trust a straight line
            return c.p == a.p ? a.w : a.w + (c.w - a.w) * (p - a.p) / (c.p - a.p);
        }
        if ((lo ?? hi) is not { } near || Math.Abs(near.p - p) > 3) return null;
        return near.w * Taper(p) / Taper(near.p);         // just past the learned range: the typical taper
    }

    static double ChargeMinutes(SortedDictionary<int, Bucket> buckets, double pct, double limit, double fullWh, double slow, double? here)
    {
        if (fullWh <= 0 || slow <= 0.3 || pct >= limit) return -1;
        double k = here is double h ? Math.Clamp(slow / h, 0.6, 1.6) : 1;
        double hours = 0, p = pct;
        while (p < limit - 1e-6)
        {
            double step = Math.Min(limit, Math.Floor(p) + 1) - p;
            double w = CurveAt(buckets, (int)p) is double learned ? learned * k : slow * Taper(p) / Taper(pct);
            hours += fullWh * step / 100 / Math.Max(0.5, w);
            p += step;
        }
        return hours * 60;
    }

    double DischargeRate(double t, double nowWh)
    {
        window.RemoveAll(x => t - x.t > 900);
        if (window.Count == 0 || t - window[^1].t >= 20) window.Add((t, nowWh));
        double used = slow < 0 ? -slow : 0;
        var (t0, wh0) = window[0];
        double span = t - t0;
        if (span >= 120 && wh0 > nowWh)
        {
            double a = Math.Min(1, span / 600);           // trust the window more as it grows to 10 min
            used = used * (1 - a) + (wh0 - nowWh) / (span / 3600) * a;
        }
        return curve.Discharge > 0.5 ? used * 0.8 + curve.Discharge * 0.2 : used;
    }

    /// <summary>Minutes to the limit (charging) or to empty (discharging), or -1. Call once per reading.</summary>
    public int Minutes(double t, double w, string flow, string source, double pct, double limit, double fullWh, double nowWh)
    {
        slow = double.IsNaN(slow) || (slow > 0) != (w > 0) ? w : slow + (w - slow) * 0.06;
        if (flow != lastFlow || source != lastSource) { window.Clear(); flowSince = t; herePct = -1; }
        lastFlow = flow;
        lastSource = source;

        double m = -1;
        if (flow == "discharging" && slow < -0.3)
        {
            double used = DischargeRate(t, nowWh);
            if (used > 0.3) m = nowWh / used * 60;
            // long-run average, on battery only (~30 min time constant): a weak charger isn't typical use
            if (source == "battery")
                curve.Discharge = curve.Discharge <= 0 ? -slow : curve.Discharge + (-slow - curve.Discharge) * 0.0011;
        }
        else if (flow == "charging" && slow > 0.3)
        {
            if (!curve.Charge.TryGetValue(source, out var buckets)) curve.Charge[source] = buckets = new();
            // Compare with the curve as it was when this percent began. Learning runs on the same reading, so
            // comparing with the live value let a slow charge pull its own yardstick down (Fedora had this).
            if ((int)pct != herePct) { herePct = (int)pct; here = CurveAt(buckets, herePct); }
            if (w > 0.3 && pct < limit - 0.5)
            {
                if (!buckets.TryGetValue((int)pct, out var b)) buckets[(int)pct] = b = new Bucket { W = w };
                b.W += (w - b.W) * (b.N < 20 ? 0.25 : 0.05);
                b.N = Math.Min(b.N + 1, 1000);
            }
            m = ChargeMinutes(buckets, pct, Math.Min(limit, 100), fullWh, slow, here);
        }
        if (flow is "charging" or "discharging" && (t - savedAt > 120 || (int)pct != savedPct))
        {
            Save();
            savedAt = t;
            savedPct = (int)pct;
        }

        int minutes = m < 0 ? -1 : (int)Math.Round(Math.Min(m, 6000));
        // whole minutes under an hour, 5-minute steps above
        if (minutes > 60) minutes = (int)Math.Round(minutes / 5.0) * 5;
        // keep the shown time unless the flow changed, it moved by more than 10 % (at least 3 min; 1 min under
        // 10 min), or a minute has passed and it's off by 2 min or more
        if (minutes >= 0 && shown >= 0 && shownFlow == flow)
        {
            int diff = Math.Abs(minutes - shown);
            bool big = diff >= (shown < 10 ? 1 : Math.Max(3, shown * 0.1));
            if (!big && !(t - shownAt >= 60 && diff >= 2)) minutes = shown;
        }
        if (minutes != shown || flow != shownFlow) { shown = minutes; shownFlow = flow; shownAt = t; }
        return minutes;
    }

    /// <summary>
    /// "Best" on the barrel adapter. On USB-C, what the battery gets: "Not charging" when plugged in and still
    /// draining (Windows' own definition of an inadequate supply), "Slow" / "Good" by the ~1 min average
    /// charging power, but only below 80 % and clear of the limit, where the battery would take more if it
    /// were offered. Otherwise "" (holding, tapering, or the first 20 s): there is nothing honest to say.
    /// Call after Minutes.
    /// </summary>
    public string Rate(double t, string flow, string source, double pct, double limit)
    {
        if (source == "adapter") return flow == "discharging" ? "" : "Best";
        if (source != "usbc") return "";
        if (flow == "discharging") return "Not charging";
        if (flow != "charging" || pct >= Math.Min(80, limit - 1) || t - flowSince < 20) return "";
        return slow < SlowW ? "Slow" : "Good";
    }
}

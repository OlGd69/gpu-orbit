using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Xml;

namespace GpuOrbit;

/// <summary>
/// Battery health and power flow, all read-only and without admin:
///  - live: CallNtPowerInformation(SystemBatteryState): full-charge capacity, remaining, rate (mW, + charging),
///    AC online (cheap, every 2 s);
///  - charger: ATKACPI DSTS ChargerMode 0x0012006C (G-Helper's ReadPowerSource: 2 = USB-C, else barrel);
///  - design capacity + capacity history: Windows' battery report (`powercfg /batteryreport /xml`, runs as the
///    user), refreshed once a day, merged with our own daily samples (battery-history.json);
///  - charge limit: G-Helper's config "charge_limit" (read only).
/// Rating: linear trend of full-charge capacity over the last year (or what history there is), as % of
/// design capacity per year.
/// </summary>
sealed class BatteryMon
{
    const uint ChargerMode = 0x0012006C;
    static readonly string reportPath = Path.Combine(Log.Dir, "battery-report.xml");
    static readonly string historyPath = Path.Combine(Log.Dir, "battery-history.json");

    [StructLayout(LayoutKind.Sequential)]
    struct SYSTEM_BATTERY_STATE
    {
        public byte AcOnLine, BatteryPresent, Charging, Discharging, Spare1, Spare2, Spare3, Tag;
        public uint MaxCapacity, RemainingCapacity;
        public int Rate;
        public uint EstimatedTime, DefaultAlert1, DefaultAlert2;
    }
    [DllImport("powrprof.dll")]
    static extern uint CallNtPowerInformation(int level, IntPtr inBuf, uint inLen, out SYSTEM_BATTERY_STATE outBuf, uint outLen);

    static uint State(out SYSTEM_BATTERY_STATE s)
    {
        if (!Sim.On) return CallNtPowerInformation(5, IntPtr.Zero, 0, out s, (uint)Marshal.SizeOf<SYSTEM_BATTERY_STATE>());
        var b = Sim.Battery();
        s = new SYSTEM_BATTERY_STATE
        {
            BatteryPresent = 1, AcOnLine = (byte)(b.ac ? 1 : 0), Charging = (byte)(b.rate > 0 ? 1 : 0), Discharging = (byte)(b.rate < 0 ? 1 : 0),
            MaxCapacity = (uint)b.full, RemainingCapacity = (uint)b.now, Rate = b.rate,
        };
        return 0;
    }

    readonly GhConfig cfg;
    readonly Store store;
    double rateEma = double.NaN;
    readonly BatteryTime time = new();
    DateTime usbcLogAt = DateTime.MinValue;
    int designMwh;                                       // from the report
    SortedDictionary<DateTime, int> history = new();     // day -> full-charge capacity (mWh)
    DateTime reportAt = DateTime.MinValue;
    bool reportRunning;
    string lastJson = "";
    JsonObject? last;

    public BatteryMon(GhConfig cfg, Store store)
    {
        this.cfg = cfg;
        this.store = store;
        laptop = new LaptopDraw(Sim.On && store.RestWatts <= 0 ? 8 : store.RestWatts) { Learned = w =>
        {
            if (Math.Abs(w - store.RestWatts) < 0.3) return;
            if (store.RestWatts <= 0) Log.Info($"draw: the laptop without its processor takes {w:0.0} W");
            store.RestWatts = Math.Round(w, 2);
            store.Save();
        } };
        LoadHistory();
        FromFedora();
    }

    /// <summary>At the start, and when its part arrives (Share).</summary>
    public void FromFedora()
    {
        int days;
        lock (this) days = FedoraBattery.AddDays(history, designMwh);
        if (days > 0) { Log.Info($"battery history: {days} days from Fedora"); SaveHistory(); }
        time.FromFedora();
    }

    /// <summary>For Fedora: the days' capacities and the learned charging speeds.</summary>
    public (JsonObject history, JsonObject charge) ForFedora()
    {
        var h = new JsonObject();
        lock (this) foreach (var (k, v) in history) h[k.ToString("yyyy-MM-dd")] = v;
        if (designMwh > 0) h["design"] = designMwh;
        return (h, time.ForFedora());
    }

    public JsonObject? Latest => last;

    // Readings that can't be had: a dud value in the menu and a line in its actions bar. Only after 15 s without one:
    // a single failed read is common and means nothing.
    readonly Dictionary<string, double> failingSince = new();
    readonly SortedSet<string> faults = new();
    double metersAt;
    readonly LaptopDraw laptop;
    volatile bool retry;
    bool drawing;

    /// <summary>The menu's "Try again?": read everything afresh at the next poll.</summary>
    public void Retry() => retry = true;

    bool Fault(string name, bool failing, double t)
    {
        if (!failing)
        {
            failingSince.Remove(name);
            if (faults.Remove(name)) Log.Info($"can read again: {name}");
            return false;
        }
        failingSince.TryAdd(name, t);
        if (t - failingSince[name] >= 15 && faults.Add(name)) Log.Warn($"can't read: {name}");
        return faults.Contains(name);
    }

    /// <summary>Every 2 s. Returns a message when something visible changed, else null.</summary>
    public JsonObject? Poll()
    {
        double t = Environment.TickCount64 / 1000.0;
        try
        {
            var m = Read(t);
            Fault("poll", false, t);
            return m;
        }
        catch (Exception e)               // otherwise the last numbers would stay up for good
        {
            if (!failingSince.ContainsKey("poll")) Log.Warn("battery: " + e);
            return Fault("poll", true, t) ? Publish(Dud()) : null;
        }
    }

    JsonObject Dud()
    {
        bool on = Power.OnAC();
        return new JsonObject
        {
            ["t"] = "battery", ["present"] = true, ["faults"] = "battery", ["health"] = -1, ["fullWh"] = -1, ["nowWh"] = -1, ["pct"] = -1,
            ["limit"] = Math.Clamp(cfg.Int("charge_limit", 100), 20, 100), ["ac"] = on, ["source"] = !on ? "battery" : Laptop.Has("charger", false) ? "adapter" : "charger",
            ["flow"] = "unknown", ["watts"] = 0, ["minutes"] = -1, ["chargerRating"] = "", ["rating"] = "Unknown", ["draw"] = -1,
            ["applying"] = ChargeLimit.Applying, ["once"] = store.OnceRestore > 0,
        };
    }

    JsonObject? Read(double t)
    {
        bool again = retry;
        retry = false;
        // once a day; without a design capacity there is no health, so then every 10 minutes
        double wait = designMwh > 0 ? 24 * 60 : 10;
        if (!Sim.On && !reportRunning && (again || (DateTime.UtcNow - reportAt).TotalMinutes >= wait)) RefreshReport();
        // no meter so far: perhaps there is none, perhaps it only came up after us
        if (again || (!drawing && t - metersAt > 600)) { metersAt = t; PackagePower.Retry(); }

        uint err = State(out var s);
        if (err == 0 && s.BatteryPresent == 0)
        {
            faults.Clear();
            failingSince.Clear();
            return Publish(new JsonObject { ["t"] = "battery", ["present"] = false });
        }
        bool unreadable = err != 0 || s.MaxCapacity is 0 or uint.MaxValue || s.RemainingCapacity == uint.MaxValue;      // max = unknown
        if (Fault("battery", unreadable, t))
        {
            cfg.Refresh();
            return Publish(Dud());
        }
        if (unreadable) return null;             // not for long enough yet: the last reading stays

        int full = (int)s.MaxCapacity, now = (int)s.RemainingCapacity;
        bool ac = s.AcOnLine != 0;
        // Windows says "unknown" (0x80000000) while the battery is moving; at rest it may, and that is no fault
        bool noRate = s.Rate == unchecked((int)0x80000000), moving = s.Charging != 0 || s.Discharging != 0;
        Fault("rate", noRate && moving, t);
        double raw = noRate ? 0 : s.Rate / 1000.0;   // W, + charging
        double rate = time.Signed(t, raw, now / 1000.0) * 1000;                     // mW, direction checked
        rateEma = double.IsNaN(rateEma) || (rateEma > 0) != (rate > 0) ? rate : rateEma + (rate - rateEma) * 0.35;
        SampleHistory(full);

        cfg.Refresh();
        int limit = Math.Clamp(cfg.Int("charge_limit", 100), 20, 100);
        double pct = full > 0 ? 100.0 * now / full : 0;
        string source = "battery";
        if (ac)
        {
            int? cm = Acpi.Get(ChargerMode);
            bool tells = Laptop.Has("charger", cm >= 0);           // some laptops don't say which charger it is
            source = !tells ? "charger" : cm is > 0 && (cm.Value & 1) == 0 ? "usbc" : "adapter";
            if (Fault("charger", tells && cm is null or < 0, t)) source = "unknown";
        }
        else Fault("charger", false, t);
        double watts = Math.Round(rateEma / 1000.0, 1);
        string flow = !ac ? "discharging" : Math.Abs(rateEma) < 300 ? (pct >= 99 ? "full" : "holding") : rateEma > 0 ? "charging" : "discharging";
        if (noRate && moving) flow = s.Charging != 0 ? "charging" : "discharging";
        int minutes = noRate && moving ? -1 : time.Minutes(t, rate / 1000, flow, source, pct, limit, full / 1000.0, now / 1000.0);
        string charger = noRate && moving ? "" : time.Rate(t, flow, source, pct, limit);
        double? draw = PackagePower.Read();             // the processor
        drawing = draw != null;
        bool meter = Laptop.Has("meter", drawing);
        Fault("draw", meter && !drawing, t);
        bool dgpuOff = DgpuOff();
        laptop.Learn(t, !ac && !noRate && raw < 0 ? -raw : null, draw, dgpuOff);
        var (drawW, missing) = laptop.Now(draw, dgpuOff, GpuPower.Read(Ultimate() && DGpu.Nvidia));
        Fault("health", designMwh <= 0 && !reportRunning, t);
        // raw figures of a USB-C session, once a minute: to judge later whether a charger's watts could be
        // worked out from the laptop's draw plus the charge rate
        if (source == "usbc" && (DateTime.UtcNow - usbcLogAt).TotalSeconds >= 60)
        {
            usbcLogAt = DateTime.UtcNow;
            Log.Info($"usb-c: {pct:0.0} %, reported {raw:0.0} W, used {rate / 1000:0.0} W, {PackagePower.Source} draw {draw ?? -1:0.0} W, {flow}, rating \"{charger}\"");
        }

        var (rating, lossPct, spanDays) = Rate();
        int design = designMwh > 0 ? designMwh : 0;
        var msg = new JsonObject
        {
            ["t"] = "battery",
            ["present"] = true,
            ["faults"] = string.Join(",", faults.Where(f => f != "poll")),     // battery | charger | draw | health | rate
            ["health"] = design > 0 ? Math.Round(100.0 * full / design, 1) : -1,
            ["designWh"] = Math.Round(design / 1000.0, 1),
            ["fullWh"] = Math.Round(full / 1000.0, 1),
            ["fullAt"] = MeasuredOn(full),             // "22/12", see there
            ["nowWh"] = Math.Round(now / 1000.0, 1),
            ["pct"] = Math.Round(pct),
            ["limit"] = limit,
            ["ac"] = ac,
            ["source"] = source,
            ["flow"] = flow,
            ["watts"] = watts,
            ["minutes"] = minutes,
            ["chargerRating"] = charger,               // Best | Good | Slow | Not charging | "" (see BatteryTime.Rate)
            ["rating"] = rating,
            ["lossPct"] = Math.Round(lossPct, 1),
            ["spanDays"] = spanDays,
            // the laptop's draw, estimated (see LaptopDraw), whole watts; -1 when unavailable. drawMissing: what
            // draws power too but isn't in it: gpu (awake, not measured) | rest (not learned yet) | ""
            ["draw"] = drawW,
            ["drawMissing"] = missing,
            ["meter"] = meter,                         // false: this laptop has none, so no draw is no fault
            ["applying"] = ChargeLimit.Applying,      // a limit change in progress (-1 none)
            ["once"] = store.OnceRestore > 0,          // charging to 100 % once, then back
        };
        return Publish(msg);
    }

    /// <summary>The dGPU is absent or asleep, so it draws next to nothing. Set by Program from the engine's smoothed state.</summary>
    public Func<bool> DgpuOff = () => false;
    /// <summary>Booted in Ultimate: the dGPU runs the screen, so it may be asked for its power.</summary>
    public Func<bool> Ultimate = () => false;

    DateTime lastSent = DateTime.MinValue;

    /// <summary>Sends on change, and at least every 30 s, so a widget that missed a reading (e.g. it
    /// was being rebuilt when it reconnected) gets one soon even while nothing changes.</summary>
    JsonObject? Publish(JsonObject m)
    {
        string j = m.ToJsonString();
        if (j == lastJson && (DateTime.UtcNow - lastSent).TotalSeconds < 30) return null;
        lastJson = j;
        last = m;
        lastSent = DateTime.UtcNow;
        return m;
    }

    // ---------------- history and rating ----------------

    void SampleHistory(int full)
    {
        if (full <= 0) return;
        var day = DateTime.Today;
        lock (this)
        {
            if (history.TryGetValue(day, out int v) && v == full) return;
            history[day] = full;
        }
        SaveHistory();
    }

    /// <summary>
    /// The day the battery came up with this capacity (dd/MM). We read it every 2 s, so "last read" would always be
    /// today; what says something is since when the figure stands. A few mWh are rounding between Windows and Fedora.
    /// </summary>
    string MeasuredOn(int full)
    {
        var since = DateTime.Today;
        lock (this)
            foreach (var (day, v) in history.Reverse())
            {
                if (Math.Abs(v - full) > 5) break;
                since = day;
            }
        return since.ToString("dd'/'MM", System.Globalization.CultureInfo.InvariantCulture);
    }

    /// <summary>(rating, loss over the period in % of design, period in days)</summary>
    (string, double, int) Rate()
    {
        if (designMwh <= 0) return ("Unknown", 0, 0);
        var since = DateTime.Today.AddDays(-365);
        List<KeyValuePair<DateTime, int>> pts;
        lock (this) pts = history.Where(kv => kv.Key >= since).ToList();
        if (pts.Count < 3) return ("New", 0, 0);
        int span = (int)(pts[^1].Key - pts[0].Key).TotalDays;
        if (span < 30) return ("New", 0, span);
        // least-squares slope of capacity vs day (mWh/day); noisy readings (recalibration) even out
        double x0 = pts[0].Key.ToOADate();
        double mx = pts.Average(p => p.Key.ToOADate() - x0), my = pts.Average(p => (double)p.Value);
        double sxy = pts.Sum(p => (p.Key.ToOADate() - x0 - mx) * (p.Value - my));
        double sxx = pts.Sum(p => Math.Pow(p.Key.ToOADate() - x0 - mx, 2));
        double slope = sxx > 0 ? sxy / sxx : 0;
        double loss = Math.Max(0, -slope * span / designMwh * 100);
        double perYear = Math.Max(0, -slope * 365 / designMwh * 100);
        // how fast it loses capacity, not how worn it is (the percent says that). Up to 10 % a year is ordinary for a
        // laptop battery
        string rating = perYear <= 5 ? "Excellent" : perYear <= 10 ? "Good" : perYear <= 15 ? "Fair" : "Poor";
        return (rating, loss, span);
    }

    void RefreshReport()
    {
        reportRunning = true;
        reportAt = DateTime.UtcNow;
        Task.Run(() =>
        {
            try
            {
                Directory.CreateDirectory(Log.Dir);
                using (var p = Process.Start(new ProcessStartInfo("powercfg.exe", $"/batteryreport /xml /output \"{reportPath}\"")
                { CreateNoWindow = true, UseShellExecute = false, RedirectStandardOutput = true }))
                {
                    p?.WaitForExit(20000);
                }
                var doc = new XmlDocument();
                doc.Load(reportPath);
                int design = 0;
                foreach (XmlElement b in doc.GetElementsByTagName("Battery"))
                    if (int.TryParse(b["DesignCapacity"]?.InnerText, out int d)) design = d;
                var merged = new SortedDictionary<DateTime, int>(history);
                foreach (XmlElement h in doc.GetElementsByTagName("HistoryEntry"))
                {
                    if (!DateTime.TryParse(h.GetAttribute("EndDate"), out var end)) continue;
                    if (!int.TryParse(h.GetAttribute("FullChargeCapacity"), out int fcc) || fcc <= 0) continue;
                    merged.TryAdd(end.Date, fcc);
                    if (design == 0 && int.TryParse(h.GetAttribute("DesignCapacity"), out int dd)) design = dd;
                }
                lock (this)
                {
                    if (design > 0) designMwh = design;
                    history = merged;
                }
                SaveHistory();
                Log.Info($"battery report: design {design} mWh, {merged.Count} history days");
            }
            catch (Exception e) { Log.Warn("battery report: " + e.Message); }
            finally { reportRunning = false; }
        });
    }

    void LoadHistory()
    {
        try
        {
            if (!File.Exists(historyPath)) return;
            var d = JsonSerializer.Deserialize<Dictionary<string, int>>(File.ReadAllText(historyPath));
            if (d == null) return;
            foreach (var (k, v) in d)
                if (DateTime.TryParse(k, out var day)) history[day.Date] = v;
            if (d.TryGetValue("design", out int design)) designMwh = design;
        }
        catch (Exception e) { Log.Warn("battery history: " + e.Message); }
    }

    void SaveHistory()
    {
        try
        {
            var d = new Dictionary<string, int>();
            lock (this) foreach (var (k, v) in history) d[k.ToString("yyyy-MM-dd")] = v;
            if (designMwh > 0) d["design"] = designMwh;
            File.WriteAllText(historyPath, JsonSerializer.Serialize(d));
        }
        catch { }
    }
}

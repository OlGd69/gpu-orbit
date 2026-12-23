using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>
/// Battery charge limit: change only "charge_limit" in G-Helper's
/// config.json, restart G-Helper through its own logon task, and let G-Helper apply the limit itself (it
/// does so at startup). GPU Orbit never writes the limit to firmware. Success = G-Helper logs
/// "BatteryLimit = N : OK" after the restart. At most one retry, then a "Limit failed" warning.
/// A request that arrives while one is running is queued (the latest wins), never refused.
/// "Once" (100 % this time): the previous limit is kept in state.json and put back, the same way, once the
/// battery is full (G-Helper's own "charge to full once" can't be triggered from outside).
/// </summary>
static class ChargeLimit
{
    static readonly object gate = new();
    static int queued = -1;
    static bool running;

    /// <summary>The limit being applied right now, or -1 (sent to the widget with the battery reading).</summary>
    public static volatile int Applying = -1;

    public static Store? Store;
    public static Func<string>? CurrentMode;
    public static Action<JsonObject>? EmitJob;

    public static string Request(int n, bool once = false)
    {
        if (n is < 40 or > 100) return "refused: limit must be 40..100";
        n = Laptop.Snap(n);                                    // what G-Helper will make of it, and so confirm
        lock (gate)
        {
            if (Store != null)
            {
                if (once && n == 100)
                {
                    int prev = GhSetting.Read("charge_limit") ?? 80;
                    if (Store.OnceRestore <= 0 && prev < 100) Store.OnceRestore = prev;   // keep the first "before"
                }
                else Store.OnceRestore = 0;                                            // a plain set ends "once"
                Store.Save();
            }
            queued = n;
            Applying = n;
            if (running) return "queued";
            running = true;
        }
        Task.Run(Worker);
        return "applying";
    }

    static void Worker()
    {
        while (true)
        {
            int n;
            lock (gate)
            {
                if (queued < 0) { running = false; Applying = -1; return; }
                n = queued;
                queued = -1;
                Applying = n;
            }
            // Already in force: config.json holds it and G-Helper's last applied limit is the same. No
            // restart (each one briefly drops G-Helper and its tray icon) and nothing for the widget to play.
            try
            {
                if (GhSetting.Read("charge_limit") == n && LastApplied() == n)
                {
                    Log.Info($"charge limit {n}: already set, G-Helper not restarted");
                    continue;
                }
            }
            catch (Exception e) { Log.Warn("charge limit: couldn't check the current limit: " + e.Message); }
            bool ok = false;
            try { ok = GhSetting.Apply("charge_limit", n, $"BatteryLimit = {n} : OK", () => { lock (gate) return queued >= 0; }); }
            catch (Exception e) { Log.Error("charge limit: " + e); }
            lock (gate) if (queued >= 0) continue;        // a newer request: no result for this one
            string mode = CurrentMode?.Invoke() ?? "hybrid";
            if (ok)
                EmitJob?.Invoke(new JsonObject
                {
                    ["kind"] = "limit", ["to"] = n, ["once"] = Store?.OnceRestore > 0, ["fin"] = mode,
                    ["kbd"] = "once 9cff2e",
                });
            else
            {
                Log.Warn($"charge limit {n}: not confirmed by G-Helper");
                EmitJob?.Invoke(new JsonObject
                {
                    ["kind"] = "failed", ["name"] = "Limit", ["to"] = mode, ["fin"] = mode,
                    ["why"] = "not applied", ["kbd"] = "cancel " + Engine.LedFail,
                });
            }
        }
    }

    /// <summary>Every 2 s with the battery reading: put the limit back after a "once" full charge.</summary>
    public static void CheckOnce(int pct, bool ac)
    {
        if (Store == null || Store.OnceRestore <= 0 || Applying >= 0) return;
        if (pct < 99) return;
        int back = Store.OnceRestore;
        Log.Info($"charge limit: full after a once-to-100 charge, back to {back}");
        Request(back);                                      // also clears OnceRestore
    }

    static bool refused;
    static long refusedAt = -60_000;
    /// <summary>G-Helper applies the limit at each start and logs what the firmware said: it has only ever said no here.
    /// Without any such line it isn't known, and counts as working.</summary>
    public static bool Refused
    {
        get
        {
            if (Environment.TickCount64 - refusedAt < 60_000) return refused;
            refusedAt = Environment.TickCount64;
            var m = System.Text.RegularExpressions.Regex.Matches(GhSetting.LogTail(), @"BatteryLimit = \d+ : (\S+)");
            bool ok = m.Any(x => x.Groups[1].Value == "OK");
            return refused = !Laptop.Has("limit", ok) && m.Count > 0;
        }
    }

    /// <summary>The limit in G-Helper's most recent "BatteryLimit = N : OK" line (last 256 KB of its log).</summary>
    static int? LastApplied()
    {
        string tail = GhSetting.LogTail();
        var m = System.Text.RegularExpressions.Regex.Matches(tail, @"BatteryLimit = (\d+) : OK");
        return m.Count > 0 ? int.Parse(m[^1].Groups[1].Value) : null;
    }
}

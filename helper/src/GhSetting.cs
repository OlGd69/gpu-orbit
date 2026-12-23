using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>
/// The two G-Helper settings GPU Orbit may change: "charge_limit" and "fn_lock". Always the same
/// way: that one key in config.json, then a restart of G-Helper through its own logon task, and G-Helper applies
/// it itself. Success is G-Helper saying so in its log. One change at a time, whichever setting it is.
/// </summary>
static class GhSetting
{
    static readonly Dictionary<string, (int min, int max)> allowed = new() { ["charge_limit"] = (40, 100), ["fn_lock"] = (0, 1) };
    public static readonly string LogPath = Sim.On ? Path.Combine(Sim.Dir, "ghelper-log.txt") : Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "GHelper", "log.txt");
    static readonly object one = new();

    /// <summary>G-Helper is being restarted for a setting: its absence isn't a problem to report.</summary>
    public static volatile bool Busy;

    /// <summary>At most one retry, and only when G-Helper put another value back.</summary>
    public static bool Apply(string key, int n, string confirmed, Func<bool>? superseded = null, System.Text.RegularExpressions.Regex? also = null)
    {
        lock (one)
        {
            Busy = true;
            try
            {
                for (int attempt = 1; attempt <= 2; attempt++)
                {
                    if (!Write(key, n)) return false;
                    long start = File.Exists(LogPath) ? new FileInfo(LogPath).Length : 0;
                    if (!GHelper.RestartViaTask()) return false;
                    for (int i = 0; i < 40; i++)              // up to 20 s for the new instance to apply it
                    {
                        Thread.Sleep(500);
                        if (LogSince(start).Contains(confirmed) || (also != null && also.IsMatch(LogSince(start))))
                        {
                            Log.Info($"{key} {n}: applied by G-Helper (attempt {attempt})");
                            return true;
                        }
                        if (superseded?.Invoke() == true) return false;
                    }
                    int? now = Read(key);
                    if (now == n) break;                      // our value stuck but G-Helper didn't confirm: don't loop
                    Log.Warn($"{key} {n}: G-Helper changed it to {now}" + (attempt == 1 ? "; retrying once" : ""));
                }
                return false;
            }
            finally { Busy = false; }
        }
    }

    /// <summary>The last 256 KB of G-Helper's log.</summary>
    public static string LogTail() => File.Exists(LogPath) ? LogSince(Math.Max(0, new FileInfo(LogPath).Length - 256 * 1024)) : "";

    static string LogSince(long start)
    {
        try
        {
            using var fs = new FileStream(LogPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            if (fs.Length < start) start = 0;            // G-Helper rotated its log
            fs.Seek(start, SeekOrigin.Begin);
            using var r = new StreamReader(fs, Encoding.UTF8);
            return r.ReadToEnd();
        }
        catch { return ""; }
    }

    static string Text()
    {
        using var fs = new FileStream(GhConfig.PathName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        using var r = new StreamReader(fs, Encoding.UTF8);
        return r.ReadToEnd();
    }

    public static int? Read(string key)
    {
        try { return (JsonNode.Parse(Text()) as JsonObject)?[key]?.GetValue<int>(); }
        catch { return null; }
    }

    /// <summary>Sets only this key; every other key and its order stay as they are. Atomic replace.</summary>
    static bool Write(string key, int n)
    {
        if (!allowed.TryGetValue(key, out var r) || n < r.min || n > r.max) { Log.Error($"config: refused {key} = {n}"); return false; }
        try
        {
            if (JsonNode.Parse(Text()) is not JsonObject cfg) { Log.Warn("config.json is not an object"); return false; }
            int? old = cfg[key]?.GetValue<int>();
            cfg[key] = n;
            string tmp = GhConfig.PathName + ".gpu-orbit.tmp";
            File.WriteAllText(tmp, cfg.ToJsonString(new JsonSerializerOptions { WriteIndented = true }), new UTF8Encoding(false));
            File.Move(tmp, GhConfig.PathName, true);
            Log.Info($"config.json: {key} {old} -> {n}");
            return true;
        }
        catch (Exception e) { Log.Warn("config write failed: " + e.Message); return false; }
    }
}

/// <summary>Fn Lock from the menu's tile. Fn+Esc still works as before, through G-Helper.</summary>
static class FnLock
{
    /// <summary>True until G-Helper confirms: the widget keeps showing the old state meanwhile.</summary>
    public static volatile bool Applying;
    static readonly object gate = new();
    // on laptops whose keyboard has no Fn Lock, G-Helper does it itself from the setting, and says only that much as it starts
    static readonly System.Text.RegularExpressions.Regex software = new(@"FnLock Support: -\d+");

    public static string Request(bool on, Action done, Action failed)
    {
        lock (gate)
        {
            if (Applying) return "busy";
            if (GhSetting.Read("fn_lock") == (on ? 1 : 0)) return "already set";
            Applying = true;
        }
        Task.Run(() =>
        {
            bool ok = false;
            try { ok = GhSetting.Apply("fn_lock", on ? 1 : 0, $"FnLock = {(on ? 1 : 0)} : OK", also: software); }
            catch (Exception e) { Log.Error("fn lock: " + e); }
            Applying = false;
            if (ok) done(); else failed();
        });
        return "applying";
    }
}

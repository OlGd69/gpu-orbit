using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace GpuOrbit;

/// <summary>
/// What Windows and Linux tell each other, over the EFI partition (see Esp), so drive C can be encrypted and Linux never has to touch
/// it. One JSON object per system, written only by that system:
///   {"os": "Fedora", "state": "started"|"installed", "wants": true, "orbit": "1.86", "limit": 80, "rev": 7, "gpu": "eco", "gpuRev": 3,
///    "history": {"2026-12-20": 61800, "design": 73000}, "charge": {"adapter": {"62": [48.1, 120]}, "usbc": {}}}
/// Only administrators reach that partition, so a task does it ("GPU Orbit Shared Files", made by the setup or `orbit.ps1 share on`):
/// it takes ours from share.json, and leaves theirs next to its own exe, where only it can write. It copies nothing it doesn't know.
/// </summary>
static class Share
{
    public const string TaskSwitch = "--share-task", TaskName = "GPU Orbit Shared Files";
    // replaced in tests
    public static string Home = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "GPU Orbit");
    public static Func<bool> Run = () => Start(TaskName) || WidgetUpdate.Schtasks("/run", TaskName);
    public static int AnswerMs = 20_000, SoonMs = 5_000, AgainMs = 10_000, LaterMs = 30 * 60_000;

    static string AskFile => Path.Combine(Log.Dir, "share.json");
    static string AnswerFile => Path.Combine(Home, "shared.json");
    /// <summary>The task is set up.</summary>
    public static bool There => File.Exists(Path.Combine(Home, "SharedFiles.exe"));

    static volatile JsonObject? linux;
    /// <summary>What Linux left. Null: nothing, or not shared this way.</summary>
    public static JsonObject? Linux => linux;
    /// <summary>The same, or until the first answer what it left the last time: for saying how things stand, never for using its values.</summary>
    public static JsonObject? Known => !There ? null : linux ?? (answered ? null : before ??= Read(AnswerFile)?["linux"] is JsonObject l ? Clean(l) : null);
    static JsonObject? before;
    /// <summary>What the task passes on beyond its first version: it is a copy only an administrator can replace, so it may be older than we are.</summary>
    const string Knows = "gpu";
    static bool old;
    static volatile bool answered;
    static volatile bool busy, arrived;
    static bool asked;
    static string told = "", soon = "", mode = "";
    static long changedAt = -1, toldAt;
    static volatile bool failed;                                             // the last one didn't get there: again soon
    static volatile ManualResetEventSlim? hurry;
    static long hurryAt;

    /// <summary>The first exchange is over, or there is none to wait for.</summary>
    public static bool Settled => !There || asked && !busy;

    /// <summary>Windows is about to restart: what isn't there yet goes now, without the usual waits. Tick does it, on its own thread, so not to be called
    /// from there. False: not done within ms.</summary>
    public static bool Hurry(int ms)
    {
        if (!There) return true;
        var e = new ManualResetEventSlim();
        hurryAt = Environment.TickCount64;
        hurry = e;
        bool ok = e.Wait(ms);
        hurry = null;
        return ok && !failed;
    }

    /// <summary>Every 2 s, and at every poll (0.5 s) while Hurrying or when the GPU mode was picked. True once after each answer: Linux's part is new.</summary>
    public static bool Hurrying => hurry != null;
    public static bool Tick(Func<JsonObject> ours)
    {
        if (busy || !There) return false;
        if (arrived) { arrived = false; return true; }
        var o = ours();
        long now = Environment.TickCount64;
        string all = o.ToJsonString(), quick = $"{o["limit"]} {o["rev"]} {o["state"]} {o["wants"]} {o["orbit"]}", gpu = $"{o["gpu"]} {o["gpuRev"]}";
        if (asked)
        {
            bool same = quick == soon && gpu == mode && !failed;             // but for the battery's history and speeds, which can wait
            if (same || failed && toldAt > hurryAt) hurry?.Set();                // tried once more and it can't: Windows isn't kept waiting
            if (all == told) { changedAt = -1; return false; }
            if (changedAt < 0) changedAt = now;
            if (hurry != null) { if (same) return false; }
            else if (failed) { if (now - toldAt < AgainMs) return false; }
            else if (gpu == mode && (now - changedAt < SoonMs || same && now - toldAt < LaterMs)) return false;      // the GPU mode at once: a restart into Linux may be next
        }
        busy = asked = true;
        told = all; soon = quick; mode = gpu; toldAt = now; changedAt = -1;
        new Thread(() => { try { Exchange(o); } finally { busy = false; } }) { IsBackground = true, Name = "share" }.Start();
        return false;
    }

    static void Exchange(JsonObject ours)
    {
        try
        {
            string id = Guid.NewGuid().ToString("N");
            File.WriteAllText(AskFile + ".tmp", new JsonObject { ["ask"] = id, ["windows"] = ours }.ToJsonString());
            File.Move(AskFile + ".tmp", AskFile, true);
            told = "";                                                       // until it is there
            failed = true;
            if (!Run()) { Log.Warn("share: the task didn't start"); return; }
            for (long until = Environment.TickCount64 + AnswerMs; Environment.TickCount64 < until; Thread.Sleep(150))
            {
                if (Read(AnswerFile) is not { } a || Text(a, "ask") != id) continue;
                if (Text(a, "error") is var e && e != "") Log.Warn("share: " + e); else { told = ours.ToJsonString(); failed = false; }
                linux = a["linux"] is JsonObject l ? (JsonObject)JsonNode.Parse(Clean(l).ToJsonString())! : null;     // parsed: its numbers read as any kind
                arrived = answered = true;
                if (Text(a, "knows") != Knows && !old) { old = true; Log.Warn("share: the task is from an older Orbit and leaves the GPU mode out: run the setup again, or orbit.ps1 share on"); }
                Log.Info($"share: told Linux; from there: {(linux == null ? "nothing" : $"{Text(linux, "os")} {Text(linux, "orbit")} {Text(linux, "state")}, limit {linux["limit"]} (change {linux["rev"]}), GPU mode {linux["gpu"] ?? "none"} (change {linux["gpuRev"] ?? 0}), {(linux["history"] as JsonObject)?.Count ?? 0} days of battery history")}");
                return;
            }
            Log.Warn("share: no answer from the task");
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Log.Warn("share: " + e.Message); }
    }

    /// <summary>Asks Windows' task scheduler directly: while Windows is shutting down a new schtasks.exe no longer starts.</summary>
    public static bool Start(string task)
    {
        try
        {
            dynamic s = Activator.CreateInstance(Type.GetTypeFromProgID("Schedule.Service")!)!;
            s.Connect();
            s.GetFolder("\\").GetTask(task).Run(null);
            return true;
        }
        catch (Exception e) { Log.Info($"share: the task scheduler said: {e.Message.Trim()}"); return false; }
    }

    static JsonObject? Read(string file)
    {
        try { return File.Exists(file) ? JsonNode.Parse(File.ReadAllText(file)) as JsonObject : null; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { return null; }       // being written
    }

    // ---------------- the task, as Windows itself ----------------

    /// <summary>args: GPU Orbit's folder. Whoever may start us can choose what share.json says, so only Clean's output goes further.</summary>
    public static int WorkFromTask(string[] args)
    {
        if (args.Length != 1) return 2;
        string id = "", error = "";
        JsonObject? them = null;
        try
        {
            var info = new FileInfo(Path.Combine(args[0], "share.json"));
            if (!info.Exists || info.Length > 256 * 1024 || Read(info.FullName) is not { } ask || !Regex.IsMatch(id = Text(ask, "ask"), "^[0-9a-f]{32}$")) return 2;
            them = Parse(OrbitShared.Esp.Read("linux"));
            if (ask["windows"] is JsonObject o)
            {
                var ours = Clean(o);
                var before = Parse(OrbitShared.Esp.Read("windows"));
                if (before?.ToJsonString() != ours.ToJsonString()) OrbitShared.Esp.Write(ours.ToJsonString());
            }
        }
        catch (Exception e) { error = e.Message; }
        string to = Path.Combine(Home, "shared.json"), tmp = to + ".tmp";
        File.WriteAllText(tmp, new JsonObject { ["ask"] = id, ["error"] = error, ["knows"] = Knows, ["linux"] = them }.ToJsonString());
        File.Move(tmp, to, true);
        return error == "" ? 0 : 1;
    }

    /// <summary>Null: nothing usable there.</summary>
    public static JsonObject? Parse(string json)
    {
        if (json == "") return null;
        try { return JsonNode.Parse(json) is JsonObject o ? Clean(o) : null; }
        catch (JsonException) { return null; }
    }

    static string Text(JsonObject j, string name) => j[name] is JsonValue v && v.TryGetValue(out string? s) ? s : "";
    static double? Number(JsonNode? n) => n is JsonValue v && v.GetValueKind() == JsonValueKind.Number && double.TryParse(v.ToJsonString(), NumberStyles.Float, CultureInfo.InvariantCulture, out double d) ? d : null;

    /// <summary>What we know, within its limits; the rest is left out.</summary>
    public static JsonObject Clean(JsonObject j)
    {
        var o = new JsonObject();
        if (Regex.IsMatch(Text(j, "os"), @"^[A-Za-z0-9 .+-]{1,40}$")) o["os"] = Text(j, "os");
        if (Text(j, "state") is "started" or "installed") o["state"] = Text(j, "state");
        o["wants"] = j["wants"] is JsonValue w && w.TryGetValue(out bool yes) && yes;
        if (Regex.IsMatch(Text(j, "orbit"), @"^\d{1,4}(\.\d{1,4}){1,3}$")) o["orbit"] = Text(j, "orbit");
        if (Number(j["limit"]) is double l and >= 40 and <= 100 && Number(j["rev"]) is double r and >= 0 and < 1e9) { o["limit"] = (int)l; o["rev"] = (int)r; }
        if (Text(j, "gpu") is "eco" or "hybrid" && Number(j["gpuRev"]) is double g and >= 1 and < 1e9) { o["gpu"] = Text(j, "gpu"); o["gpuRev"] = (int)g; }
        var days = new SortedDictionary<string, int>(StringComparer.Ordinal);
        int design = 0;
        if (j["history"] is JsonObject h)
            foreach (var (k, v) in h)
            {
                if (Number(v) is not (double mwh and >= 1000 and <= 200_000)) continue;
                if (k == "design") design = (int)mwh;
                else if (DateTime.TryParseExact(k, "yyyy-MM-dd", CultureInfo.InvariantCulture, DateTimeStyles.None, out _)) days[k] = (int)Math.Round(mwh);
            }
        var history = new JsonObject();
        foreach (var (k, v) in days.TakeLast(730)) history[k] = v;            // two years: 16 KB
        if (design > 0) history["design"] = design;
        o["history"] = history;
        var charge = new JsonObject();
        foreach (string source in new[] { "adapter", "usbc" })
        {
            var to = new JsonObject();
            if ((j["charge"] as JsonObject)?[source] is JsonObject from)
                for (int pct = 0; pct <= 100; pct++)
                    if (from[pct.ToString(CultureInfo.InvariantCulture)] is JsonArray { Count: 2 } a && Number(a[0]) is double watts and >= 0.3 and <= 250 && Number(a[1]) is double n and >= 1)
                        to[pct.ToString(CultureInfo.InvariantCulture)] = new JsonArray(Math.Round(watts, 2), (int)Math.Min(n, 9999));
            charge[source] = to;
        }
        o["charge"] = charge;
        return o;
    }

    public static void Restarted() { before = null; answered = asked = busy = arrived = failed = false; linux = null; told = soon = mode = ""; changedAt = -1; }      // for tests
}

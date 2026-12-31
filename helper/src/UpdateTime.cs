using System.Collections.Concurrent;
using System.Text.RegularExpressions;

namespace GpuOrbit;

/// <summary>
/// How long a run of app updates still takes: what is left to download at the speed it is going, and for each app the rest (winget's own
/// checks and the installer, which reports no progress) from the times before. Sizes come from the servers, the speed from winget's
/// file as it grows. The clock is handed in, so this part has no side effects.
/// </summary>
sealed class UpdateTime(IReadOnlyList<string> ids, UpdateTime.Past past, IReadOnlyDictionary<string, double> totals)
{
    public record Took(double Rest, double MB);
    /// <summary>Kept between runs: bytes a second, and each app's seconds without the download.</summary>
    public sealed class Past { public double Speed { get; set; } public Dictionary<string, Took> Apps { get; set; } = new(); }

    /// <summary>Bytes to download, as they become known.</summary>
    public readonly ConcurrentDictionary<string, long> Sizes = new();

    const double Window = 8, Stalled = 15, Enough = 5e6;
    int at;
    double took, appeared = -1, grew, runBytes, runTime;         // took: seconds into this app, without the time Windows waits for an answer
    long got;
    bool installing;
    readonly List<(double t, long b)> samples = new();

    /// <summary>How far this app is, 0..1; never goes back.</summary>
    public double Part { get; private set; }

    public void Start(int index) { at = index; took = grew = Part = 0; appeared = -1; got = 0; installing = false; samples.Clear(); }

    /// <summary>bytes: of the file winget is writing, -1 while there is none.</summary>
    public void Step(double seconds, long bytes, bool install)
    {
        took = seconds;
        if (bytes >= 0 && appeared < 0) { appeared = grew = took; samples.Add((took, 0)); }
        if (bytes > got) { got = bytes; grew = took; }
        installing = install;
        if (appeared >= 0 && !install)
        {
            samples.Add((took, got));
            while (samples.Count > 2 && took - samples[1].t >= Window) samples.RemoveAt(0);
        }
        double full = Expect(ids[at]) is var (d, r) ? d + r : 0, now = Here();
        Part = Math.Max(Part, full > 0 && now >= 0 ? Math.Min(1 - now / full, 0.97) : full > 0 ? 0 : install ? 0.5 : 0);
    }

    double Downloading => appeared < 0 ? 0 : grew - appeared;

    /// <summary>Bytes a second over this run, else as last time. 0: not known yet.</summary>
    double Speed()
    {
        double b = runBytes + got, t = runTime + Downloading;
        return b >= Enough && t >= 1 ? b / t : past.Speed;
    }

    /// <summary>Of this very download: servers differ.</summary>
    double SpeedNow() => samples.Count > 0 && took - samples[0].t is >= 2 and var dt && got > samples[0].b ? (got - samples[0].b) / dt : Speed();

    double Size(string id) => Math.Max(Sizes.TryGetValue(id, out long s) && s > 0 ? s : past.Apps.TryGetValue(id, out var p) && p.MB > 0 ? p.MB * 1e6 : 0,
        id == ids[at] ? got : 0);

    /// <summary>An installer's usual time by its size: a rough rule, corrected by how the apps here have compared with it.</summary>
    double Typical(double mb)
    {
        static double Rule(double mb) => 10 + 0.12 * mb;
        var off = past.Apps.Values.Where(p => p.MB > 0).Select(p => p.Rest / Rule(p.MB)).Order().ToArray();
        return Rule(mb) * (off.Length < 3 ? 1 : Math.Clamp(off[off.Length / 2], 0.3, 4));
    }

    /// <summary>Seconds for the download and for the rest, or null if nothing can be said.</summary>
    (double download, double rest)? Expect(string id)
    {
        double size = Size(id), speed = Speed();
        bool timed = totals.TryGetValue(id, out double total);      // download and all, from before the two were told apart
        if (size <= 0) return timed && !past.Apps.ContainsKey(id) ? (0, total) : null;
        if (speed <= 0) return null;
        double d = size / speed;
        return (d, past.Apps.TryGetValue(id, out var p) ? p.Rest : timed ? Math.Max(total - d, 5) : Typical(size / 1e6));
    }

    /// <summary>Seconds left of this app, -1 when that can't be relied on: a download that stands still, or an installer far past its time.</summary>
    double Here()
    {
        if (Expect(ids[at]) is not var (d, rest)) return -1;
        double size = Size(ids[at]), spent, down;
        bool through = installing || appeared >= 0 && got >= size;
        if (appeared < 0) { spent = installing ? Math.Max(took - d, 0) : Math.Max(took - d, Math.Min(took, rest)); down = installing ? 0 : d; }
        else if (through) { spent = took - Downloading; down = 0; }
        else
        {
            if (took - grew > Stalled || SpeedNow() <= 0) return -1;
            spent = appeared; down = (size - got) / SpeedNow();
        }
        bool known = past.Apps.ContainsKey(ids[at]);
        if (spent > rest * (known ? 1.5 : 3) + (known ? 15 : 45)) return -1;
        return down + Math.Max(rest - spent, 0);
    }

    public double Left()
    {
        if (at >= ids.Count) return 0;
        double sum = Here();
        for (int i = at + 1; i < ids.Count && sum >= 0; i++) sum = Expect(ids[i]) is var (d, r) ? sum + d + r : -1;
        return sum;
    }

    /// <summary>The app is done: what to remember of it. Says how it went, for the log.</summary>
    public string Finish(bool ok)
    {
        string id = ids[at];
        double size = Size(id), down = appeared >= 0 ? Downloading : Math.Min(Expect(id)?.download ?? 0, took * 0.7), rest = Math.Max(took - down, 1);
        if (got > 0) { runBytes += got; runTime += Downloading; }
        if (ok) past.Apps[id] = new Took(Math.Round(past.Apps.TryGetValue(id, out var was) ? (was.Rest + rest) / 2 : rest, 1), Math.Round(size / 1e6, 1));
        got = 0; appeared = -1; grew = 0;                         // counted above
        return $"{size / 1e6:0} MB in {down:0} s, then {rest:0} s";
    }

    public void End()
    {
        if (runBytes < Enough || runTime < 1) return;
        double now = runBytes / runTime;
        past.Speed = Math.Round(past.Speed > 0 ? (past.Speed + now) / 2 : now);
    }

    // ---------------- what is shown ----------------

    /// <summary>Only as fine as the guess is good: 0 under a minute, then minutes, 5 minutes, quarters of an hour.</summary>
    public static int Coarse(double s) => s < 0 ? -1 : s < 50 ? 0
        : (int)Math.Round(s / (s < 570 ? 60 : s < 3450 ? 300 : 900)) * (s < 570 ? 60 : s < 3450 ? 300 : 900);

    int shown = -1;
    double risingAt = -1;
    /// <summary>Left, rounded. Up, or to unknown, only once it has stayed that way for 3 s: the speed wavers. now: any clock that runs on.</summary>
    public int Shown(double now)
    {
        int n = Coarse(Left());
        if (n == shown || shown < 0 || n >= 0 && n < shown) { risingAt = -1; return shown = n; }
        if (risingAt < 0) risingAt = now;
        if (now - risingAt >= 3) { risingAt = -1; shown = n; }
        return shown;
    }

    // ---------------- from winget and the servers ----------------

    static readonly HttpClient web = new() { Timeout = TimeSpan.FromSeconds(15) };

    /// <summary>`winget show`: the installer's address stands right above its checksum, in any language.</summary>
    public static string? Address(string show) => Regex.Match(show.Replace("\r", ""), @"(https?://\S+)[ \t]*\n[^\n]*\b[0-9a-fA-F]{64}\b") is { Success: true } m ? m.Groups[1].Value : null;

    /// <summary>What a server says the file is, in bytes; 0 if it doesn't. Only the answer's head is read.</summary>
    public static long Ask(string url)
    {
        foreach (var how in new[] { HttpMethod.Head, HttpMethod.Get })      // some refuse HEAD
            try
            {
                using var q = new HttpRequestMessage(how, url);
                q.Headers.UserAgent.ParseAdd("gpu-orbit");
                using var a = web.Send(q, HttpCompletionOption.ResponseHeadersRead);
                if (a.IsSuccessStatusCode && a.Content.Headers.ContentLength is > 0 and long n && a.Content.Headers.ContentType?.MediaType != "text/html") return n;
            }
            catch { }
        return 0;
    }

    public static string Folder = Path.Combine(Path.GetTempPath(), "WinGet");

    /// <summary>The length of the file winget is writing for this app, -1 if there is none. The folder's own list lags behind, so it is opened.</summary>
    public static long Written(string id, string version, DateTime since)
    {
        long most = -1;
        try
        {
            string exact = Path.Combine(Folder, $"{id}.{version}");
            foreach (string dir in Directory.Exists(exact) ? new[] { exact } : Directory.GetDirectories(Folder, id + ".*"))
                foreach (var f in new DirectoryInfo(dir).EnumerateFiles())
                {
                    if (f.CreationTimeUtc < since && f.LastWriteTimeUtc < since) continue;       // from an earlier time
                    long n = f.Length;
                    try { using var s = new FileStream(f.FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete); n = Math.Max(n, s.Length); } catch { }
                    most = Math.Max(most, n);
                }
        }
        catch { }
        return most;
    }
}

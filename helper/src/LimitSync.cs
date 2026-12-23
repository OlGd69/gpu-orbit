using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>
/// One charge limit for Windows and Fedora (2026-12-22). Each system's G-Helper puts its own limit back at every
/// start, so they could differ. The agreed limit is kept in charge-limit.json next to our log:
/// {"limit": 80, "rev": 7, "by": "windows"}, and goes to Fedora over the EFI partition (Share), from where its own comes back. Until
/// Fedora does the same it uses that file itself, on C:. Every change adds 1 to rev, and each system remembers the
/// last rev it has taken over (no times: the two systems' clocks can be an hour apart after a switch).
/// A limit set on the other system is applied here the usual way (ChargeLimit: G-Helper does it). "100 % once" is not
/// shared: it ends by itself, on the system that asked for it.
/// </summary>
static class LimitSync
{
    public static string File = Path.Combine(Log.Dir, "charge-limit.json");
    public static Func<int> Seen = () => 0;
    public static Action<int> SetSeen = _ => { };
    public static Action<int> Apply = _ => { };
    /// <summary>For Linux: the limit in force here and its rev; before that is known, the last one. Null: never had one.</summary>
    public static (int limit, int rev)? Ours => looked && limit >= 0 && leaving < 0 ? (limit, rev) : Kept(out var k) ? k : null;

    static bool looked;                 // the shared limit was read since the helper started (the other system can't change it while we run)
    static int limit = -1, rev;         // what the file holds
    static int leaving = -1;            // our own old limit, while the other system's is being applied: not a change of ours
    static int failedWrites;

    /// <summary>Every 2 s. cfg: G-Helper's limit now, or null when unreadable. busy: one is being applied, or "once" is on.</summary>
    public static void Tick(int? cfg, bool busy)
    {
        if (busy || cfg is not int now || now is < 40 or > 100) return;
        if (!looked)
        {
            if (!Look()) return;
            looked = true;
            if (limit >= 0 && rev > Seen() && limit != now)
            {
                Log.Info($"charge limit: {limit} was set on Fedora, {now} here: taking it over");
                leaving = now;
                Apply(limit);
                return;
            }
        }
        if (now == limit)
        {
            leaving = -1;
            if (Seen() != rev) SetSeen(rev);
            if (!Kept(out var k) || k.rev < rev) Keep(now, rev);         // came from Linux
            return;
        }
        if (now == leaving) return;                             // taking it over failed: ours isn't a newer wish. Tried again at the next start
        // changed here, from the menu or in G-Helper itself
        if (!Write(now)) return;
        leaving = -1;
        SetSeen(rev);
        Log.Info($"charge limit: {now} shared with Fedora (change {rev})");
    }

    /// <summary>False: the file is there but can't be read now, try again. A damaged one counts as none.</summary>
    static bool Look()
    {
        limit = -1;
        rev = Seen();
        if (!System.IO.File.Exists(File)) { Theirs(); return true; }
        try { if (Kept(out var k)) (limit, rev) = k; else Log.Warn("charge limit: the shared file is damaged, writing it anew"); }
        catch (Exception e) { if (failedWrites++ == 0) Log.Warn("charge limit: the shared one can't be read: " + e.Message); return false; }
        Theirs();
        return true;
    }
    static void Theirs()
    {
        if (Share.Linux is { } s && s["limit"] is JsonNode l && s["rev"] is JsonNode r && (int)r > rev) { limit = (int)l; rev = (int)r; }
    }

    /// <summary>What the file says. False: nothing usable.</summary>
    static bool Kept(out (int limit, int rev) k)
    {
        k = default;
        if (!System.IO.File.Exists(File)) return false;
        string text = System.IO.File.ReadAllText(File);
        try
        {
            var j = JsonNode.Parse(text)!;
            k = (j["limit"]!.GetValue<int>(), j["rev"]!.GetValue<int>());
            return k.limit is >= 40 and <= 100 && k.rev >= 0;
        }
        catch { return false; }
    }

    static bool Write(int n)
    {
        int next = Math.Max(rev, Seen()) + 1;
        if (!Keep(n, next)) return false;
        limit = n;
        rev = next;
        return true;
    }
    static bool Keep(int n, int next)
    {
        try
        {
            string tmp = File + ".tmp";
            System.IO.File.WriteAllText(tmp, new JsonObject { ["limit"] = n, ["rev"] = next, ["by"] = "windows" }.ToJsonString() + "\n");
            System.IO.File.Move(tmp, File, true);
        }
        catch (Exception e) { if (failedWrites++ == 0) Log.Warn("charge limit: can't share it: " + e.Message); return false; }
        failedWrites = 0;
        return true;
    }

    public static void Restarted() { looked = false; limit = -1; rev = 0; leaving = -1; }    // for tests
}

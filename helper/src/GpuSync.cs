using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>
/// The GPU mode picked last, on Windows or on Linux. Linux can take the dGPU away without telling the firmware (it takes it off
/// the bus, or only at its own next start), so Windows would come up in Hybrid. The pick goes over the EFI partition (Share) as
/// {"gpu": "eco"|"hybrid", "gpuRev": 7}: every pick adds 1, and the higher number is the newer one, as with the charge limit (LimitSync).
/// Linux's newer pick is asked of G-Helper once after signing in; nothing here writes Eco itself. What counts as a pick is a mode that was
/// chosen here and arrived: not what Optimized does, nor what the laptop started in. While Optimized is on it decides, and Linux's pick
/// only counts as seen. Ultimate isn't part of this: it is in the firmware, which both systems read.
/// </summary>
sealed class GpuSync
{
    public readonly record struct Pick(string Mode, int Rev);
    public const int SteadyMs = 3_000, AskedMs = 1_000, AgainMs = 10_000, Tries = 3;

    readonly Store store;
    public GpuSync(Store store) => this.store = store;

    /// <summary>For Linux. Null: nothing was picked yet, or it was Ultimate since.</summary>
    public Pick? Ours => store.GpuPick != "" && store.GpuRev > 0 ? new(store.GpuPick, store.GpuRev) : null;
    public static Pick? Theirs(JsonObject? linux) =>
        linux?["gpu"] is JsonNode m && linux["gpuRev"] is JsonNode r ? new((string)m!, (int)r) : null;

    /// <summary>Linux picked Eco last, as far as its own file says, whatever was picked here since: its G-Helper may still be keeping the NVIDIA driver away until
    /// Linux has started once. With Ultimate the screen is on that GPU, so the menu asks first.</summary>
    public static bool EcoWaits(JsonObject? linux) => Theirs(linux)?.Mode == "eco";

    string last = "", here = "", asked = "", taking = "";
    int takingRev;                    // kept: a later answer from Linux's file may be empty
    long since, lastTry;
    int tries;
    bool looked;

    /// <summary>Picked in our menu: it is newer than anything from Linux, also when the laptop runs in that mode already.</summary>
    public void Manual(string mode) { asked = mode; taking = ""; }

    /// <summary>Every poll. cfg: gpu_mode in G-Helper's settings, -1 when they can't be read. switching: a requested mode is on its way.
    /// queued: a mode waits for a restart. settled: Linux's answer is in, or none will come. Returns the mode to ask G-Helper for, or "".</summary>
    public string Tick(string live, int cfg, bool auto, bool switching, bool queued, bool settled, bool ghelper, Pick? theirs, long now)
    {
        if (live == "ultimate")
        {
            if (settled) Set("", Math.Max(store.GpuRev, theirs?.Rev ?? 0));
            here = live; taking = "";
            return "";
        }
        if (live is not ("eco" or "hybrid")) return "";
        bool newer = theirs is { } t && t.Rev > store.GpuRev;
        if (auto)
        {
            here = last = live; since = now; taking = asked = "";
            if (settled && !looked) { looked = true; if (newer) Set(theirs!.Value.Mode, theirs.Value.Rev); }
            return "";
        }

        // the dGPU also disappears for a moment when its driver restarts: G-Helper has to say the same
        if (live != last) { last = live; since = now; }
        bool steady = now - since >= (asked == live ? AskedMs : SteadyMs) && cfg == (live == "eco" ? 0 : 1);

        if (taking != "")
        {
            if (live == taking)
            {
                if (!steady) return "";
                Set(taking, takingRev);
                Log.Info($"gpu mode: {live} from Linux is on (change {store.GpuRev})");
                here = live; taking = "";
                return "";
            }
            if (queued || !switching)                      // Ultimate was queued meanwhile, or G-Helper refused: said on the widget
            {
                Log.Info($"gpu mode: {taking} from Linux wasn't taken over, still {live}. Tried again at the next start");
                here = live; taking = "";
                return "";
            }
            if (tries >= Tries || now - lastTry < AgainMs) return "";
            tries++; lastTry = now;
            return taking;
        }

        if (!steady || switching) return "";
        if (here == "") here = live;
        bool picked = live != here || asked == live;
        if (!looked)
        {
            if (queued || !settled) return "";
            if (newer && !picked)
            {
                if (theirs!.Value.Mode != live)
                {
                    if (!ghelper) return "";
                    looked = true;
                    (taking, takingRev) = theirs.Value; tries = 1; lastTry = now;
                    Log.Info($"gpu mode: {taking} was picked on Linux (change {theirs.Value.Rev}), {live} here: asking G-Helper for it");
                    return taking;
                }
                Set(live, theirs.Value.Rev);
            }
            else if (store.GpuPick == "" && store.GpuRev > 0) picked = true;       // out of Ultimate: that was a pick too
            looked = true;
        }
        if (!picked) return "";
        here = live; asked = "";
        if (live == store.GpuPick && store.GpuRev > 0 && !newer) return "";
        Set(live, Math.Max(store.GpuRev, theirs?.Rev ?? 0) + 1);
        Log.Info($"gpu mode: {live} is for Linux too (change {store.GpuRev})");
        return "";
    }

    void Set(string mode, int rev)
    {
        if (store.GpuPick == mode && store.GpuRev == rev) return;
        store.GpuPick = mode; store.GpuRev = rev;
        store.Save();
    }
}

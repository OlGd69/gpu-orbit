using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>
/// Port of main.qml handle(), adjusted for Windows:
///  - what's running comes from the hardware (ACPI eco/MUX + the dGPU node), never from G-Helper's config,
///    which lags by up to 3.6 s and is wrong under Optimized;
///  - Eco/Standard switches are live ("Switching", or "Optimized" when G-Helper's Optimized is on);
///  - a MUX change is only ever queued by us (G-Helper reboots at once): a record here, written to firmware only as
///    Windows restarts or shuts down (CommitMux), and checked against the booted mode afterwards;
///  - a refused Eco shows up only as G-Helper's config going 1 -> 0 -> 1 with the hardware unchanged.
/// Emits jobs (played in order by the taskbar widget, which sends each job's kbd command back when it starts)
/// and a state record whenever something visible changes.
/// </summary>
sealed class Engine
{
    // keyboard colours (punchier than the panel's), as in main.qml
    public static string LedMode(string m) => m == "eco" ? "ffffff" : m == "ultimate" ? "8a4dff" : "ffc400";
    public static string LedProfile(int p) => p > 2 ? (p % 2 == 1 ? "ff2e9a" : "2b5cff") : p == 0 ? "9cff2e" : p == 2 ? "ff1a1a" : "00e5ff";   // custom ones have their own two, in turn
    public const string LedBurnt = "ff7a00";
    public const string LedFail = "ff1a1a";
    static bool CrossesMux(string a, string b) => (a == "ultimate") != (b == "ultimate");

    readonly GhConfig cfg = new();
    readonly Store store;
    readonly Action<JsonObject> emitJob;
    readonly Action<string> kbd;
    readonly object gate = new();

    // ---- published state ----
    public string Mode { get; private set; } = "hybrid";
    public string Pending { get; private set; } = "";
    public bool DgpuAwake { get; private set; }
    /// <summary>Known to be absent or asleep.</summary>
    public bool DgpuOff => Ready && !DgpuAwake && !dgpuUnknown;
    public int Profile { get; private set; } = 1;            // 0 Silent, 1 Balanced, 2 Turbo; of a custom mode, the one it is based on
    public int ProfileId { get; private set; } = 1;          // the same, or a custom mode's number (3 and up)
    List<GhConfig.CustomMode> customs = new();
    public bool Auto { get; private set; }
    public int BootedMux { get; private set; } = 1;
    public bool Ready { get; private set; }
    string PendingKey = "";
    public bool HardwareOk { get; private set; } = true;
    /// <summary>The switches this laptop has (see Laptop).</summary>
    public bool HasEco { get; private set; }
    public bool HasMux { get; private set; }
    /// <summary>Ultimate may be queued: a firmware write, so only on the MUX it was tried with, where Eco can be read
    /// too, and with its switch in the settings on.</summary>
    public bool CanQueue => HasMux && HasEco && Laptop.MuxWritable && store.QueueUltimate == true;
    public event Action? StateChanged;

    // ---- smoothing / tracking ----
    bool awakeRaw; DateTime awakeSince = DateTime.UtcNow;
    int lastKbBright = -1;
    int lastCfgGpu = -1;
    DateTime? ecoAttempt;           // G-Helper's config went to Eco while the hardware stayed Hybrid
    bool ecoAttemptSawEco;
    string lastStateKey = "";

    public Engine(Store store, Action<JsonObject> emitJob, Action<string> kbd)
    {
        this.store = store; this.emitJob = emitJob; this.kbd = kbd;
        GpuPicks = new GpuSync(store);
    }

    public GhConfig Config => cfg;
    public Store Store => store;
    /// <summary>The GPU mode shared with Linux. FromLinux: whether its answer is in (or none will come), and its pick.</summary>
    public GpuSync GpuPicks { get; }
    public Func<(bool settled, GpuSync.Pick? pick)> FromLinux = () => (true, null);

    void Play(JsonObject job)
    {
        job["fin"] = Mode;               // final label = the running mode when the job was made (as root.play)
        Log.Info("job " + job.ToJsonString());
        emitJob(job);
    }

    public bool FnLock { get; private set; }

    /// <summary>What the user should know, for the menu's Pending actions bar, worst first, comma-separated: "ghelper" (not running),
    /// "install" (not there at all), "hardware" (the GPU state can't be read), "settings" (G-Helper's config can't), "dgpu" (its power state can't) or "". Each must last 15 s: G-Helper restarts, and reads fail now and then.</summary>
    public string Issues { get; private set; } = "";
    bool dgpuUnknown; DateTime dgpuUnknownSince;       // the dGPU is there but Windows doesn't say if it's awake
    readonly Dictionary<string, DateTime> issueSince = new(); int issueTick;

    void CheckIssue()
    {
        if (issueTick++ % 4 != 0) return;                       // every 2 s
        var now = new List<string>();
        if (!GhSetting.Busy)
        {
            bool missing = GHelper.Missing;
            if (!GHelper.Running) now.Add(missing ? "install" : "ghelper");
            if (!HardwareOk) now.Add("hardware");
            if (cfg.Failing && !missing) now.Add("settings");
            if (dgpuUnknown) now.Add("dgpu");
        }
        foreach (var gone in issueSince.Keys.Except(now).ToList()) issueSince.Remove(gone);
        foreach (var n in now) issueSince.TryAdd(n, DateTime.UtcNow);
        string all = string.Join(",", now.Where(n => (DateTime.UtcNow - issueSince[n]).TotalSeconds >= 15));
        if (all == Issues) return;
        Log.Info($"issues: {(all == "" ? "cleared" : all)}");
        Issues = all;
    }

    public JsonObject StateRecord()
    {
        lock (gate)
            return new JsonObject
            {
                ["t"] = "state",
                ["ready"] = Ready,
                ["hw"] = HardwareOk,
                ["mode"] = Mode,
                ["pending"] = Pending,
                ["awake"] = DgpuAwake,
                ["profile"] = Profile,
                ["profileId"] = ProfileId,
                ["customs"] = string.Join(",", customs.Select(c => c.Id)),
                ["custom"] = new JsonObject(customs.Select(c => KeyValuePair.Create(c.Id.ToString(), (JsonNode?)new JsonObject { ["name"] = c.Name, ["direct"] = c.Direct }))),
                ["auto"] = Auto,
                ["optPending"] = store.Optimized && BootedMux == 0 && store.MuxQueued == 1,   // Optimized queued with Hybrid
                ["switching"] = expectGpu,       // a requested live switch still on its way ("" if none)
                ["switchingProfile"] = expectProfile < 0 ? -1 : RingOf(expectProfile),   // requested profile (0 Silent, 1 Balanced, 2 Turbo) not landed yet, else -1
                ["switchingId"] = expectProfile,        // the same as a profileId
                ["kbSync"] = store.Lights,
                ["dgpuKbd"] = store.DgpuKeyboard,
                ["fnLock"] = FnLock ? 1 : 0,
                ["fnBusy"] = GpuOrbit.FnLock.Applying,
                ["issues"] = Issues,
                ["cooling"] = Cooling.Fault,
                ["settingsLost"] = cfg.Unreadable,       // profile, Fn Lock, Optimized and charge limit aren't known
                ["dgpuLost"] = dgpuUnknown && (DateTime.UtcNow - dgpuUnknownSince).TotalSeconds >= 15,
            };
    }

    void PublishIfChanged()
    {
        var key = StateRecord().ToJsonString();
        if (key == lastStateKey) return;
        lastStateKey = key;
        Log.Info("state " + key);
        StateChanged?.Invoke();
    }

    public void NotifySettingsChanged() => PublishIfChanged();

    /// <summary>Re-send the state even if unchanged: the widget shows a requested switch optimistically
    /// and drops it when a state without it arrives (e.g. the request couldn't be sent).</summary>
    public void ForcePublish() { lastStateKey = ""; PublishIfChanged(); }

    /// <summary>One poll (every 500 ms).</summary>
    public void Poll()
    {
        lock (gate)
        {
            try { Handle(); }
            catch (Exception e) { HardwareOk = false; Log.Error("poll: " + e); }
            CheckIssue();
        }
        PublishIfChanged();
    }

    void Handle()
    {
        cfg.Refresh();
        var dg = DGpu.Read();
        var sw = Laptop.Read();
        int eco = sw.Eco, mux = sw.Mux;
        bool ac = Power.OnAC();
        if (!sw.Ok)
        {
            if (HardwareOk) Log.Warn($"hardware read failed ({Laptop.LastRead}); keeping last state");
            HardwareOk = false;
            return;
        }
        HardwareOk = true;
        (HasEco, HasMux) = (sw.HasEco, sw.HasMux);
        BootedMux = mux;

        // ---- profile ring (not queued) + keyboard wake ----
        bool known = cfg.Json != null;                       // else these would be defaults, not readings
        int np = known ? cfg.Profile : Profile, id = known ? cfg.ProfileId : ProfileId;
        if (known) customs = cfg.Customs();
        bool newProfile = Ready && id != ProfileId;
        if (newProfile) kbd("once " + LedProfile(id));
        (Profile, ProfileId) = (np, id);
        if (newProfile && Mode == "igpu") Play(new JsonObject { ["kind"] = "profile", ["to"] = np, ["id"] = id, ["kbd"] = "" });   // it is the label there
        int kb = cfg.KeyboardBrightness(ac);
        if (Ready && lastKbBright == 0 && kb > 0) kbd("wake");
        lastKbBright = kb;

        // ---- Fn Lock: "Fn Lk" and a padlock on the widget ----
        bool fn = GpuOrbit.FnLock.Applying || !known ? FnLock : cfg.FnLock;
        if (Ready && fn != FnLock) Play(new JsonObject { ["kind"] = "fnlock", ["on"] = fn, ["kbd"] = "" });
        FnLock = fn;

        // ---- what is running right now ----
        string live = !Laptop.HasDgpu ? "igpu" : mux == 0 ? "ultimate" : (eco == 1 || !dg.Present) ? "eco" : "hybrid";
        if (Ready) CheckExpect(live);

        // dGPU awake, smoothed: must hold for 2 s before it counts
        bool unknown = dg.Present && dg.DState < 0;
        if (unknown != dgpuUnknown) { dgpuUnknown = unknown; dgpuUnknownSince = DateTime.UtcNow; }
        bool rawAwake = unknown ? awakeRaw : dg.Present && dg.DState == 0;
        if (rawAwake != awakeRaw) { awakeRaw = rawAwake; awakeSince = DateTime.UtcNow; }
        bool awake = (DateTime.UtcNow - awakeSince).TotalSeconds >= 2 ? awakeRaw : DgpuAwake;
        if (!Ready) awake = rawAwake;

        bool auto = cfg.GpuAuto || (store.Optimized && mux == 1);   // in Ultimate ours waits for the reboot
        if (HasEco) DriveOptimized(live, mux, ac);
        if (HasEco && !Sim.On) DriveFromLinux(live, auto);

        // ---- our queued MUX write ----
        if (store.MuxQueued >= 0 && store.MuxQueued == mux)
        {
            Log.Info($"queued MUX={store.MuxQueued} is now the booted value: applied");
            Unqueue(); store.MuxWritten = -1; store.Save();
        }
        // Asked for in an earlier boot and still not there: it failed. Never carried on to a later boot.
        string failed = "", failedName = "";
        if (store.MuxQueued >= 0 && store.QueuedBoot != Boot.Id)
        {
            failed = store.MuxQueued == 0 ? "ultimate" : store.EcoAfterBoot ? "eco" : "hybrid";
            if (store.MuxQueued == 1 && store.Optimized) failedName = "Optimized";
            Log.Warn($"queued MUX={store.MuxQueued} but booted {mux}: " +
                     (store.MuxWritten >= 0 ? "it was written, the firmware didn't apply it" : "it was never written (crash, power-off or helper not running)"));
            store.EcoAfterBoot = false;
            if (mux == 0) store.Optimized = false;
            Unqueue(); store.Save();
            auto = cfg.GpuAuto || (store.Optimized && mux == 1);
        }
        // Written, but Windows is still running a minute later (restart called off), or nothing is queued any more
        if (store.MuxWritten >= 0 && (store.MuxQueued < 0 || (DateTime.UtcNow - committedAt).TotalSeconds > 60)) RevertMux(mux);
        // Safety: Eco + MUX=0 at boot is a black screen. If Eco or Optimized comes on while Ultimate is
        // queued, drop the queue, and take the write back if it was already made.
        if (store.MuxQueued == 0 && mux == 1 && (eco == 1 || !dg.Present || auto))
        {
            Log.Warn($"Ultimate queued but eco={eco} present={dg.Present} auto={auto}: cancelling");
            Unqueue(); store.Save();
            RevertMux(1);
        }
        // Eco picked from Ultimate: boot Hybrid (MUX=1), then switch Eco live after the boot
        bool ecoArrived = DriveEcoAfterBoot(live, mux);
        string next = store.MuxQueued switch
        {
            0 => "ultimate",
            1 => store.EcoAfterBoot ? "eco" : "hybrid",
            _ => (store.EcoAfterBoot && mux == 1) ? "eco" : "",
        };
        bool nextOpt = store.MuxQueued == 1 && store.Optimized;        // Optimized queued with Hybrid
        string nextKey = next + (nextOpt ? "+opt" : "");

        // ---- refused Eco: config 1 -> 0 -> 1 with the hardware never going Eco ----
        int cg = cfg.GpuMode;
        if (Ready && lastCfgGpu != 0 && cg == 0 && live == "hybrid" && !auto) { ecoAttempt = DateTime.UtcNow; ecoAttemptSawEco = false; }
        if (ecoAttempt != null)
        {
            if (live == "eco") ecoAttemptSawEco = true;
            double age = (DateTime.UtcNow - ecoAttempt.Value).TotalSeconds;
            if (ecoAttemptSawEco) ecoAttempt = null;
            else if ((cg != 0 && age < 10) || (cg == 0 && age > 6))
            {
                ecoAttempt = null;
                Log.Warn("Eco was picked in G-Helper but the dGPU stayed on");
                Fail("eco", "refused");
            }
        }
        lastCfgGpu = cg;

        if (!Ready)
        {
            Mode = live; DgpuAwake = awake; Pending = next; PendingKey = nextKey; Auto = auto;
            Ready = true;
            string lp = store.LastPending, lm = store.LastMode;
            bool arrived = failed == "" && next == "" && ((lp != "" && lp == live) || (lm != "" && CrossesMux(lm, live)));
            Log.Info($"start: live={live} pending='{next}' lastPending='{lp}' lastMode='{lm}' auto={auto} profile={Profile}");
            if (arrived && store.Optimized && live != "ultimate")
                Play(new JsonObject { ["kind"] = "apply", ["to"] = live, ["label"] = "optimized", ["kbd"] = "apply " + LedBurnt });
            else if (arrived) Play(new JsonObject { ["kind"] = "apply", ["to"] = live, ["kbd"] = "apply " + LedMode(live) });
            else if (failed != "") Fail(failed, "after boot", failedName);
            else kbd("release");
            store.LastPending = next; store.LastMode = live; store.Save();
            return;
        }

        if (nextKey != PendingKey)
        {
            string was = Pending;
            Pending = next;
            PendingKey = nextKey;
            store.LastPending = next; store.Save();
            if (next != "" && nextOpt)
                Play(new JsonObject { ["kind"] = "queue", ["to"] = next, ["label"] = "optimized", ["kbd"] = $"seq {LedBurnt} restore" });
            else if (next != "")
                Play(new JsonObject { ["kind"] = "queue", ["to"] = next, ["kbd"] = $"seq {LedMode(next)} restore" });
            else if (was == live && live != Mode)
            {
                Mode = live; DgpuAwake = awake; SaveMode();
                Play(new JsonObject { ["kind"] = "apply", ["to"] = live, ["kbd"] = "apply " + LedMode(live) });
                return;
            }
            else Play(new JsonObject { ["kind"] = "cancel", ["kbd"] = "cancel " + LedBurnt });
        }

        if (live != Mode)
        {
            string from = Mode;
            Mode = live; DgpuAwake = awake; SaveMode();
            if (ecoArrived)     // the Eco half of "Eco from Ultimate" landed after the reboot
                Play(new JsonObject { ["kind"] = "apply", ["to"] = live, ["kbd"] = "apply " + LedMode(live) });
            else if (!CrossesMux(from, live))
                Play(new JsonObject
                {
                    ["kind"] = "live", ["to"] = live,
                    ["mid"] = auto ? "Optimized" : "Switching",
                    ["kbd"] = $"seq {LedBurnt} restore {LedMode(live)}",       // the last one is for keyboards with a colour per key
                });
            else   // can't happen without a reboot; show it as arrived
                Play(new JsonObject { ["kind"] = "apply", ["to"] = live, ["kbd"] = "apply " + LedMode(live) });
            Auto = auto;
            return;
        }

        if (auto != Auto)
        {
            Auto = auto;
            Play(new JsonObject { ["kind"] = "optimized", ["on"] = auto, ["kbd"] = "" });
        }

        if (awake != DgpuAwake)
        {
            DgpuAwake = awake;
            if (Mode == "hybrid")
                Play(new JsonObject { ["kind"] = "dgpu", ["on"] = awake, ["kbd"] = "fade " + LedBurnt });
        }
    }

    void SaveMode() { store.LastMode = Mode; store.Save(); }

    // ---- Eco from Ultimate: after booting Hybrid, switch Eco live through G-Helper's hotkey ----
    readonly DateTime started = DateTime.UtcNow;
    DateTime lastEcoSend = DateTime.MinValue;
    int ecoTries;

    /// <summary>Returns true on the poll where Eco has just arrived.</summary>
    bool DriveEcoAfterBoot(string live, int mux)
    {
        if (!store.EcoAfterBoot || mux != 1 || store.MuxQueued == 1) return false;   // still waiting for the reboot
        if (live == "eco")
        {
            store.EcoAfterBoot = false; store.Save();
            Log.Info("eco after boot: arrived");
            return Ready && Mode != "eco";
        }
        var now = DateTime.UtcNow;
        if (!GHelper.Running || (now - started).TotalSeconds < 5 || (now - lastEcoSend).TotalSeconds < 10) return false;
        if (ecoTries >= 6)
        {
            store.EcoAfterBoot = false; store.Save();
            Log.Warn("eco after boot: G-Helper didn't switch to Eco after 6 tries; giving up");
            Fail("eco", "after boot");
            return false;
        }
        lastEcoSend = now;
        ecoTries++;
        Log.Info($"eco after boot: asking G-Helper for Eco (try {ecoTries})");
        GHelper.SetGpu("eco");
        return false;
    }

    // ---- GPU Orbit's Optimized: Standard on AC, Eco on battery (G-Helper's own Optimized has no hotkey) ----
    bool lastAc; DateTime acSince = DateTime.UtcNow, lastOptSend = DateTime.MinValue;
    int optTries;

    void DriveOptimized(string live, int mux, bool ac)
    {
        if (ac != lastAc) { lastAc = ac; acSince = DateTime.UtcNow; optTries = 0; }
        if (!store.Optimized || cfg.GpuAuto || mux == 0) return;      // G-Helper's own Optimized drives itself
        string want = ac ? "hybrid" : "eco";
        if (live == want) { optTries = 0; return; }
        var now = DateTime.UtcNow;
        if ((now - acSince).TotalSeconds < 1.5 || (now - lastOptSend).TotalSeconds < 10 || optTries >= 3) return;
        lastOptSend = now;
        optTries++;
        Log.Info($"optimized: on {(ac ? "AC" : "battery")}, running {live} -> {want} (try {optTries})");
        GHelper.SetGpu(want == "eco" ? "eco" : "standard");
        // every Optimized switch shows as "switching" (the menu stripes it); each retry extends the
        // deadline, so "failed" only plays if the last try doesn't land either
        ExpectGpu(want);
        if (optTries == 3) Log.Warn("optimized: last try; if this one doesn't land, waiting for the next power change");
    }

    // ---- the mode picked last on Linux, asked of G-Helper once after signing in ----
    void DriveFromLinux(string live, bool auto)
    {
        var (settled, pick) = FromLinux();
        string want = GpuPicks.Tick(live, cfg.Json == null || cfg.Unreadable ? -1 : cfg.GpuMode, auto, expectGpu != "", store.MuxQueued >= 0 || store.EcoAfterBoot,
            settled, GHelper.Running && (DateTime.UtcNow - started).TotalSeconds >= 5, pick, Environment.TickCount64);
        if (want == "") return;
        GHelper.SetGpu(want == "eco" ? "eco" : "standard");
        ExpectGpu(want);                            // "Switching" on the widget, and "failed" if the last try doesn't land either
    }

    // ---- requested live switches (Eco <-> Standard take seconds): "switching" until the hardware
    //      gets there, a red "failed" sequence if it never does or G-Helper refuses ----
    string expectGpu = "";
    DateTime expectDeadline;

    public void ExpectGpu(string target, bool manual = false)
    {
        lock (gate)
        {
            if (target is not ("eco" or "hybrid")) return;
            if (manual) GpuPicks.Manual(target);
            expectGpu = target;
            // measured: Eco lands in ~1-4 s; Standard ~15 s (G-Helper restarts NVIDIA services)
            expectDeadline = DateTime.UtcNow.AddSeconds(target == "eco" ? 25 : 45);
            Log.Info($"switch requested: {target}");
        }
        PublishIfChanged();
    }

    void CheckExpect(string live)
    {
        CheckExpectProfile();
        if (expectGpu == "") return;
        if (live == expectGpu) { Log.Info($"switch landed: {live}"); expectGpu = ""; return; }
        if (DateTime.UtcNow > expectDeadline) Fail(expectGpu, "timeout");
    }

    void Fail(string to, string why, string name = "")
    {
        Log.Warn($"switch to {to} failed ({why})");
        expectGpu = "";
        var job = new JsonObject { ["kind"] = "failed", ["to"] = to, ["why"] = why, ["kbd"] = "cancel " + LedFail };
        if (name != "") job["name"] = name;
        Play(job);
    }

    // ---- requested profile changes: G-Helper applies power limits and fan curves, which takes a
    //      moment; "switching" until performance_mode shows the target, "failed" after 12 s ----
    int expectProfile = -1;
    DateTime expectProfileDeadline;
    string ProfileName(int id) => id switch { 0 => "Silent", 1 => "Balanced", 2 => "Turbo", _ => customs.Find(c => c.Id == id)?.Name ?? "Custom" };
    int RingOf(int id) => id <= 2 ? id : customs.Find(c => c.Id == id)?.Base ?? 1;

    /// <summary>"silent", "balanced", "turbo", or the number of a custom mode.</summary>
    public string SetProfile(string what)
    {
        int id = what switch { "silent" => 0, "balanced" => 1, "turbo" => 2, _ => int.TryParse(what, out int n) && n > 2 ? n : -1 };
        if (id < 0) return "unknown profile " + what;
        string r;
        lock (gate)
        {
            r = GHelper.SetProfile(id, cfg);
            if (r == "sent")
            {
                expectProfile = id;
                expectProfileDeadline = DateTime.UtcNow.AddSeconds(12);
                Log.Info($"profile requested: {ProfileName(id)}");
            }
            else Log.Info($"profile {what}: {r}");
        }
        if (r == "sent") PublishIfChanged(); else ForcePublish();
        return r;
    }

    void CheckExpectProfile()
    {
        if (expectProfile < 0) return;
        if (ProfileId == expectProfile) { Log.Info($"profile landed: {ProfileName(ProfileId)}"); expectProfile = -1; return; }
        if (DateTime.UtcNow <= expectProfileDeadline) return;
        Log.Warn($"profile {ProfileName(expectProfile)} failed (timeout)");
        Play(new JsonObject
        {
            ["kind"] = "failed", ["to"] = Mode, ["name"] = ProfileName(expectProfile), ["why"] = "timeout",
            ["kbd"] = "cancel " + LedFail,
        });
        expectProfile = -1;
    }

    /// <summary>Menu: Optimized on/off. Off also turns G-Helper's own Optimized off (its GPU hotkey for
    /// the running mode does that without switching).</summary>
    public string SetOptimized(bool on)
    {
        lock (gate)
        {
            if (on && !HasEco) return "refused: this laptop has no Eco to switch to";
            if (BootedMux == 0)
            {
                // Booted in Ultimate: Optimized needs Hybrid, so it goes through the reboot flow:
                // on = queue Hybrid (MUX=1) for the next boot; off = cancel that queue.
                if (on)
                {
                    string r = QueueMux("hybrid", keepOpt: true);
                    if (!r.StartsWith("queued") && r != "already queued") return r;
                    store.Optimized = true; store.EcoAfterBoot = false; store.Save();
                    Log.Info("optimized: queued with Hybrid for the next boot");
                }
                else
                {
                    store.Optimized = false; store.Save();
                    if (store.MuxQueued == 1) QueueMux("cancel");
                    Log.Info("optimized: withdrawn before the reboot");
                }
            }
        }
        if (BootedMux == 0) { Poll(); return on ? "optimized after reboot" : "optimized off"; }
        lock (gate)
        {
            store.Optimized = on;
            store.Save();
            optTries = 0;
            lastOptSend = DateTime.MinValue;
            acSince = DateTime.UtcNow.AddSeconds(-2);
            if (!on && cfg.GpuAuto && BootedMux == 1)
                GHelper.SetGpu(Mode == "eco" ? "eco" : "standard");
        }
        Poll();
        return on ? "optimized on" : "optimized off";
    }

    /// <summary>A manual GPU pick ends Optimized, as it does in G-Helper.</summary>
    public void ManualGpu()
    {
        lock (gate)
        {
            if (!store.Optimized && !store.EcoAfterBoot) return;
            store.Optimized = false;
            store.EcoAfterBoot = false;
            store.Save();
            Log.Info("optimized / eco-after-boot: off (manual GPU mode)");
        }
    }

    static bool WriteMux(int v)
    {
        int? r = Acpi.SetMux(v);
        int? back = Acpi.Get(Acpi.GPUMux);
        Log.Warn($"MUX write {v} -> result {r}, reads back {back} (booted value)");
        return r == 1;
    }

    // ---- the queue is a record; the firmware is written only when Windows is really ending ----
    DateTime committedAt = DateTime.MinValue, revertTried = DateTime.MinValue;

    void Queue(int v) { store.MuxQueued = v; store.QueuedBoot = Boot.Id; }
    void Unqueue() { store.MuxQueued = -1; store.QueuedBoot = ""; }

    /// <summary>Writes the queued MUX value: called as Windows restarts or shuts down. "" = done, or nothing to do.</summary>
    public string CommitMux(string why)
    {
        lock (gate)
        {
            int q = store.MuxQueued;
            if (q < 0 && store.MuxWritten < 0) return "";
            var sw = Laptop.Read();
            int eco = sw.Eco, mux = sw.Mux;
            if (!sw.Ok || !sw.HasMux) return "error: hardware read failed, MUX not written";
            if (q < 0) { revertTried = DateTime.MinValue; RevertMux(mux); return ""; }     // withdrawn, but still written
            if (q == mux) return "";
            if (!CanQueue) return "refused: queueing Ultimate is off";
            cfg.Refresh();
            var dg = DGpu.Read();
            bool auto = cfg.GpuAuto || cfg.Unreadable || (store.Optimized && mux == 1);     // can't tell counts as on
            if (q == 0 && (eco != 0 || !dg.Present || auto))      // the next poll cancels it
            {
                revertTried = DateTime.MinValue;
                RevertMux(mux);
                return $"refused: Ultimate needs Eco off, the dGPU present and Optimized off (eco={eco}, present={dg.Present}, auto={auto})";
            }
            if (store.MuxWritten != q)
            {
                store.MuxWritten = q;                             // on record first: a write must never be forgotten
                if (!store.Save()) { store.MuxWritten = -1; return "error: couldn't save state.json, MUX not written"; }
                Log.Info($"{why}: writing the queued MUX={q}");
                if (!WriteMux(q)) { committedAt = DateTime.MinValue; return "error: MUX write did not report OK"; }   // the next poll takes it back
            }
            committedAt = DateTime.UtcNow;
            return "";
        }
    }

    /// <summary>The menu's restart: write first, so it doesn't depend on how Windows ends the session.</summary>
    public string BeginRestart()
    {
        lock (gate)
        {
            string r = CommitMux("restart from the menu");
            if (r.StartsWith("error")) Fail(Pending, "write", store.Optimized && store.MuxQueued == 1 ? "Optimized" : "");
            return r;
        }
    }

    /// <summary>The restart didn't start: take the write back at the next poll. The mode stays queued.</summary>
    public void RestartFailed() { lock (gate) committedAt = DateTime.MinValue; }

    /// <summary>Puts the booted value back if ours was written. If that fails, every poll tries again (10 s apart).</summary>
    void RevertMux(int booted)
    {
        if (store.MuxWritten < 0 || (DateTime.UtcNow - revertTried).TotalSeconds < 10) return;
        revertTried = DateTime.UtcNow;
        Log.Info($"taking back the written MUX={store.MuxWritten}");
        if (!WriteMux(booted)) return;
        revertTried = DateTime.MinValue;
        store.MuxWritten = -1; store.Save();
    }

    /// <summary>Flyout: queue Ultimate or Hybrid for the next boot, or cancel. Returns a message for the log/client.</summary>
    public string QueueMux(string target, bool keepOpt = false)
    {
        lock (gate)
        {
            var sw = Laptop.Read();
            int eco = sw.Eco, booted = sw.Mux;
            var dg = DGpu.Read();
            cfg.Refresh();
            if (!sw.Ok || !sw.HasMux) return "refused: hardware read failed";
            if (target != "cancel" && !CanQueue) return "refused: queueing Ultimate is off";
            if (target == "eco")
            {
                if (booted == 1) return "refused: Eco is live from here (use gpu eco)";
                Queue(1);
                store.EcoAfterBoot = true;
                store.Optimized = false;
                ecoTries = 0;
                store.Save();
                return "queued eco (Hybrid at boot, then Eco)";
            }
            int want = target switch { "ultimate" => 0, "hybrid" => 1, "cancel" => booted, _ => -1 };
            if (want < 0) return "refused: unknown target " + target;

            if (want == booted)
            {
                if (store.MuxQueued < 0) return "nothing queued";
                Unqueue();
                if (booted == 0 && store.Optimized) { store.Optimized = false; Log.Info("optimized: withdrawn with the Hybrid queue"); }
                store.EcoAfterBoot = false;
                store.Save();
                RevertMux(booted);
                return "cancelled";
            }
            if (want == 0 && booted == 1)
            {
                // Picking Ultimate is a manual GPU choice: it ends Optimized (ours, and G-Helper's own)
                if (store.Optimized) { store.Optimized = false; store.Save(); Log.Info("optimized: off (Ultimate picked)"); }
                if (cfg.GpuAuto)
                {
                    GHelper.SetGpu(Mode == "eco" ? "eco" : "standard");   // G-Helper's GPU hotkey turns its Optimized off
                    var until = DateTime.UtcNow.AddSeconds(2.5);
                    while (cfg.GpuAuto && DateTime.UtcNow < until) { Thread.Sleep(150); cfg.Refresh(); }
                    Log.Info($"optimized: G-Helper's own Optimized {(cfg.GpuAuto ? "is still on" : "turned off")} for Ultimate");
                }
            }
            if (want == 0 && cfg.Unreadable) return "refused: G-Helper's settings can't be read, so Optimized may be on";
            bool auto = cfg.GpuAuto || store.Optimized;
            if (want == 0 && (eco != 0 || !dg.Present || auto))
                return $"refused: Ultimate needs Eco off, the dGPU present and Optimized off (eco={eco}, present={dg.Present}, auto={auto})";
            if (store.MuxQueued == want)
            {
                if (want == 1 && (store.EcoAfterBoot || (store.Optimized && !keepOpt)))
                {
                    store.EcoAfterBoot = false;
                    if (!keepOpt) store.Optimized = false;
                    store.Save();
                    return "queued hybrid";
                }
                return "already queued";
            }
            Queue(want);
            store.EcoAfterBoot = false;
            if (!keepOpt && want == 1) store.Optimized = false;
            if (!store.Save()) { Unqueue(); return "error: couldn't save state.json"; }
            return "queued " + target;
        }
    }
}

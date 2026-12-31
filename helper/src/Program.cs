using System.Text.Json.Nodes;

namespace GpuOrbit;

static class Program
{
    static Engine engine = null!;
    static PipeServer pipe = null!;
    static Keyboard keyboard = null!;
    static BatteryMon battery = null!;
    static readonly List<(DateTime at, JsonObject job)> undelivered = new();   // jobs made while no widget was connected
    static readonly CancellationTokenSource cts = new();
    static string widgetVersion = "", lastDevice = "";
    static string lastKbd = ""; static DateTime lastKbdAt;
    static string chgSeen = "", chgAnnounced = ""; static int chgCount;

    /// <summary>A weak USB-C charger, once per plug-in (Plasma's checkCharger): when a bad rating has held for 3
    /// readings (~6 s), the widget scrolls "Slow charging" or "Not charging". Unplugging resets it.</summary>
    static void CheckCharger(JsonObject b)
    {
        if ((string?)b["source"] != "usbc") { chgSeen = chgAnnounced = ""; chgCount = 0; return; }
        string r = (string?)b["chargerRating"] ?? "";
        if (r is not ("Slow" or "Not charging")) { chgSeen = ""; chgCount = 0; return; }
        if (r != chgSeen) { chgSeen = r; chgCount = 0; }
        if (++chgCount < 3) return;
        string msg = r == "Slow" ? "Slow charging" : r;
        if (msg == chgAnnounced) return;
        chgAnnounced = msg;
        EmitJob(new JsonObject { ["kind"] = "charger", ["text"] = msg, ["fin"] = engine.Mode, ["kbd"] = "" });
    }

    [STAThread]
    static int Main(string[] args)
    {
        // the admin copy that installs updates: before anything else, as it must not touch the log or act as the helper
        if (args.Length > 0 && args[0] == ElevatedUpdates.Switch) return ElevatedUpdates.Work(args[1..]);
        if (args.Length > 0 && args[0] == WidgetUpdate.Switch) return WidgetUpdate.Work(args[1..]);
        if (args.Length > 0 && args[0] == WidgetUpdate.TaskSwitch) return WidgetUpdate.WorkFromTask(args[1..]);
        if (args.Length == 2 && args[0] == Swap.Switch && int.TryParse(args[1], out int old))
            return Swap.Guard(old, Path.Combine(Path.GetDirectoryName(Environment.ProcessPath)!, "GpuOrbitHelper.exe"));
        if (args.Length > 0 && args[0] == Share.TaskSwitch) return Share.WorkFromTask(args[1..]);
        if (args.Length > 0 && args[0] == AdminScripts.Switch) return AdminScripts.Keep(args[1..]);
        if (args.Length > 0 && args[0] == AdminScripts.TaskSwitch) return AdminScripts.WorkFromTask();
        bool console = args.Contains("--console");
        if (console) { if (!Win.AttachConsole(-1)) Win.AllocConsole(); Log.Console = true; }

        using var single = new Mutex(true, @"Local\gpu-orbit-helper" + Sim.Apart, out bool first);
        if (!first) { Log.Info("another helper is already running; exiting"); return 1; }

        var ver = typeof(Program).Assembly.GetName().Version;
        Log.Info($"GPU Orbit Helper {ver} starting (pid {Environment.ProcessId})");

        if (Sim.On) { Sim.Prepare(); GpuPower.Ask = Sim.GpuWatts; }
        var store = Laptop.Store = Store.Load();
        Services.Defaults(store);
        store.Save();
        Log.Info($"laptop: {Laptop.Model}, keyboard {Laptop.Keyboard}{(Laptop.Tested ? "" : ", not tested on this model")}");
        keyboard = new Keyboard(store, () => engine.Config);
        engine = new Engine(store, EmitJob, cmd => RunKbd(cmd, fromWidget: false));
        battery = new BatteryMon(engine.Config, store) { DgpuOff = () => engine.DgpuOff, Ultimate = () => engine.Ready && engine.Mode == "ultimate" };
        ChargeLimit.Store = store;
        ChargeLimit.CurrentMode = () => engine.Mode;
        ChargeLimit.EmitJob = EmitJob;
        pipe = new PipeServer(Command, OnConnect);
        engine.StateChanged += () => pipe.Broadcast(engine.StateRecord());

        Console.CancelKeyPress += (_, e) => { e.Cancel = true; cts.Cancel(); };
        AppDomain.CurrentDomain.ProcessExit += (_, _) => cts.Cancel();
        HelperWindow.Swiped = right => pipe.Broadcast(new JsonObject { ["t"] = "swipe", ["dir"] = right ? 1 : -1 });
        pipe.Dropped = () => { if (pipe.ClientCount == 0) HelperWindow.Pad(false); };
        HelperWindow.Asked = () => TellLinuxNow("Windows is about to end");
        HelperWindow.SessionEnding = () =>
        {
            string r = engine.CommitMux("Windows is ending");
            if (r != "") Log.Warn("Windows is ending: " + r);
        };
        LimitSync.Seen = () => store.LimitSeen;
        LimitSync.SetSeen = r => { store.LimitSeen = r; store.Save(); };
        LimitSync.Apply = n => ChargeLimit.Request(n);
        Updates.Send = m => pipe.Broadcast(m);
        Updates.EmitJob = EmitJob;
        Updates.CurrentMode = () => engine.Mode;
        WidgetUpdate.Changed = Updates.Publish;
        WidgetUpdate.Gone = () => !pipe.WidgetThere;
        WidgetUpdate.Done = ok => EmitJob(ok
            ? new JsonObject { ["kind"] = "updated", ["fin"] = engine.Mode, ["kbd"] = "" }
            : new JsonObject { ["kind"] = "failed", ["name"] = "Orbit update", ["to"] = engine.Mode, ["fin"] = engine.Mode, ["kbd"] = "once " + Engine.LedFail });
        Swap.Quit = () => cts.CancelAfter(300);
        Swap.Hold = () => store.MuxWritten >= 0 || GhSetting.Busy || Updates.Running;
        Swap.Tidy();
        Swap.Resume();
        Updates.Start(cts.Token);
        DualBoot.Look();
        engine.FromLinux = () => DualBoot.Sharing(store) ? (Share.Settled, GpuSync.Theirs(Share.Linux)) : (true, null);
        Releases.Start(cts.Token);
        HelperWindow.Start();
        pipe.Start(cts.Token);

        Log.Info($"dGPU instance: {DGpu.Id ?? "(not found yet)"}");
        var next = DateTime.UtcNow;
        long tick = 0;
        GpuSync.Pick? sent = null;
        while (!cts.IsCancellationRequested)
        {
            engine.Poll();
            if (++tick % 4 == 1)                 // battery every 2 s
            {
                SyncDevice();
                try
                {
                    if (battery.Poll() is JsonObject b) pipe.Broadcast(b);
                    if (battery.Latest is JsonObject l && l["pct"] is JsonNode p)
                    {
                        // from an int in code, but a double after Math.Round: read it as a number either way
                        ChargeLimit.CheckOnce((int)Convert.ToDouble(p.AsValue().GetValue<object>()), l["ac"]?.GetValue<bool>() ?? false);
                        CheckCharger(l);
                    }
                }
                catch (Exception e) { Log.Warn("battery: " + e.Message); }
                // the fans and the temperature: a new fault scrolls past in red, then the widget says so while it lasts
                if (engine.HardwareOk)
                    try
                    {
                        if (Cooling.Poll(engine.Mode is "hybrid" or "ultimate"))
                            EmitJob(new JsonObject { ["kind"] = "cooling", ["what"] = Cooling.Fault, ["fin"] = engine.Mode, ["kbd"] = "once " + Engine.LedFail });
                    }
                    catch (Exception e) { Log.Warn("cooling: " + e.Message); }
                // from 15 s on: at sign-in G-Helper is still starting
                if (!Sim.On) try { WidgetUpdate.Tick(); } catch (Exception e) { Log.Warn("widget update: " + e.Message); }
            }
            // not only every 2 s after a GPU mode was picked: a restart may be seconds away
            var picked = engine.GpuPicks.Ours;
            if (tick % 4 == 1 || picked != sent || Share.Hurrying)
            {
                sent = picked;
                if (tick > 8 && (DualBoot.Sharing(store) || DualBoot.Quiet) && !Sim.On) try { if (Share.Tick(ForLinux)) { battery.FromFedora(); DualBoot.Look(); } } catch (Exception e) { Log.Warn("share: " + e.Message); }
                if (tick > 30 && DualBoot.Sharing(store) && !Sim.On && Share.Settled) LimitSync.Tick(GhSetting.Read("charge_limit"), ChargeLimit.Applying >= 0 || GhSetting.Busy || store.OnceRestore > 0);
            }
            next += TimeSpan.FromMilliseconds(500);
            var wait = next - DateTime.UtcNow;
            if (wait < TimeSpan.Zero) { next = DateTime.UtcNow; wait = TimeSpan.Zero; }   // after sleep/resume
            try { Task.Delay(wait, cts.Token).Wait(); } catch { break; }
        }
        keyboard.Stop();
        Log.Info("stopping");
        return 0;
    }

    static void TellLinuxNow(string why)
    {
        if (Sim.On || !(DualBoot.Sharing(ChargeLimit.Store) || DualBoot.Quiet)) return;
        long from = Environment.TickCount64;
        if (!Share.Hurry(3500)) Log.Warn($"share: {why}, and Linux couldn't be told everything");
        else if (Environment.TickCount64 - from > 700) Log.Info($"share: {why}: Linux was told first");
    }

    static JsonObject ForLinux()
    {
        var (state, wants, orbit) = DualBoot.Ours;
        var o = new JsonObject { ["os"] = "Windows", ["state"] = state, ["wants"] = wants, ["orbit"] = orbit != "" ? orbit : WidgetUpdate.Installed() };
        if (DualBoot.Quiet) return o;                           // switched off: only that
        (o["history"], o["charge"]) = battery.ForFedora();
        if (LimitSync.Ours is var (limit, rev)) { o["limit"] = limit; o["rev"] = rev; }
        if (engine.GpuPicks.Ours is var (mode, change)) { o["gpu"] = mode; o["gpuRev"] = change; }
        return o;
    }

    /// <summary>What this laptop has and the settings' switches: sent when any of it changes.</summary>
    static void SyncDevice()
    {
        if (!engine.Ready) return;                              // not looked yet
        var d = Services.Device(engine);
        string s = d.ToJsonString();
        if (s == lastDevice) return;
        lastDevice = s;
        Log.Info("device " + s);
        pipe.Broadcast(d);
    }

    static void EmitJob(JsonObject job)
    {
        var msg = new JsonObject { ["t"] = "job", ["job"] = job };
        if (pipe.ClientCount == 0)
        {
            lock (undelivered) undelivered.Add((DateTime.UtcNow, msg));
            return;
        }
        pipe.Broadcast(msg);
    }

    static IEnumerable<JsonObject> OnConnect()
    {
        var list = new List<JsonObject>();
        if (engine.Ready) list.Add(Services.Device(engine));       // first: it decides how the rest is shown
        list.Add(engine.StateRecord());
        list.Add(new JsonObject { ["t"] = "snap" });
        if (battery.Latest is JsonObject b) list.Add((JsonObject)b.DeepClone());
        if (Updates.Latest is JsonObject u) list.Add(u);
        list.Add(Icons.Latest);                                    // before the buttons that use them
        list.Add(Scripts.Latest);
        lock (undelivered)
        {
            foreach (var (at, job) in undelivered)
                if ((DateTime.UtcNow - at).TotalSeconds < 60) list.Add(job);    // e.g. "applied" right after logon
            undelivered.Clear();
        }
        return list;
    }

    /// <summary>The widget couldn't get into the taskbar, so it can't say so there: a notification does. Each problem
    /// is shown once until it clears. Clicking it makes the widget try again.</summary>
    static string TaskbarProblem(string code)
    {
        if (code == lastProblem) return "known";
        lastProblem = code;
        Log.Warn("taskbar: " + (code == "none" ? "the widget is back" : code));
        string? text = code switch
        {
            "none" or "backup" => null,         // back; or visible in a backup spot, where its menu explains
            "symbols" => "Windows changed the taskbar and its details couldn't be looked up. GPU Orbit keeps trying. Click to try now. (T1)",
            "taskband" => "Windows changed the taskbar and GPU Orbit can't find its way in. It needs an update. Click to try again. (T2)",
            "place" => "There's no room for GPU Orbit in this taskbar layout. It needs an update. Click to try again. (T3)",
            "error" => "GPU Orbit hit an error while joining the taskbar. Click to try again. (T4)",
            "paused" => "The taskbar closed twice while GPU Orbit was starting, so it stays off to keep the taskbar working. Click to try again. (T5)",
            _ => "GPU Orbit can't join the taskbar. Click to try again.",
        };
        if (text != null)
            HelperWindow.Notify("GPU Orbit isn't in the taskbar", text, () => { lastProblem = "none"; pipe.Broadcast(new JsonObject { ["t"] = "retry" }); });
        return "ok";
    }
    static string lastProblem = "none";

    static string RunKbd(string cmd, bool fromWidget)
    {
        var store = engine.Store;
        if (!store.Lights && cmd != "release") return "keyboard sync is off";
        if (!Laptop.Animates) return "no keyboard lighting this can animate";
        if (cmd.StartsWith("fade") && !store.DgpuKeyboard) return "dGPU keyboard flash is off";
        // several taskbars (one widget each) send the same job's command: run it once
        lock (undelivered)
        {
            if (fromWidget && cmd == lastKbd && (DateTime.UtcNow - lastKbdAt).TotalMilliseconds < 600) return "duplicate";
            lastKbd = cmd; lastKbdAt = DateTime.UtcNow;
        }
        keyboard.Run(cmd);
        return "ok";
    }

    /// <summary>Commands from the pipe:
    /// ping | state | open | kbd &lt;cmd&gt; | set keyboardSync|dgpuKeyboard 0|1 | gpu eco|standard | mux ultimate|hybrid|cancel</summary>
    static string Command(string line)
    {
        var parts = line.Split(' ', 2, StringSplitOptions.RemoveEmptyEntries);
        string verb = parts[0].ToLowerInvariant(), arg = parts.Length > 1 ? parts[1].Trim() : "";
        switch (verb)
        {
            case "ping": return "pong";
            case "state": return engine.StateRecord().ToJsonString();
            case "open": return GHelper.Open();
            case "kbd": return RunKbd(arg, fromWidget: true);
            case "gpu":
                {
                    if (!engine.HasEco) return "refused: this laptop has no Eco switch";
                    engine.ManualGpu();
                    string target = arg.ToLowerInvariant();
                    string r = GHelper.SetGpu(target);
                    if (r == "sent") engine.ExpectGpu(target == "eco" ? "eco" : "hybrid", manual: true);
                    else engine.ForcePublish();
                    return r;
                }
            case "limit":
                {
                    // "limit N" or "limit 100 once"
                    var la = arg.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                    if (la.Length == 0 || !int.TryParse(la[0], out int lim)) return "usage: limit 40..100 [once]";
                    return ChargeLimit.Request(lim, la.Length > 1 && la[1] == "once");
                }
            case "pad": return HelperWindow.Pad(arg == "1");       // the menu is open (1) or closed (0)
            case "stats": battery.Retry(); DGpu.Retry(); return "ok";            // the menu's "Can't read ...", Try again?
            case "updates": return Updates.Command(arg);          // check | run | system | log | widget: the menu's Updates tile
            case "problem": WidgetUpdate.Problem(arg); return TaskbarProblem(arg);
            case "hello": widgetVersion = arg; WidgetUpdate.Hello(arg); return "ok";                  // the widget, as it connects: its version
            case "widget": return pipe.WidgetThere ? (widgetVersion + " " + WidgetUpdate.Trouble).Trim() : "none";      // the setup waits for it
            case "font": return Fonts.Command(arg, m => pipe.Broadcast(m));       // the settings window's two font buttons
            case "script": return Scripts.Command(arg, m => pipe.Broadcast(m));       // the menu's own buttons
            case "cooling": return arg == "help" ? Cooling.Help() : "usage: cooling help";      // the menu's "Show how?"
            case "ghelper": return arg == "get" ? GHelper.Get() : "usage: ghelper get";
            case "diagnostics":                                  // the settings window's "Copy diagnostics"
                return Services.Copy(Services.Diagnostics(engine, battery, widgetVersion)) ? "copied" : "error: the clipboard is in use";
            case "service":                                      // the settings window's switches
                {
                    var kv = arg.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                    if (kv.Length != 2 || kv[1] is not ("0" or "1")) return "usage: service orbitUpdates|appUpdates|queueUltimate|dual 0|1";
                    bool on = kv[1] == "1";
                    string name = kv[0].ToLowerInvariant();
                    if (name == "queueultimate" && !on && engine.Pending != "") { engine.QueueMux("cancel"); engine.Poll(); }     // while it still may
                    if (name == "dual")
                    {
                        bool did = DualBoot.Want(on);
                        lastDevice = "";                         // also when it didn't: the switch goes back
                        SyncDevice();
                        return did ? "ok" : "refused: dual boot isn't set up here";
                    }
                    if (!Services.Set(engine.Store, name, on)) return "unknown service " + kv[0];
                    if (name == "appupdates" && !Sim.On) Updates.Switched(on);
                    if (name == "orbitupdates" && on) Releases.Look();
                    SyncDevice();
                    return "ok";
                }
            case "dualboot":                                     // the setup has left its note
                DualBoot.Look();
                SyncDevice();
                return "ok";
            case "language":
                if (!Services.SetLanguage(engine.Store, arg)) return "usage: language auto|en|de|fr|es|pt|zh-Hans|zh-Hant|ja|tr";
                SyncDevice();
                return "ok";
            case "sim":
                if (!Sim.On) return "refused: this is the real laptop";
                if (arg != "stop") return Sim.Command(arg);
                cts.CancelAfter(300);                            // once the reply is out
                return "ok";
            case "fnlock":
                if (arg is not ("0" or "1")) return "usage: fnlock 0|1";
                string fr = FnLock.Request(arg == "1", () => engine.Poll(), () =>
                {
                    EmitJob(new JsonObject { ["kind"] = "failed", ["name"] = "Fn Lock", ["to"] = engine.Mode, ["fin"] = engine.Mode,
                                             ["why"] = "not applied", ["kbd"] = "cancel " + Engine.LedFail });
                    engine.ForcePublish();
                });
                engine.ForcePublish();
                return fr;
            case "swipe":                     // act as a swipe over the pill under the pointer
                pipe.Broadcast(new JsonObject { ["t"] = "swipe", ["dir"] = arg == "left" ? -1 : 1 });
                return "ok";
            case "testjob":       // debug: play a job on the widget (failed | limit | slow | notcharging | fnlock | fnunlock | cooling)
                if (arg == "cooling")
                {
                    EmitJob(new JsonObject { ["kind"] = "cooling", ["what"] = "all", ["fin"] = engine.Mode, ["kbd"] = "" });
                    return "ok";
                }
                if (arg is "fnlock" or "fnunlock")
                {
                    EmitJob(new JsonObject { ["kind"] = "fnlock", ["on"] = arg == "fnlock", ["fin"] = engine.Mode, ["kbd"] = "" });
                    return "ok";
                }
                if (arg is "slow" or "notcharging")
                {
                    EmitJob(new JsonObject { ["kind"] = "charger", ["text"] = arg == "slow" ? "Slow charging" : "Not charging",
                                             ["fin"] = engine.Mode, ["kbd"] = "" });
                    return "ok";
                }
                EmitJob(arg == "limit"
                    ? new JsonObject { ["kind"] = "limit", ["to"] = 100, ["fin"] = engine.Mode, ["kbd"] = "" }
                    : new JsonObject { ["kind"] = "failed", ["name"] = "Limit", ["to"] = engine.Mode, ["fin"] = engine.Mode, ["kbd"] = "" });
                return "ok";
            case "reboot":
                {
                    // the menu's Pending actions bar, after its own "Reboot now?": only while a mode is queued, or
                    // an update waits for a restart.
                    // A normal restart (no /f): apps with unsaved work can still hold it up.
                    // "linux": to install Orbit there. Which system starts is picked in the boot menu, nothing here changes that.
                    bool queued = engine.Pending != "", linux = arg == "linux" && !queued && DualBoot.Wanted;
                    if (!queued && !linux && !Updates.RebootWanted) return "refused: nothing is queued";
                    Log.Info($"reboot: asked from the menu, {(queued ? engine.Pending + " queued" : linux ? "to install Orbit on Linux" : "to finish updating")}");
                    string cr = queued ? engine.BeginRestart() : "";
                    if (cr != "") { Log.Warn("reboot: " + cr); engine.Poll(); return cr; }
                    if (Sim.On) { Sim.Restart(); return "simulated: restarting"; }
                    TellLinuxNow("restart from the menu");
                    try
                    {
                        using var p = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("shutdown.exe", "/r /t 0")
                            { UseShellExecute = false, CreateNoWindow = true });
                        if (p != null && (!p.WaitForExit(5000) || p.ExitCode == 0)) return "rebooting";
                        Log.Warn($"reboot: shutdown.exe failed ({p?.ExitCode})");
                    }
                    catch (Exception e) { Log.Warn("reboot: " + e.Message); }
                    if (queued) engine.RestartFailed();
                    return "error: the restart didn't start";
                }
            case "optimized":
                if (arg is not ("0" or "1")) return "usage: optimized 0|1";
                return engine.SetOptimized(arg == "1");
            case "profile":
                return engine.SetProfile(arg.ToLowerInvariant());        // silent | balanced | turbo | a custom mode's number
            case "mux":
                {
                    string r = engine.QueueMux(arg.ToLowerInvariant());
                    Log.Info($"mux {arg}: {r}");
                    engine.Poll();          // play the queue/cancel job now
                    return r;
                }
            case "set":
                {
                    var kv = arg.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                    if (kv.Length != 2 || kv[1] is not ("0" or "1")) return "usage: set keyboardSync|dgpuKeyboard 0|1";
                    bool on = kv[1] == "1";
                    var s = engine.Store;
                    if (kv[0].Equals("keyboardSync", StringComparison.OrdinalIgnoreCase))
                    {
                        (s.KeyboardSync, s.KeyboardAsked) = (on, true);
                        if (!on) keyboard.Run("release");
                    }
                    else if (kv[0].Equals("dgpuKeyboard", StringComparison.OrdinalIgnoreCase)) s.DgpuKeyboard = on;
                    else return "unknown setting " + kv[0];
                    s.Save();
                    engine.NotifySettingsChanged();
                    return "ok";
                }
            default: return "unknown command";
        }
    }
}

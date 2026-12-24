using System.Diagnostics;

namespace GpuOrbit;

/// <summary>
/// Keyboard Aura animations: a port of kbd.py.
///   seq &lt;hex&gt; restore   2 pulses, then the user's lighting      apply &lt;hex&gt;  arrived-in-mode, 2 pulses
///   once &lt;hex&gt;          gentle profile pulse                       fade &lt;hex&gt;   quiet dGPU fade (no pulses)
///   cancel [hex]          1 warning pulse                            release      fade back to the user's lighting
///   wake                  (Linux-only deferred re-apply; logged, nothing to do here)
/// Clock-driven: every frame computes where the curve should be now. Colours mix in gamma-2.2 space.
/// A newer command takes over from the colour currently on the keys. HID is only written during an
/// animation; at the end G-Helper's own lighting (mode, colours, speed, brightness) is put back.
/// A keyboard with a colour per key gets travelling versions of them (PerKey.cs); one that has a single fixed colour, or
/// takes its colour from the firmware, gets none. The 2024 and later Strix and SCAR get every colour through their LampArray (Lamps.cs).
/// </summary>
sealed class Keyboard
{
    const double Dim = 0.32, Half = 0.28, QuietHold = 0.9, Gamma = 2.2;
    const int FrameMs = 16;
    const int SettleMs = 150;      // direct-mode settle before the curve starts

    readonly Store store;
    readonly Func<GhConfig> config;
    readonly AuraHid hid = new();
    Lamps? lamps;                 // the keyboard's LampArray, on the models that need it
    readonly object gate = new();
    CancellationTokenSource? cts;
    Task running = Task.CompletedTask;

    // what's on the keys and what to put back
    (double r, double g, double b) cur;
    Saved? saved;                 // non-null while an animation owns the keyboard
    bool brightRaised;            // we switched the backlight on to animate from "off"

    sealed record Saved(int Mode, (byte r, byte g, byte b) C1, (byte r, byte g, byte b) C2, int Speed, int Bright);

    public Keyboard(Store store, Func<GhConfig> config) { this.store = store; this.config = config; }

    public void Run(string cmdLine)
    {
        Log.Info((Sim.On ? "kbd, simulated: " : "kbd: ") + cmdLine);
        if (!Laptop.Animates || (Sim.On && Laptop.Keyboard != "keys" && Lamps.Stand == null)) return;      // simulated, per key: played to nobody (tests)
        lock (gate)
        {
            cts?.Cancel();
            var my = new CancellationTokenSource();
            cts = my;
            var prev = running;
            running = Task.Run(async () =>
            {
                try { await prev; } catch { }
                if (my.IsCancellationRequested) return;
                try { Execute(cmdLine, my.Token); }
                catch (Exception e) { Log.Error("kbd: " + e.Message); }
            });
        }
    }

    public void Stop()
    {
        lock (gate) cts?.Cancel();
        try { if (running.Wait(1000) && lamps?.Held == true && saved != null) Restore(); } catch { }      // the firmware wouldn't take them back itself
        lamps?.Dispose();
        hid.Dispose();
    }

    // ---------------- commands ----------------

    void Execute(string line, CancellationToken ct)
    {
        var p = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        if (p.Length == 0) return;
        string cmd = p[0];
        var arg = p.Length > 1 ? Rgb(p[1]) : ((double, double, double)?)null;

        if (cmd == "wake") return;
        if (!Sim.On && !hid.Open()) { Log.Warn("kbd: keyboard HID not available"); return; }
        if (saved == null && Laptop.LampKeyboard && (lamps == null || lamps.Broken))
        {
            lamps?.Dispose();
            lamps = Lamps.Open(hid);
        }
        if (Laptop.Keyboard == "keys") { Waves(cmd, arg, p.Length > 3 ? Rgb(p[3]) : null, ct); return; }

        bool interrupted = saved != null;   // a previous animation was cut short mid-fade
        if (cmd == "release")
        {
            if (saved == null) return;
            if (!Animate(new() { (0, cur), (0.4, Rest(saved)) }, ct)) return;
            Restore();
            return;
        }

        var s = Capture(interrupted);
        if (s == null) return;
        var start = interrupted ? cur : Start(s);
        var rest = Rest(s);
        double settled = interrupted ? 0 : Settle(start, ct);
        bool done = cmd switch
        {
            "seq" when arg != null => Animate(PulseKeys(start, arg.Value, 0.22, 0.24, 2, rest), ct, settled),
            "apply" when arg != null => Animate(PulseKeys(start, arg.Value, 0.0, 0.26, 2, rest, 0.3), ct),
            "once" when arg != null => Animate(PulseKeys(start, arg.Value, 0.0, 0.45, 1, rest, 0.55, 0.42, 0.55), ct),
            "fade" when arg != null => Animate(new()
            {
                (0, start), (0.22, start), (0.46, arg.Value), (0.46 + QuietHold, arg.Value), (0.46 + QuietHold + 0.22, rest),
            }, ct, settled),
            "cancel" => Animate(PulseKeys(start, arg ?? Rgb("ff7a00"), 0.22, 0.24, 1, rest), ct, settled),
            _ => true,
        };
        if (done) Restore();
    }

    // ---------------- a colour per key ----------------

    (double r, double g, double b)[] deck = new (double, double, double)[PerKey.Count];      // what is on the keys now

    /// <summary>What G-Helper has on the keys, or on the lamps: a colour for each, its gradient, or one colour. Black while the backlight is off.</summary>
    (double r, double g, double b)[] RestDeck(Saved s)
    {
        var at = lamps?.At ?? PerKey.At;
        var own = s.Mode == PerKey.Custom ? config().KeyColors(at.Length) : null;
        var rest = new (double r, double g, double b)[at.Length];
        for (int k = 0; k < rest.Length; k++)
            rest[k] = s.Bright == 0 ? default : own != null ? Rgb(own[k]) : s.Mode != Gradient ? Dbl(s.C1)
                : lamps != null ? Between(s, Math.Clamp(lamps.Across[k], 0, 1)) : at[k] is { } p ? Between(s, Math.Min(3, (int)(p.x * 4)) / 3.0) : Dbl(s.C1);
        return rest;
    }

    void Waves(string cmd, (double, double, double)? colour, (double, double, double)? mode, CancellationToken ct)
    {
        bool interrupted = saved != null;
        if (cmd == "release" && !interrupted) return;
        if (PerKey.For(cmd, colour, mode, lamps?.At) is not { } wave) return;
        if (Capture(interrupted) is not { } s) return;
        var rest = RestDeck(s);
        if (!interrupted || deck.Length != rest.Length) deck = ((double r, double g, double b)[])rest.Clone();
        var start = ((double r, double g, double b)[])deck.Clone();
        hid.Forget();                                       // somebody else may have written since
        lamps?.Forget();
        var sw = Stopwatch.StartNew();
        int frames = 0;
        timeBeginPeriod(1);
        try
        {
            for (double t = 0; t < wave.End; frames++)
            {
                if (ct.IsCancellationRequested) return;     // the newer command starts from the deck as it is
                t = sw.Elapsed.TotalSeconds;
                PerKey.Frame(wave, t, start, rest, deck);
                if (lamps != null) lamps.Send(Array.ConvertAll(deck, Bytes));
                else hid.DirectKeys(Array.ConvertAll(deck, Bytes));
                FrameWait(PerKey.FrameMs);
            }
        }
        finally { timeEndPeriod(1); }
        Log.Info($"kbd: per key, {frames} frames in {sw.ElapsedMilliseconds} ms");
        Restore();                                          // Custom: its colours are on the keys already
    }

    /// <summary>Save the user's lighting once, before the first override, and take the keyboard.</summary>
    Saved? Capture(bool interrupted)
    {
        if (saved != null) return saved;
        var cfg = config();
        cfg.Refresh();
        bool ac = Power.OnAC();
        var s = new Saved(cfg.AuraMode, Bytes(Rgb(cfg.AuraColor)), Bytes(Rgb(cfg.AuraColor2)), cfg.AuraSpeed, cfg.KeyboardBrightness(ac));
        if (s.Mode is >= 20 and not (Gradient or PerKey.Custom))
            Log.Warn($"kbd: G-Helper lighting mode {s.Mode} is a software effect; G-Helper will re-take the keys after the animation");
        saved = s;
        Log.Info($"kbd: saved lighting mode={s.Mode} colour={Hex(s.C1)} speed={s.Speed} brightness={s.Bright}");
        if (lamps != null)
        {
            lamps.Take(Lamps.Power(cfg, ac));
            lamps.Send(Array.ConvertAll(RestDeck(s), Bytes));       // as they were, before anything moves
            last = (1, 2, 3);
        }
        // No 5D BC 01 "direct init": it blanks the keys for ~50 ms (a visible blink). The controller takes
        // direct colour packets without it. G-Helper only sends it when the backlight is switched on.
        if (Environment.GetEnvironmentVariable("GPU_ORBIT_DIRECT_INIT") == "1" && !hid.DirectInit())
            Log.Warn("kbd: direct-colour init failed");
        if (s.Bright == 0)
        {
            if (lamps != null) { }          // black already
            else if (Laptop.Keyboard == "keys") { hid.Forget(); hid.DirectKeys(new (byte, byte, byte)[PerKey.Count]); }
            else Direct((0, 0, 0));         // black first, so switching on shows nothing
            hid.Brightness(3);
            brightRaised = true;
        }
        return s;
    }

    const int Gradient = 24;                                // from the second colour to the first, in four steps
    static (double r, double g, double b) Between(Saved s, double t) =>
        (s.C2.r + (s.C1.r - s.C2.r) * t, s.C2.g + (s.C1.g - s.C2.g) * t, s.C2.b + (s.C1.b - s.C2.b) * t);

    /// <summary>G-Helper draws these two once, so nobody else puts them back.</summary>
    void RestoreZones(Saved s)
    {
        if (Laptop.Keyboard != "zones" || s.Mode is not (Gradient or PerKey.Custom)) return;
        hid.FourZones(s.Mode == PerKey.Custom ? config().KeyColors(8).Select(c => Bytes(Rgb(c))).ToArray()
            : new[] { 0, 1, 2, 3, 2, 3, 1, 0 }.Select(i => Bytes(Between(s, i / 3.0))).ToArray());
    }

    static (double, double, double) Start(Saved s) => s.Bright == 0 ? (0, 0, 0) : Dbl(s.C1);
    static (double, double, double) Rest(Saved s) => s.Bright == 0 ? (0, 0, 0) : Dbl(s.C1);

    /// <summary>Put G-Helper's own lighting back, exactly as G-Helper applies it.</summary>
    void Restore()
    {
        var s = saved;
        if (s == null) return;
        if (s.Bright == 0)
        {
            // keys are black: switch the backlight off first, then the mode, so nothing flashes
            hid.Brightness(0);
            if (s.Mode < 20) lamps?.Give();
            if (s.Mode < 20) hid.HardwareMode((byte)s.Mode, s.C1, s.C2, s.Speed);
            Log.Info("kbd: restored (backlight off)");
        }
        else
        {
            if (s.Mode < 20) lamps?.Give();
            if (s.Mode < 20) hid.HardwareMode((byte)s.Mode, s.C1, s.C2, s.Speed);
            if (lamps == null) RestoreZones(s);
            else if (s.Mode is Gradient or PerKey.Custom) lamps.Send(Array.ConvertAll(RestDeck(s), Bytes));     // G-Helper holds the lamps for these too
            if (brightRaised) hid.Brightness(s.Bright);
            Log.Info($"kbd: restored mode {s.Mode} {Hex(s.C1)}");
        }
        saved = null;
        brightRaised = false;
    }

    // ---------------- curves ----------------

    static List<(double t, (double, double, double) c)> PulseKeys((double, double, double) start, (double, double, double) target,
        double tIn, double fade, int pulses, (double, double, double)? backTo = null, double backTime = 0.22,
        double half = Half, double dim = Dim)
    {
        var dark = (target.Item1 * dim, target.Item2 * dim, target.Item3 * dim);
        var keys = new List<(double, (double, double, double))> { (0, start), (tIn, start), (tIn + fade, target) };
        double t = tIn + fade;
        for (int i = 0; i < pulses; i++)
        {
            keys.Add((t + half, dark));
            keys.Add((t + 2 * half, target));
            t += 2 * half;
        }
        if (backTo != null) keys.Add((t + backTime, backTo.Value));
        return keys;
    }

    internal static double Ease(double u) => 0.5 - 0.5 * Math.Cos(Math.PI * u);

    internal static (double, double, double) Mix((double r, double g, double b) a, (double r, double g, double b) b, double t)
    {
        static double P(double v) => Math.Pow(v / 255.0, 1 / Gamma);
        static double L(double v) => 255.0 * Math.Pow(Math.Clamp(v, 0, 1), Gamma);
        return (L(P(a.r) + (P(b.r) - P(a.r)) * t), L(P(a.g) + (P(b.g) - P(a.g)) * t), L(P(a.b) + (P(b.b) - P(a.b)) * t));
    }

    /// <summary>Returns false if a newer command took over (the keys stay where they are).</summary>
    bool Animate(List<(double t, (double, double, double) c)> keys, CancellationToken ct, double settled = 0)
    {
        double skip = (keys.Count > 1 && keys[1].c == keys[0].c) ? Math.Min(settled, keys[1].t) : 0;
        timeBeginPeriod(1);          // 1 ms timer resolution while animating (default 15.6 ms halves the frame rate)
        try { return AnimateCore(keys, ct, skip); } finally { timeEndPeriod(1); }
    }

    bool AnimateCore(List<(double t, (double, double, double) c)> keys, CancellationToken ct, double skip)
    {
        var sw = Stopwatch.StartNew();
        timings.Clear();
        timingClock.Restart();
        double end = keys[^1].t;
        int frames = 0;
        while (true)
        {
            if (ct.IsCancellationRequested) return false;
            double t = sw.Elapsed.TotalSeconds + skip;
            if (t >= end) { Direct(keys[^1].c); break; }
            int i = 0;
            while (i < keys.Count - 2 && keys[i + 1].t <= t) i++;
            var (ta, ca) = keys[i];
            var (tb, cb) = keys[i + 1];
            double u = tb <= ta ? 0 : (t - ta) / (tb - ta);
            Direct(Mix(ca, cb, Ease(Math.Clamp(u, 0, 1))));
            frames++;
            FrameWait();
        }
        timingClock.Stop();
        Log.Info($"kbd: {frames} frames in {sw.ElapsedMilliseconds} ms");
        if (timings.Count > 1)
        {
            // first 12 frames (gap since previous frame / write time), then worst gap and write over the rest
            var sb = new System.Text.StringBuilder("kbd: timing first frames (gap/write ms):");
            for (int i = 0; i < Math.Min(12, timings.Count); i++)
                sb.Append($" {(i == 0 ? timings[0].at : timings[i].at - timings[i - 1].at):F0}/{timings[i].write:F1}");
            double maxGap = 0, maxWrite = 0;
            for (int i = 1; i < timings.Count; i++)
            {
                maxGap = Math.Max(maxGap, timings[i].at - timings[i - 1].at);
                maxWrite = Math.Max(maxWrite, timings[i].write);
            }
            sb.Append($" | worst gap {maxGap:F0} ms, worst write {maxWrite:F1} ms");
            Log.Info(sb.ToString());
        }
        return true;
    }

    [System.Runtime.InteropServices.DllImport("winmm.dll")] static extern uint timeBeginPeriod(uint ms);
    [System.Runtime.InteropServices.DllImport("winmm.dll")] static extern uint timeEndPeriod(uint ms);

    /// <summary>After switching the controller into direct-colour mode, keep writing the colour that is
    /// already on the keys for a moment, so the curve doesn't start while the controller is still settling.</summary>
    double Settle((double, double, double) c, CancellationToken ct)
    {
        var sw = Stopwatch.StartNew();
        timeBeginPeriod(1);
        try
        {
            while (sw.ElapsedMilliseconds < SettleMs && !ct.IsCancellationRequested)
            {
                last = (1, 2, 3);           // force the write
                Direct(c);
                FrameWait();
            }
        }
        finally { timeEndPeriod(1); }
        return sw.Elapsed.TotalSeconds;
    }

    // per-frame write timings for the log: (ms since animation start, write duration ms)
    readonly List<(double at, double write)> timings = new();
    readonly Stopwatch timingClock = new();

    // Frame pacing: a high-resolution waitable timer (Windows 11 may ignore timeBeginPeriod for
    // background processes, which doubled the frame interval to ~31 ms).
    [System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)]
    static extern IntPtr CreateWaitableTimerExW(IntPtr sa, IntPtr name, uint flags, uint access);
    [System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)]
    static extern bool SetWaitableTimer(IntPtr h, ref long due, int period, IntPtr cb, IntPtr arg, bool resume);
    [System.Runtime.InteropServices.DllImport("kernel32.dll")]
    static extern uint WaitForSingleObject(IntPtr h, uint ms);
    IntPtr frameTimer;

    void FrameWait(int ms = FrameMs)
    {
        if (frameTimer == IntPtr.Zero)
            frameTimer = CreateWaitableTimerExW(IntPtr.Zero, IntPtr.Zero, 0x2 /* HIGH_RESOLUTION */, 0x1F0003);
        long due = -ms * 10_000L;      // relative, 100 ns units
        if (frameTimer != IntPtr.Zero && SetWaitableTimer(frameTimer, ref due, 0, IntPtr.Zero, IntPtr.Zero, false))
            WaitForSingleObject(frameTimer, 100);
        else Thread.Sleep(ms);
    }

    (byte, byte, byte) last = (1, 2, 3);
    void Direct((double r, double g, double b) c)
    {
        cur = c;
        var bytes = Bytes(c);
        if (bytes == last) return;
        last = bytes;
        long t0 = Stopwatch.GetTimestamp();
        if (lamps != null) lamps.Fill(bytes);
        else if (Laptop.Keyboard == "zones") hid.DirectZones(bytes.Item1, bytes.Item2, bytes.Item3);
        else hid.Direct(bytes.Item1, bytes.Item2, bytes.Item3);
        double ms = (Stopwatch.GetTimestamp() - t0) * 1000.0 / Stopwatch.Frequency;
        if (timingClock.IsRunning && timings.Count < 400) timings.Add((timingClock.Elapsed.TotalMilliseconds, ms));
    }

    // ---------------- colour helpers ----------------

    static (double, double, double) Rgb(string hex)
    {
        hex = hex.TrimStart('#');
        if (hex.Length == 8) hex = hex[2..];
        if (hex.Length != 6) return (255, 255, 255);
        return (Convert.ToInt32(hex[..2], 16), Convert.ToInt32(hex[2..4], 16), Convert.ToInt32(hex[4..], 16));
    }
    static (byte, byte, byte) Bytes((double r, double g, double b) c) =>
        ((byte)Math.Clamp(Math.Round(c.r), 0, 255), (byte)Math.Clamp(Math.Round(c.g), 0, 255), (byte)Math.Clamp(Math.Round(c.b), 0, 255));
    static (double, double, double) Dbl((byte r, byte g, byte b) c) => (c.r, c.g, c.b);
    static string Hex((byte r, byte g, byte b) c) => $"{c.r:x2}{c.g:x2}{c.b:x2}";
}

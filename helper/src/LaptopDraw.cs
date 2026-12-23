namespace GpuOrbit;

/// <summary>
/// The laptop's draw while plugged in and not charging. Nothing here measures that: the AMD meter's "System Power" is a
/// constant 63.5 W plus a trace of the processor's (found 2026-12-22), and Windows' own Power Meter repeats the battery's rate.
/// So: the processor and built-in graphics as measured now, plus the rest (screen, memory, SSD, fans), which is learned on
/// battery, where the battery's rate minus the processor's is exactly that. Only while the dGPU is off, or it would count
/// as rest. An awake dGPU is measured in Ultimate only (GpuPower): elsewhere
/// asking it would keep it awake.
/// </summary>
sealed class LaptopDraw
{
    const double WindowS = 60, SettleS = 30;                    // the battery's gauge itself only updates every 15-30 s
    double t0 = double.NaN, last = double.NaN, battery, processor;
    int n;

    /// <summary>Watts of everything but the processor and the dGPU; 0 = not learned yet.</summary>
    public double Rest { get; private set; }
    public Action<double> Learned = _ => { };

    public LaptopDraw(double rest) => Rest = rest is >= 1 and <= 60 ? rest : 0;

    /// <summary>Every reading. batteryW: what the battery gives (positive), or null when plugged in or unknown.</summary>
    public void Learn(double t, double? batteryW, double? processorW, bool dgpuOff)
    {
        bool gap = t - last > 10;                               // slept, or stalled
        last = t;
        if (batteryW is not double b || processorW is not double p || !dgpuOff || b <= 0.5) { t0 = double.NaN; return; }
        if (double.IsNaN(t0) || gap) { t0 = t + SettleS; battery = processor = 0; n = 0; }
        if (t < t0) return;                                     // just unplugged, or the dGPU just went off
        battery += b; processor += p; n++;
        if (t - t0 < WindowS) return;
        double rest = (battery - processor) / n;
        t0 = t; battery = processor = 0; n = 0;
        if (rest is < 1 or > 60) return;
        Rest = Rest <= 0 ? rest : Rest + (rest - Rest) * 0.1;   // ~10 min of battery use
        Learned(Rest);
    }

    /// <summary>Whole watts (-1: no meter), and what isn't in them: "gpu", "rest" (not learned yet) or "".</summary>
    public (int watts, string missing) Now(double? processorW, bool dgpuOff, double? dgpuW) =>
        processorW is not double p ? (-1, "") :
        ((int)Math.Round(p + Rest + (dgpuW ?? 0)), !dgpuOff && dgpuW is null ? "gpu" : Rest <= 0 ? "rest" : "");
}

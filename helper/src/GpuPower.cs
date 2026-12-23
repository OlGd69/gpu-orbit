using System.Runtime.InteropServices;

namespace GpuOrbit;

/// <summary>
/// The dGPU's power from NVIDIA's own library (NVML), in Ultimate only. There the dGPU
/// runs the screen and never sleeps; in any other mode asking would keep it awake, so the library isn't even loaded.
/// Read on another thread: a driver that hangs must not hold up the helper.
/// </summary>
static class GpuPower
{
    [DllImport("nvml.dll"), DefaultDllImportSearchPaths(DllImportSearchPath.System32)] static extern int nvmlInit_v2();
    [DllImport("nvml.dll"), DefaultDllImportSearchPaths(DllImportSearchPath.System32)] static extern int nvmlShutdown();
    [DllImport("nvml.dll"), DefaultDllImportSearchPaths(DllImportSearchPath.System32)] static extern int nvmlDeviceGetHandleByIndex_v2(uint i, out IntPtr dev);
    [DllImport("nvml.dll"), DefaultDllImportSearchPaths(DllImportSearchPath.System32)] static extern int nvmlDeviceGetPowerUsage(IntPtr dev, out uint mW);

    /// <summary>One reading in watts, or null. Replaced in tests.</summary>
    public static Func<double?> Ask = Nvml;
    static int busy, failures;
    static double watts = double.NaN;
    static long at, retryAt;
    static bool open;
    static IntPtr dev;

    /// <summary>Every 2 s. Null outside Ultimate, and when there is no recent reading.</summary>
    public static double? Read(bool ultimate)
    {
        long now = Environment.TickCount64;
        if (!ultimate) { Volatile.Write(ref watts, double.NaN); return null; }
        if (now >= Volatile.Read(ref retryAt) && Interlocked.CompareExchange(ref busy, 1, 0) == 0)
            Task.Run(() =>
            {
                double? w = null;
                try { w = Ask(); }
                catch (Exception e) { if (failures == 0) Log.Warn("dGPU power: " + e.Message); }
                if (w is double x and >= 0 and < 400)
                {
                    double was = Volatile.Read(ref watts);
                    Volatile.Write(ref watts, double.IsNaN(was) ? x : was + (x - was) * 0.4);
                    Volatile.Write(ref at, Environment.TickCount64);
                    if (failures != 0 || double.IsNaN(was)) Log.Info($"dGPU power: {x:0.0} W");
                    failures = 0;
                }
                else if (++failures >= 3) Volatile.Write(ref retryAt, Environment.TickCount64 + 60_000);    // not supported, or the driver is being updated
                Volatile.Write(ref busy, 0);
            });
        double v = Volatile.Read(ref watts);
        return double.IsNaN(v) || now - Volatile.Read(ref at) > 10_000 ? null : v;
    }

    static double? Nvml()
    {
        if (!open)
        {
            int r = nvmlInit_v2();
            if (r != 0) throw new Exception($"NVML {r}");
            r = nvmlDeviceGetHandleByIndex_v2(0, out dev);
            if (r != 0) { nvmlShutdown(); throw new Exception($"NVML device {r}"); }
            open = true;
        }
        int p = nvmlDeviceGetPowerUsage(dev, out uint mW);
        if (p == 0) return mW / 1000.0;
        nvmlShutdown();
        open = false;
        throw new Exception($"NVML power {p}");
    }
}

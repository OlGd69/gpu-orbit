using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>
/// Notices when the laptop's embedded controller (EC) loses the fans or the processor's temperature. It runs the cooling by itself,
/// so nothing else in Windows says so. Read-only: the values G-Helper shows, judged as it does (GetFan, GetCPUTemp).
/// A fault is one of these, once it has lasted:
///  - a reading that has worked on this laptop fails (15 s);
///  - the processor's fan stands still at 85 °C or more (30 s);
///  - fans and temperature all stay exactly the same for 5 minutes while the processor's power changes a lot. Not from 85 °C on: a
///    processor held at its limit does that too.
/// </summary>
static class Cooling
{
    const uint CpuFan = 0x00110013, GpuFan = 0x00110014, CpuTemp = 0x00120094;

    /// <summary>"" | cpufan | gpufan | fans | cputemp | all (fans and temperature)</summary>
    public static string Fault { get; private set; } = "";
    /// <summary>For diagnostics: "61 °C, fans 24 26" (hundreds of turns a minute).</summary>
    public static string LastRead { get; private set; } = "not asked";

    static readonly Judge judge = new(Laptop.Has);

    /// <summary>Every 2 s, while the firmware answers at all. dgpu: it is on; with it off its fan may have nothing to say.
    /// True for a fault just found.</summary>
    public static bool Poll(bool dgpu)
    {
        double t = Environment.TickCount64 / 1000.0;
        int? temp = Acpi.Get(CpuTemp, quiet: true), cpu = Acpi.Get(CpuFan, quiet: true), gpu = Acpi.Get(GpuFan, quiet: true);
        static string S(int? v) => v?.ToString() ?? "no answer";
        LastRead = $"{S(temp)} °C, fans {S(cpu)} {S(gpu)}";
        string now = judge.Step(t, temp, cpu, gpu, PackagePower.Last, dgpu);
        if (now == Fault) return false;
        if (now == "") Log.Info($"cooling: readings are back ({LastRead})");
        else Log.Warn($"cooling: {now} fault, {judge.Why} ({LastRead}, processor {PackagePower.Last ?? -1:0} W)");
        Fault = now;
        return now != "";
    }

    /// <summary>ASUS's own steps: how long to hold the power button differs between models.</summary>
    public static string Help()
    {
        if (Sim.Apart != "") return "simulated: the steps";      // a test in the background opens nothing
        try
        {
            using var p = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("https://www.asus.com/support/faq/1050239/") { UseShellExecute = true });
            return "ok";
        }
        catch (Exception e) { Log.Warn("cooling: " + e.Message); return "error: no browser"; }
    }

    /// <summary>The rules alone, with the time handed in. has(what, works): whether this laptop ever gave that reading.</summary>
    public sealed class Judge(Func<string, bool, bool> has)
    {
        const double Lost = 15, Still = 30, Frozen = 300, Hot = 85, Swing = 15;
        readonly Dictionary<string, double> since = new();
        double last = double.NaN, sameSince, low, high;
        (int, int, int) same;
        public string Why { get; private set; } = "";

        bool Lasts(string what, bool on, double t, double wait)
        {
            if (!on) { since.Remove(what); return false; }
            since.TryAdd(what, t);
            return t - since[what] >= wait;
        }

        static int Fan(int? raw) => raw is not int v || (v & 0xFFFF) > 120 || (v & 0xFFFF) == 0 && v < 0 ? -1 : v & 0xFFFF;

        public string Step(double t, int? rawTemp, int? rawCpu, int? rawGpu, double? watts, bool dgpu)
        {
            if (t - last > 10 || double.IsNaN(last)) { since.Clear(); sameSince = t; same = (-9, -9, -9); }      // slept: all of it anew
            last = t;
            int temp = rawTemp is > 0 and < 125 ? rawTemp.Value : -1, cpu = Fan(rawCpu), gpu = Fan(rawGpu);

            // a fan counts from the first time it was seen turning
            bool noTemp = Lasts("temp", has("cputemp", temp > 0) && temp < 0, t, Lost);
            bool noCpu = Lasts("cpu", has("cpufan", cpu > 0) && cpu < 0, t, Lost);
            bool noGpu = Lasts("gpu", has("gpufan", gpu > 0) && gpu < 0 && dgpu, t, Lost);
            bool stopped = Lasts("stopped", has("cpufan", false) && cpu == 0 && temp >= Hot, t, Still);

            if ((temp, cpu, gpu) != same) { same = (temp, cpu, gpu); sameSince = t; low = double.MaxValue; high = 0; }
            if (watts is double w) { low = Math.Min(low, w); high = Math.Max(high, w); }
            bool frozen = temp is > 0 and < (int)Hot && t - sameSince >= Frozen && high - low >= Swing;

            Why = frozen ? "the readings stand still" : noTemp || noCpu || noGpu ? "no reading" : stopped ? "the fan stands still" : "";
            bool c = noCpu || stopped;
            return frozen || noTemp && (c || noGpu) ? "all" : noTemp ? "cputemp" : c && noGpu ? "fans" : c ? "cpufan" : noGpu ? "gpufan" : "";
        }
    }
}

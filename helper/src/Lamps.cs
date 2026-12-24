using System.Buffers.Binary;
using System.Runtime.InteropServices;
using System.Text.Json;
using Microsoft.Win32.SafeHandles;

namespace GpuOrbit;

/// <summary>One report in or out of a LampArray. Set gets the report as it is, without padding.</summary>
interface ILampPort : IDisposable
{
    byte Base { get; }
    string Id { get; }
    bool Set(byte[] report);
    byte[]? Get(byte id);
}

/// <summary>
/// The 2024 and later Strix and SCAR keyboards, lit through HID LampArray (as G-Helper's AsusLampArray.cs). Their light bar, and
/// with some firmware the whole keyboard, ignores the 5D BC packets of Hid.cs. A LampArray says itself how many lamps it has and
/// where each one is. An animation takes the array over from the firmware (Take); Give hands it back.
/// Reports, from a base of 0x00 or 0x40: +1 how many lamps, +2 pick a lamp, +3 its place and purpose, +4 colours for up to 8
/// lamps, +6 who is in control (1 the firmware, 0 us).
/// The places are read once and kept in lamps.json: reading them takes two reports for each lamp.
/// </summary>
sealed class Lamps : IDisposable
{
    const int Multi = 8, Most = 512;
    const int KeyPurpose = 0x01;                            // lights a key; else the light bar or the logo

    /// <summary>For tests: stands in for the keyboard's array.</summary>
    public static Func<ILampPort?>? Stand { get; set; }
    /// <summary>For diagnostics: "104 lamps", or why not.</summary>
    public static string Found { get; private set; } = "";

    readonly ILampPort port;
    readonly AuraHid aura;
    (byte r, byte g, byte b)[]? last;

    /// <summary>Where each lamp is: x and y in 0..1 over the keys, as PerKey.At has them. The bar's and logo's lie at the nearest edge.</summary>
    public (double x, double y)?[] At { get; private set; } = Array.Empty<(double, double)?>();
    /// <summary>Its place from left to right among its own kind, which G-Helper blends its gradient by.</summary>
    public double[] Across { get; private set; } = Array.Empty<double>();
    public int Count => At.Length;
    public bool Broken { get; private set; }
    /// <summary>Taken from the firmware and not given back.</summary>
    public bool Held { get; private set; }

    Lamps(ILampPort port, AuraHid aura) { this.port = port; this.aura = aura; }

    /// <summary>null: no array here, or it can't be opened; then the older packets have to do.</summary>
    public static Lamps? Open(AuraHid aura)
    {
        var port = Stand != null ? Stand() : Sim.On ? null : LampPort.Find();
        if (port == null) { Say("none found"); return null; }
        var l = new Lamps(port, aura);
        try
        {
            int n = port.Get((byte)(port.Base + 1)) is { Length: >= 3 } a ? BinaryPrimitives.ReadUInt16LittleEndian(a.AsSpan(1)) : 0;
            if (n is > 0 and <= Most && l.Read($"{port.Id}-{port.Base:x2}-{n}", n) is { } raw)
            {
                l.Place(raw);
                Say($"{n} lamps");
                return l;
            }
            Say("found, but it doesn't say where its lamps are");
        }
        catch (Exception e) { Say(e.Message); }
        port.Dispose();
        return null;
        static void Say(string s) { if (s != Found) Log.Info("lamp array: " + (Found = s)); }
    }

    sealed record Kept(string Id, int[][] Lamps);

    /// <summary>[x, y, purposes] of every lamp, in micrometres. null: one of them didn't answer.</summary>
    int[][]? Read(string id, int n)
    {
        string file = Path.Combine(Log.Dir, "lamps.json");
        try
        {
            if (File.Exists(file) && JsonSerializer.Deserialize<Kept>(File.ReadAllText(file)) is { } k && k.Id == id
                && k.Lamps?.Length == n && k.Lamps.All(l => l?.Length == 3)) return k.Lamps;
        }
        catch { }
        var all = new int[n][];
        for (int i = 0; i < n; i++)
        {
            if (!port.Set(new[] { (byte)(port.Base + 2), (byte)i, (byte)(i >> 8) }) || port.Get((byte)(port.Base + 3)) is not { Length: >= 23 } r) return null;
            all[i] = new[] { BinaryPrimitives.ReadInt32LittleEndian(r.AsSpan(3)), BinaryPrimitives.ReadInt32LittleEndian(r.AsSpan(7)), BinaryPrimitives.ReadInt32LittleEndian(r.AsSpan(19)) };
        }
        try
        {
            File.WriteAllText(file + ".tmp", JsonSerializer.Serialize(new Kept(id, all)));
            File.Move(file + ".tmp", file, true);
        }
        catch (Exception e) { Log.Warn("lamps.json: " + e.Message); }
        return all;
    }

    void Place(int[][] raw)
    {
        static bool Key(int[] l) => (l[2] & KeyPurpose) != 0;
        static (double from, double wide) Span(int[][] rows, int i) => (rows.Min(r => r[i]), Math.Max(1.0, (double)rows.Max(r => r[i]) - rows.Min(r => r[i])));
        var keys = raw.Where(Key).ToArray();
        var bar = raw.Where(l => !Key(l)).ToArray();
        if (keys.Length == 0) keys = raw;
        if (bar.Length == 0) bar = raw;
        var (x, w) = Span(keys, 0);
        var (y, h) = Span(keys, 1);
        var (bx, bw) = Span(bar, 0);
        At = raw.Select(l => ((double, double)?)(Math.Clamp((l[0] - x) / w, 0, 1), Math.Clamp((l[1] - y) / h, 0, 1))).ToArray();
        Across = raw.Select(l => Key(l) ? (l[0] - x) / w : (l[0] - bx) / bw).ToArray();
    }

    bool Set(params byte[] report)
    {
        if (Broken) return false;
        if (port.Set(report)) return true;
        Broken = true;                                       // opened anew for the next animation
        Log.Warn($"lamp array: report {report[0]:X2} failed: {Marshal.GetLastWin32Error()}");
        return false;
    }

    /// <summary>From the firmware, in G-Helper's order: its effect off, control 1 then 0, and which lights are on when.</summary>
    public void Take(byte[] power)
    {
        aura.Send(new byte[] { 0x5D, 0xC0, 0x03, 0x01 });
        Held = Set((byte)(port.Base + 6), 1) & Set((byte)(port.Base + 6), 0);
        aura.Send(power, true);
        last = null;
    }

    public void Give()
    {
        Set((byte)(port.Base + 6), 1);
        aura.Send(new byte[] { 0x5D, 0xC0, 0x04, 0x01, 0x01 });
        Held = false;
        last = null;
    }

    public void Forget() => last = null;

    /// <summary>A colour for each lamp; the last report makes them all show at once.</summary>
    public bool Send((byte r, byte g, byte b)[] c)
    {
        if (last != null && last.AsSpan().SequenceEqual(c)) return true;
        bool ok = true;
        for (int from = 0; from < c.Length; from += Multi)
        {
            int n = Math.Min(Multi, c.Length - from);
            var buf = new byte[3 + Multi * 6];
            (buf[0], buf[1], buf[2]) = ((byte)(port.Base + 4), (byte)n, (byte)(from + n >= c.Length ? 1 : 0));
            for (int i = 0; i < n; i++)
            {
                (buf[3 + 2 * i], buf[4 + 2 * i]) = ((byte)(from + i), (byte)((from + i) >> 8));
                (buf[19 + 4 * i], buf[20 + 4 * i], buf[21 + 4 * i], buf[22 + 4 * i]) = (c[from + i].r, c[from + i].g, c[from + i].b, 0xFF);
            }
            ok &= Set(buf);
        }
        last = ok ? c : null;
        return ok;
    }

    public bool Fill((byte r, byte g, byte b) c) => Send(Enumerable.Repeat(c, Count).ToArray());

    /// <summary>G-Helper's AuraPowerMessage: which lights stay on at boot, awake, asleep and off, from its own settings.</summary>
    public static byte[] Power(GhConfig cfg, bool ac)
    {
        bool On(string when, string what)
        {
            string key = "keyboard_" + when + what;
            int v = cfg.Int(key, -1);
            return (when == "awake" && !ac ? cfg.Int(key + "_bat", v) : v) != 0;      // these models have lights of their own on battery
        }
        static byte Bits(params bool[] v) { int b = 0; for (int i = 0; i < v.Length; i++) if (v[i]) b |= 1 << i; return (byte)b; }
        string[] times = { "boot", "awake", "sleep", "shutdown" };
        byte keys = Bits(times.SelectMany(t => new[] { On(t, "_logo"), On(t, "") }).ToArray());
        byte bar = Bits(On("awake", "_bar"), On("boot", "_bar"), On("awake", "_bar"), On("sleep", "_bar"), On("shutdown", "_bar"));
        byte lid = Bits(times.Concat(times).Select(t => On(t, "_lid")).ToArray());
        return new byte[] { 0x5D, 0xBD, 0x01, keys, bar, lid, lid, 0xFF };
    }

    public void Dispose() => port.Dispose();
}

/// <summary>The array's own HID collection, beside the Aura one.</summary>
sealed class LampPort : ILampPort
{
    readonly SafeFileHandle h;
    readonly int len;
    public byte Base { get; }
    public string Id { get; }

    LampPort(SafeFileHandle h, int len, byte b, string id) { this.h = h; this.len = len; Base = b; Id = id; }

    public static LampPort? Find()
    {
        foreach (var (h, path, ids, feature, _) in AuraHid.Collections())
        {
            foreach (byte b in new byte[] { 0x00, 0x40 })
                if (feature >= 51 && new[] { 1, 2, 3, 4, 6 }.All(r => ids.Contains((byte)(b + r))))
                {
                    Log.Info($"lamp array HID: {path} feat={feature} base={b:x2}");
                    return new LampPort(h, feature, b, AuraHid.PidOf(path));
                }
            h.Dispose();
        }
        return null;
    }

    // Windows wants every report as long as the collection's longest
    public bool Set(byte[] report)
    {
        var buf = new byte[Math.Max(len, report.Length)];
        report.CopyTo(buf, 0);
        return AuraHid.HidD_SetFeature(h, buf, buf.Length);
    }

    public byte[]? Get(byte id)
    {
        var buf = new byte[len];
        buf[0] = id;
        return HidD_GetFeature(h, buf, buf.Length) ? buf : null;
    }

    public void Dispose() => h.Dispose();

    [DllImport("hid.dll", SetLastError = true)] static extern bool HidD_GetFeature(SafeFileHandle h, byte[] buf, int len);
}

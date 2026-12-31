using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace GpuOrbit;

/// <summary>
/// The processor's power (CPU + integrated Radeon) from Windows' energy meters (EMI), read-only and without admin; see
/// LaptopDraw for the rest of the laptop. Two sources, best first:
///  - AMD's platform meter (ACPI AMDI0103), channel "Socket Power". Its "System Power" isn't a measurement: 63.6 W
///    whatever the laptop does, also while the battery gave 13 W in all (2026-12-22);
///  - the processor power driver's channel "RAPL_Package0_PKG".
/// The dGPU is never asked here (see GpuPower).
/// IOCTLs (emi.h): GET_VERSION 0x224000, GET_METADATA_SIZE 0x224004, GET_METADATA 0x224008,
/// GET_MEASUREMENT 0x22400C. The AMD meter refuses buffers that aren't exactly the size it reports, so
/// both calls use exact sizes. Measurements: absolute energy (pWh) and absolute time (100 ns) per channel.
/// </summary>
static class PackagePower
{
    const uint IoctlVersion = 0x224000, IoctlMetadataSize = 0x224004, IoctlMetadata = 0x224008, IoctlMeasure = 0x22400C;
    static readonly Guid EmiInterface = new("45BD8344-7ED6-49cf-A440-C276C933B053");

    static SafeFileHandle? dev;
    static int channel = -1, channels;
    static bool searched;
    static ulong lastE, lastT;
    static double ema = double.NaN;

    /// <summary>"package" (the processor), or "" when there is no meter.</summary>
    public static string Source { get; private set; } = "";

    [StructLayout(LayoutKind.Sequential)]
    struct SP_DEVICE_INTERFACE_DATA { public int cbSize; public Guid g; public int flags; public IntPtr r; }
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern IntPtr SetupDiGetClassDevs(ref Guid g, IntPtr e, IntPtr h, int f);
    [DllImport("setupapi.dll", SetLastError = true)]
    static extern bool SetupDiEnumDeviceInterfaces(IntPtr s, IntPtr d, ref Guid g, int i, ref SP_DEVICE_INTERFACE_DATA did);
    [DllImport("setupapi.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool SetupDiGetDeviceInterfaceDetail(IntPtr s, ref SP_DEVICE_INTERFACE_DATA did, IntPtr buf, int size, out int req, IntPtr dev);
    [DllImport("setupapi.dll")]
    static extern bool SetupDiDestroyDeviceInfoList(IntPtr s);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern SafeFileHandle CreateFile(string n, uint a, uint s, IntPtr sec, uint c, uint f, IntPtr t);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool DeviceIoControl(SafeFileHandle h, uint code, IntPtr i, int il, byte[] o, int ol, out int r, IntPtr ov);

    /// <summary>What Read last gave: it measures since its previous call, so only the battery part may call it.</summary>
    public static double? Last { get; private set; }

    /// <summary>Draw in watts (smoothed), or null if there is no meter.</summary>
    public static double? Read() => Last = Measure();
    static double? Measure()
    {
        if (Sim.On) { Source = Sim.It.Meter ? "package" : ""; return Sim.Meter(); }
        try
        {
            if (!searched) { searched = true; Find(); }
            if (dev == null || channel < 0) return null;
            var m = new byte[16 * channels];
            if (!DeviceIoControl(dev, IoctlMeasure, IntPtr.Zero, 0, m, m.Length, out _, IntPtr.Zero)) return null;
            ulong e = BitConverter.ToUInt64(m, channel * 16), t = BitConverter.ToUInt64(m, channel * 16 + 8);
            double? w = null;
            if (lastT != 0 && t > lastT && e >= lastE)
                w = (e - lastE) / 1e12 * 3600 / ((t - lastT) / 1e7);
            lastE = e; lastT = t;
            if (w == null) return null;
            ema = double.IsNaN(ema) ? w.Value : ema + (w.Value - ema) * 0.4;
            return ema;
        }
        catch (Exception ex)
        {
            Log.Warn("power meter: " + ex.Message);
            dev = null;
            return null;
        }
    }

    /// <summary>Look for the meter again at the next Read.</summary>
    public static void Retry()
    {
        dev?.Dispose();
        dev = null;
        searched = false;
        lastE = lastT = 0;
        ema = double.NaN;
    }

    record Candidate(SafeFileHandle Handle, int Channel, int Channels, string Name, int Rank);

    static void Find()
    {
        Guid g = EmiInterface;
        IntPtr set = SetupDiGetClassDevs(ref g, IntPtr.Zero, IntPtr.Zero, 0x12);   // PRESENT | DEVICEINTERFACE
        Candidate? best = null;
        try
        {
            for (int i = 0; ; i++)
            {
                var did = new SP_DEVICE_INTERFACE_DATA { cbSize = Marshal.SizeOf<SP_DEVICE_INTERFACE_DATA>() };
                if (!SetupDiEnumDeviceInterfaces(set, IntPtr.Zero, ref g, i, ref did)) break;
                SetupDiGetDeviceInterfaceDetail(set, ref did, IntPtr.Zero, 0, out int req, IntPtr.Zero);
                IntPtr buf = Marshal.AllocHGlobal(req);
                string path;
                try
                {
                    Marshal.WriteInt32(buf, IntPtr.Size == 8 ? 8 : 6);
                    if (!SetupDiGetDeviceInterfaceDetail(set, ref did, buf, req, out req, IntPtr.Zero)) continue;
                    path = Marshal.PtrToStringUni(buf + 4) ?? "";
                }
                finally { Marshal.FreeHGlobal(buf); }
                var h = CreateFile(path, 0x80000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);   // GENERIC_READ, open existing
                if (h.IsInvalid) continue;
                var c = Inspect(h);
                if (c != null && (best == null || c.Rank > best.Rank)) { best?.Handle.Dispose(); best = c; }
                else h.Dispose();
            }
        }
        finally { SetupDiDestroyDeviceInfoList(set); }
        if (best == null) { Log.Info("power meter: none found"); return; }
        dev = best.Handle;
        channel = best.Channel;
        channels = best.Channels;
        Source = "package";
        Log.Info($"power meter: EMI channel {channel} of {channels} ({best.Name}), source {Source}");
    }

    // rank 2: AMD "Socket Power"; 1: RAPL package; null: neither
    static Candidate? Inspect(SafeFileHandle h)
    {
        var v = new byte[2];
        if (!DeviceIoControl(h, IoctlVersion, IntPtr.Zero, 0, v, v.Length, out _, IntPtr.Zero) || BitConverter.ToUInt16(v, 0) != 2)
            return null;
        var sz = new byte[4];
        if (!DeviceIoControl(h, IoctlMetadataSize, IntPtr.Zero, 0, sz, sz.Length, out _, IntPtr.Zero)) return null;
        int size = (int)BitConverter.ToUInt32(sz, 0);
        if (size < 68 || size > 65536) return null;
        var o = new byte[size];
        if (!DeviceIoControl(h, IoctlMetadata, IntPtr.Zero, 0, o, o.Length, out int r, IntPtr.Zero)) return null;
        // EMI_METADATA_V2: OEM[16 wchar], Model[16 wchar], Revision u16, ChannelCount u16, then per channel:
        // MeasurementUnit u32, ChannelNameSize u16 (bytes), ChannelName
        int chans = BitConverter.ToUInt16(o, 66), off = 68;
        Candidate? found = null;
        for (int c = 0; c < chans && off + 6 <= r; c++)
        {
            int nsz = BitConverter.ToUInt16(o, off + 4);
            string name = Encoding.Unicode.GetString(o, off + 6, Math.Min(nsz, r - off - 6)).TrimEnd('\0');
            int rank = name == "Socket Power" ? 2 : name == "RAPL_Package0_PKG" ? 1 : 0;
            if (rank > 0 && (found == null || rank > found.Rank)) found = new Candidate(h, c, chans, name, rank);
            off += 6 + nsz;
        }
        return found;
    }
}

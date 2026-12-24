using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace GpuOrbit;

/// <summary>
/// The laptop's Aura keyboard over HID (VID 0B05), as G-Helper drives it (app/USB/Aura.cs):
///  - report 0x5D (Aura): direct colour 5D BC 01 01 .. RGB@9 via SetFeature (what G-Helper's own fast
///    effects use, no EEPROM write), hardware modes 5D B3 / B5 / B4;
///  - report 0x5A (input): brightness 5A BA C5 C4 level(0-3) via SetFeature.
/// Each collection is found by the report id in its feature descriptor.
/// </summary>
sealed class AuraHid : IDisposable
{
    const ushort Vid = 0x0B05;
    // G-Helper's list; the G14's is 19b6. The Flow Z13's keyboard cover (1a30) goes before its tablet part.
    static readonly string[] pids = "1a30 19b6 1854 1869 1866 1822 1837 184a 183d 8502 1807 17e0 1abe 1b4c 1b6e 1b2c 8854 1ce7 1ce6 1bf2 1bf3 1cd7 1cd8 4b42".Split(' ');
    internal static string PidOf(string path) => System.Text.RegularExpressions.Regex.Match(path, @"pid_([0-9a-f]{4})", System.Text.RegularExpressions.RegexOptions.IgnoreCase).Groups[1].Value.ToLowerInvariant();

    /// <summary>The keyboard's product id, for diagnostics.</summary>
    public static string Found { get; private set; } = "";
    public static bool Exists()
    {
        if (Sim.On) return Sim.It.Aura;
        Found = EnumPaths().Select(PidOf).FirstOrDefault() ?? "";
        return Found != "";
    }

    sealed class Dev
    {
        public required SafeFileHandle H;
        public required string Path;
        public int FeatureLen, OutputLen;
    }

    Dev? aura, input;
    readonly object gate = new();

    public bool Ready => aura != null;

    public bool Open()
    {
        lock (gate)
        {
            if (aura != null) return true;
            foreach (var (h, path, ids, feature, output) in Collections())
            {
                var d = new Dev { H = h, Path = path, FeatureLen = feature, OutputLen = output };
                if (aura == null && ids.Contains(0x5D)) { aura = d; Found = PidOf(path); Log.Info($"aura HID: {path} feat={d.FeatureLen} out={d.OutputLen}"); }
                else if (input == null && ids.Contains(0x5A)) { input = d; Log.Info($"aura input HID: {path} feat={d.FeatureLen}"); }
                else h.Dispose();
            }
            if (aura == null) Log.Warn("aura HID: no collection with feature report 0x5D");
            return aura != null;
        }
    }

    /// <summary>Every HID collection of the keyboard that has feature reports, opened: close what isn't kept.</summary>
    internal static IEnumerable<(SafeFileHandle h, string path, HashSet<byte> ids, int feature, int output)> Collections()
    {
        foreach (var path in EnumPaths())
        {
            var h = CreateFileW(path, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
            if (h.IsInvalid || !HidD_GetPreparsedData(h, out IntPtr pp)) { h.Dispose(); continue; }
            HIDP_CAPS caps;
            HashSet<byte> ids;
            try
            {
                if (HidP_GetCaps(pp, out caps) != HIDP_STATUS_SUCCESS || caps.FeatureReportByteLength == 0) { h.Dispose(); continue; }
                ids = FeatureReportIds(pp, caps);
            }
            finally { HidD_FreePreparsedData(pp); }
            yield return (h, path, ids, caps.FeatureReportByteLength, caps.OutputReportByteLength);
        }
    }

    static HashSet<byte> FeatureReportIds(IntPtr pp, HIDP_CAPS caps)
    {
        var ids = new HashSet<byte>();
        ushort n = caps.NumberFeatureValueCaps;
        if (n > 0)
        {
            var vc = new HIDP_VALUE_CAPS[n];
            if (HidP_GetValueCaps(2, vc, ref n, pp) == HIDP_STATUS_SUCCESS)
                for (int i = 0; i < n; i++) ids.Add(vc[i].ReportID);
        }
        ushort b = caps.NumberFeatureButtonCaps;
        if (b > 0)
        {
            var bc = new HIDP_BUTTON_CAPS[b];
            if (HidP_GetButtonCaps(2, bc, ref b, pp) == HIDP_STATUS_SUCCESS)
                for (int i = 0; i < b; i++) ids.Add(bc[i].ReportID);
        }
        return ids;
    }

    bool Feature(Dev? d, byte[] payload)
    {
        if (d == null) { Tap?.Invoke(payload); return Tap != null; }
        var buf = new byte[Math.Max(d.FeatureLen, payload.Length)];
        payload.CopyTo(buf, 0);
        if (HidD_SetFeature(d.H, buf, buf.Length)) return true;
        Log.Warn($"HID SetFeature {payload[0]:X2} {payload[1]:X2} failed: {Marshal.GetLastWin32Error()}");
        return false;
    }

    /// <summary>B3/B5/B4 are output reports in G-Helper (HidStream.Write). Fall back to SetFeature.</summary>
    bool Output(byte[] payload)
    {
        var d = aura;
        if (d == null) return Feature(d, payload);
        if (d.OutputLen > 0)
        {
            var buf = new byte[Math.Max(d.OutputLen, payload.Length)];
            payload.CopyTo(buf, 0);
            if (WriteFile(d.H, buf, buf.Length, out _, IntPtr.Zero)) return true;
        }
        return Feature(d, payload);
    }

    /// <summary>Any packet as it is: a feature report, or an output one.</summary>
    public bool Send(byte[] payload, bool output = false) { lock (gate) return output ? Output(payload) : Feature(aura, payload); }

    public bool DirectInit() { lock (gate) { var ok = Feature(aura, new byte[] { 0x5D, 0xBC, 0x01 }); Thread.Sleep(50); return ok; } }

    public bool Direct(byte r, byte g, byte b)
    {
        lock (gate)
            return Feature(aura, new byte[] { 0x5D, 0xBC, 0x01, 0x01, 0, 0, 0, 0, 0, r, g, b });
    }

    /// <summary>Strix and Scar: the same colour on every key and zone, light bar and logo included. Keys 0..166 go in packets of 16,
    /// the rest in one more, which on a four-zone keyboard holds its zones.</summary>
    public bool DirectZones(byte r, byte g, byte b)
    {
        var buf = new byte[64];
        for (int i = 9; i + 2 < 57; i += 3) (buf[i], buf[i + 1], buf[i + 2]) = (r, g, b);
        (buf[0], buf[1], buf[3], buf[4], buf[5]) = (0x5D, 0xBC, 1, 1, 1);
        bool ok = true;
        lock (gate)
        {
            for (int key = 0; key < 167; key += 16)
            {
                (buf[6], buf[7]) = ((byte)key, (byte)Math.Min(16, 167 - key));
                ok &= Feature(aura, buf);
            }
            (buf[4], buf[5], buf[6], buf[7]) = (4, 0, 0, 0);
            return ok & Feature(aura, buf);
        }
    }

    /// <summary>Four zones, each its own colour: 0-3 the keys, 4-7 the light bar (G-Helper's packet4Zone).</summary>
    public bool FourZones((byte r, byte g, byte b)[] c)
    {
        var buf = new byte[64];
        (buf[0], buf[1], buf[3], buf[4]) = (0x5D, 0xBC, 1, 4);
        int[] map = { 0, 1, 2, 3, 0, 0, 7, 7, 6, 5, 4, 4 };
        for (int i = 0; i < map.Length; i++) (buf[9 + 3 * i], buf[10 + 3 * i], buf[11 + 3 * i]) = c[map[i]];
        lock (gate) return Feature(aura, buf);
    }

    readonly byte[]?[] sent = new byte[]?[12];
    /// <summary>Send every packet again next time.</summary>
    public void Forget() => Array.Clear(sent);
    /// <summary>For tests: gets the packets instead of the keyboard.</summary>
    public static Action<byte[]>? Tap { get; set; }

    /// <summary>A colour for each LED (G-Helper's ApplyDirect with keys). Only packets that changed are sent.</summary>
    public bool DirectKeys((byte r, byte g, byte b)[] c)
    {
        bool ok = true;
        lock (gate)
            for (int p = 0; p < sent.Length; p++)
            {
                bool last = p == sent.Length - 1;                    // logo and light bar
                int from = last ? PerKey.Keys : p * 16, n = last ? PerKey.Count - PerKey.Keys : Math.Min(16, PerKey.Keys - from);
                var buf = new byte[64];
                (buf[0], buf[1], buf[3], buf[4], buf[5], buf[6], buf[7]) = (0x5D, 0xBC, 1, (byte)(last ? 4 : 1), (byte)(last ? 0 : 1), (byte)(last ? 0 : from), (byte)(last ? 0 : n));
                for (int i = 0; i < n; i++) (buf[9 + 3 * i], buf[10 + 3 * i], buf[11 + 3 * i]) = c[from + i];
                if (sent[p] is { } was && was.AsSpan().SequenceEqual(buf)) continue;
                bool done = Tap != null || Sim.On || Feature(aura, buf);
                Tap?.Invoke(buf);
                sent[p] = done ? buf : null;
                ok &= done;
            }
        return ok;
    }

    /// <summary>G-Helper's ApplyAura for a hardware mode: B3 (mode, colours, speed), B5, B4.</summary>
    public bool HardwareMode(byte mode, (byte r, byte g, byte b) c1, (byte r, byte g, byte b) c2, int speed)
    {
        byte sp = speed switch { 1 => 0xEB, 2 => 0xF5, _ => 0xE1 };
        byte random = (c1.r == 0 && c1.g == 0 && c1.b == 0) ? (byte)0xFF : mode == 1 ? (byte)0x01 : (byte)0x00;
        var msg = new byte[17];
        msg[0] = 0x5D; msg[1] = 0xB3; msg[2] = 0; msg[3] = mode;
        msg[4] = c1.r; msg[5] = c1.g; msg[6] = c1.b; msg[7] = sp; msg[8] = 0; msg[9] = random;
        msg[10] = c2.r; msg[11] = c2.g; msg[12] = c2.b;
        lock (gate)
            return Output(msg) & Output(new byte[] { 0x5D, 0xB5, 0, 0, 0 }) & Output(new byte[] { 0x5D, 0xB4 });
    }

    public bool Brightness(int level)
    {
        lock (gate)
            return Feature(input ?? aura, new byte[] { (byte)(input != null ? 0x5A : 0x5D), 0xBA, 0xC5, 0xC4, (byte)Math.Clamp(level, 0, 3) });
    }

    public void Dispose()
    {
        lock (gate) { aura?.H.Dispose(); input?.H.Dispose(); aura = input = null; }
    }

    // ---------------- enumeration ----------------
    static IEnumerable<string> EnumPaths() => AllHid().Where(p => p.Contains($"vid_{Vid:x4}", StringComparison.OrdinalIgnoreCase) && pids.Contains(PidOf(p)))
        .OrderBy(p => Array.IndexOf(pids, PidOf(p))).ToList();

    static IEnumerable<string> AllHid()
    {
        HidD_GetHidGuid(out Guid g);
        IntPtr set = SetupDiGetClassDevsW(ref g, IntPtr.Zero, IntPtr.Zero, 0x12);   // PRESENT | DEVICEINTERFACE
        if (set == new IntPtr(-1)) yield break;
        try
        {
            var ifd = new SP_DEVICE_INTERFACE_DATA { cbSize = Marshal.SizeOf<SP_DEVICE_INTERFACE_DATA>() };
            for (uint i = 0; SetupDiEnumDeviceInterfaces(set, IntPtr.Zero, ref g, i, ref ifd); i++)
            {
                SetupDiGetDeviceInterfaceDetailW(set, ref ifd, IntPtr.Zero, 0, out int need, IntPtr.Zero);
                IntPtr buf = Marshal.AllocHGlobal(need);
                try
                {
                    Marshal.WriteInt32(buf, 8);   // cbSize of SP_DEVICE_INTERFACE_DETAIL_DATA_W on x64
                    if (!SetupDiGetDeviceInterfaceDetailW(set, ref ifd, buf, need, out _, IntPtr.Zero)) continue;
                    string path = Marshal.PtrToStringUni(buf + 4) ?? "";
                    yield return path;
                }
                finally { Marshal.FreeHGlobal(buf); }
            }
        }
        finally { SetupDiDestroyDeviceInfoList(set); }
    }

    // ---------------- interop ----------------
    const int HIDP_STATUS_SUCCESS = 0x00110000;

    [StructLayout(LayoutKind.Sequential)]
    struct SP_DEVICE_INTERFACE_DATA { public int cbSize; public Guid InterfaceClassGuid; public int Flags; public IntPtr Reserved; }

    [StructLayout(LayoutKind.Sequential)]
    struct HIDP_CAPS
    {
        public ushort Usage, UsagePage, InputReportByteLength, OutputReportByteLength, FeatureReportByteLength;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 17)] public ushort[] Reserved;
        public ushort NumberLinkCollectionNodes, NumberInputButtonCaps, NumberInputValueCaps, NumberInputDataIndices,
            NumberOutputButtonCaps, NumberOutputValueCaps, NumberOutputDataIndices,
            NumberFeatureButtonCaps, NumberFeatureValueCaps, NumberFeatureDataIndices;
    }

    // 72-byte structs; only ReportID (offset 2) is used
    [StructLayout(LayoutKind.Explicit, Size = 72)]
    struct HIDP_VALUE_CAPS { [FieldOffset(0)] public ushort UsagePage; [FieldOffset(2)] public byte ReportID; }
    [StructLayout(LayoutKind.Explicit, Size = 72)]
    struct HIDP_BUTTON_CAPS { [FieldOffset(0)] public ushort UsagePage; [FieldOffset(2)] public byte ReportID; }

    [DllImport("hid.dll")] static extern void HidD_GetHidGuid(out Guid g);
    [DllImport("hid.dll", SetLastError = true)] static extern bool HidD_GetPreparsedData(SafeFileHandle h, out IntPtr pp);
    [DllImport("hid.dll")] static extern bool HidD_FreePreparsedData(IntPtr pp);
    [DllImport("hid.dll")] static extern int HidP_GetCaps(IntPtr pp, out HIDP_CAPS caps);
    [DllImport("hid.dll")] static extern int HidP_GetValueCaps(int type, [Out] HIDP_VALUE_CAPS[] caps, ref ushort len, IntPtr pp);
    [DllImport("hid.dll")] static extern int HidP_GetButtonCaps(int type, [Out] HIDP_BUTTON_CAPS[] caps, ref ushort len, IntPtr pp);
    [DllImport("hid.dll", SetLastError = true)] internal static extern bool HidD_SetFeature(SafeFileHandle h, byte[] buf, int len);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr sa, uint disp, uint flags, IntPtr tmpl);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool WriteFile(SafeFileHandle h, byte[] buf, int len, out int written, IntPtr ov);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr SetupDiGetClassDevsW(ref Guid g, IntPtr enumerator, IntPtr parent, uint flags);
    [DllImport("setupapi.dll")]
    static extern bool SetupDiEnumDeviceInterfaces(IntPtr set, IntPtr devInfo, ref Guid g, uint idx, ref SP_DEVICE_INTERFACE_DATA d);
    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool SetupDiGetDeviceInterfaceDetailW(IntPtr set, ref SP_DEVICE_INTERFACE_DATA d, IntPtr detail, int size, out int need, IntPtr devInfo);
    [DllImport("setupapi.dll")] static extern bool SetupDiDestroyDeviceInfoList(IntPtr set);
}

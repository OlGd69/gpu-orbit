using System.Runtime.InteropServices;
using System.Text;

namespace GpuOrbit;

/// <summary>ATKACPI access. Reads via DSTS. The ONLY write is SetMux.</summary>
static class Acpi
{
    const uint ControlCode = 0x0022240C;
    const uint DSTS = 0x53545344;
    const uint DEVS = 0x53564544;
    public const uint GPUEco = 0x00090020;
    public const uint GPUMux = 0x00090016;

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sa, uint disp, uint flags, IntPtr tmpl);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool DeviceIoControl(IntPtr h, uint code, byte[] inBuf, uint inLen, byte[] outBuf, uint outLen, out uint ret, IntPtr ov);
    [DllImport("kernel32.dll")]
    static extern bool CloseHandle(IntPtr h);

    static IntPtr handle = new(-1);
    static readonly object gate = new();

    static bool Open()
    {
        if (handle != new IntPtr(-1)) return true;
        handle = CreateFileW(@"\\.\ATKACPI", 0xC0000000, 3, IntPtr.Zero, 3, 0x80, IntPtr.Zero);
        if (handle == new IntPtr(-1))
        {
            Log.Warn($"ATKACPI open failed: {Marshal.GetLastWin32Error()}");
            return false;
        }
        Log.Info("ATKACPI opened");
        return true;
    }

    static int? Call(uint method, uint device, uint value, bool quiet = false)
    {
        lock (gate)
        {
            if (!Open()) return null;
            var inBuf = new byte[16];
            BitConverter.GetBytes(method).CopyTo(inBuf, 0);
            BitConverter.GetBytes(8u).CopyTo(inBuf, 4);
            BitConverter.GetBytes(device).CopyTo(inBuf, 8);
            BitConverter.GetBytes(value).CopyTo(inBuf, 12);
            var outBuf = new byte[16];
            if (!DeviceIoControl(handle, ControlCode, inBuf, (uint)inBuf.Length, outBuf, (uint)outBuf.Length, out _, IntPtr.Zero))
            {
                int err = Marshal.GetLastWin32Error();
                if (quiet && err == 1) return null;              // it has no such reading; the device itself is fine
                Log.Warn($"ATKACPI call 0x{method:X} dev 0x{device:X} failed: {err}");
                CloseHandle(handle); handle = new(-1);           // reopen next time
                return null;
            }
            return BitConverter.ToInt32(outBuf, 0);
        }
    }

    /// <summary>G-Helper's DeviceGet: raw - 65536; negative = unsupported; null = call failed. quiet: asked every 2 s, may well be missing.</summary>
    public static int? Get(uint device, bool quiet = false) => Sim.On ? Sim.Acpi(device) : Call(DSTS, device, 0, quiet) is int v ? v - 65536 : null;

    /// <summary>Writes the GPU MUX (0 = Ultimate at next boot, 1 = Hybrid). Returns the raw result (1 = OK).</summary>
    public static int? SetMux(int value)
    {
        if (value is not (0 or 1)) throw new ArgumentOutOfRangeException(nameof(value));
        return Sim.On ? Sim.SetMux(value) : Call(DEVS, GPUMux, (uint)value);
    }
}

/// <summary>Tells boots apart: when Windows built HKLM\HARDWARE, which it does once per boot. Unlike "now minus uptime",
/// it stays put when the clock is corrected later (dual boot).</summary>
static class Boot
{
    [DllImport("advapi32.dll")]
    static extern int RegQueryInfoKeyW(Microsoft.Win32.SafeHandles.SafeRegistryHandle k, IntPtr a, IntPtr b, IntPtr c, IntPtr d, IntPtr e,
        IntPtr f, IntPtr g, IntPtr h, IntPtr i, IntPtr j, out long written);
    static string? id;
    public static string Id => id ??= Read();
    static string Read()
    {
        try
        {
            using var k = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"HARDWARE\DESCRIPTION\System\CentralProcessor\0");
            if (k != null && RegQueryInfoKeyW(k.Handle, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, out long t) == 0) return t.ToString("x");
        }
        catch { }
        Log.Warn("boot id: not readable");
        return "?";
    }
}

/// <summary>The dGPU's device node (NVIDIA, or AMD Radeon RX): present or not, and its power state. Never touches the GPU driver.</summary>
static class DGpu
{
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    static extern int CM_Locate_DevNodeW(out uint devInst, string id, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    static extern int CM_Get_DevNode_PropertyW(uint devInst, ref DEVPROPKEY key, out uint type, byte[] buf, ref uint size, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    static extern int CM_Get_Device_ID_List_SizeW(out uint len, string? filter, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    static extern int CM_Get_Device_ID_ListW(string? filter, char[] buf, uint len, uint flags);

    [StructLayout(LayoutKind.Sequential)]
    struct DEVPROPKEY { public Guid fmtid; public uint pid; }
    static DEVPROPKEY powerData = new() { fmtid = new Guid("a45c254e-df1c-4efd-8020-67d146a850e0"), pid = 32 };

    static string? instanceId;
    static long lookAt;

    /// <summary>Finds the display adapter's instance id (also when it is currently absent).</summary>
    static string? FindId()
    {
        const uint CM_GETIDLIST_FILTER_ENUMERATOR = 1;
        if (CM_Get_Device_ID_List_SizeW(out uint len, "PCI", CM_GETIDLIST_FILTER_ENUMERATOR) != 0) return null;
        var buf = new char[len];
        if (CM_Get_Device_ID_ListW("PCI", buf, len, CM_GETIDLIST_FILTER_ENUMERATOR) != 0) return null;
        foreach (var id in new string(buf).Split('\0', StringSplitOptions.RemoveEmptyEntries))
        {
            bool nvidia = id.StartsWith(@"PCI\VEN_10DE", StringComparison.OrdinalIgnoreCase);
            if (!nvidia && !id.StartsWith(@"PCI\VEN_1002", StringComparison.OrdinalIgnoreCase)) continue;
            string? name = DisplayName(id);
            // AMD's built-in graphics have the same maker: only the separate ones are called RX
            if (name == null || (!nvidia && !System.Text.RegularExpressions.Regex.IsMatch(name, @"\bRX\b"))) continue;
            Name = name;
            Nvidia = nvidia;
            return id;
        }
        return null;
    }

    public static string Name { get; private set; } = "";
    public static bool Nvidia { get; private set; }

    /// <summary>Null: not a display adapter.</summary>
    static string? DisplayName(string id)
    {
        // Phantom (absent) nodes still have their class GUID in the registry.
        try
        {
            using var k = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Enum\" + id);
            if (!string.Equals(k?.GetValue("ClassGUID") as string, "{4d36e968-e325-11ce-bfc1-08002be10318}",
                               StringComparison.OrdinalIgnoreCase)) return null;
            string name = k?.GetValue("DeviceDesc") as string ?? "";       // "@oem12.inf,%...%;NVIDIA GeForce ..."
            return name[(name.LastIndexOf(';') + 1)..];
        }
        catch { return null; }
    }

    public readonly record struct Reading(bool Present, int DState);   // DState: 0..3, -1 unknown

    public static Reading Read()
    {
        if (Sim.On) { Name = Sim.It.Gpu; Nvidia = Name.StartsWith("NVIDIA"); instanceId = Name == "" ? null : "simulated"; return Sim.Dgpu(); }
        if (instanceId == null && Environment.TickCount64 >= lookAt)
        {
            lookAt = Environment.TickCount64 + 10_000;           // none here, perhaps: don't go through them all twice a second
            instanceId = FindId();
        }
        if (instanceId == null) return new(false, -1);
        if (CM_Locate_DevNodeW(out uint dn, instanceId, 0) != 0) return new(false, -1);
        var buf = new byte[64];
        uint size = (uint)buf.Length;
        int d = -1;
        if (CM_Get_DevNode_PropertyW(dn, ref powerData, out _, buf, ref size, 0) == 0 && size >= 8)
        {
            int ps = BitConverter.ToInt32(buf, 4);       // PD_MostRecentPowerState: 1 = D0 .. 4 = D3
            if (ps is >= 1 and <= 4) d = ps - 1;
        }
        return new(true, d);
    }

    /// <summary>Look the adapter up again at the next Read.</summary>
    public static void Retry() { instanceId = null; lookAt = 0; }

    public static string? Id => instanceId;
}

static class Power
{
    [StructLayout(LayoutKind.Sequential)]
    struct SYSTEM_POWER_STATUS { public byte AC, Flag, Pct, Saver; public int Life, Full; }
    [DllImport("kernel32.dll")]
    static extern bool GetSystemPowerStatus(out SYSTEM_POWER_STATUS s);

    public static bool OnAC() => Sim.On ? Sim.OnAC : GetSystemPowerStatus(out var s) && s.AC == 1;
}

static class Win
{
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("kernel32.dll")] public static extern bool AllocConsole();
    [DllImport("kernel32.dll")] public static extern bool AttachConsole(int pid);

    public const byte VK_CONTROL = 0x11, VK_SHIFT = 0x10, VK_MENU = 0x12;

    [StructLayout(LayoutKind.Explicit, Size = 40)]
    struct INPUT
    {
        [FieldOffset(0)] public uint type;          // 1 = keyboard
        [FieldOffset(8)] public ushort wVk;
        [FieldOffset(10)] public ushort wScan;
        [FieldOffset(12)] public uint dwFlags;
        [FieldOffset(16)] public uint time;
        [FieldOffset(24)] public UIntPtr dwExtraInfo;
    }
    [DllImport("user32.dll", SetLastError = true)] static extern uint SendInput(uint n, INPUT[] inputs, int size);
    [DllImport("user32.dll")] static extern uint MapVirtualKeyW(uint code, uint type);

    /// <summary>Presses a chord (modifiers + key) for one of G-Helper's own hotkeys.
    /// All downs and ups go in ONE SendInput batch: G-Helper runs elevated, and if its window took the
    /// foreground between our key-down and key-up (as Ctrl+Shift+F12 does), Windows would drop the
    /// key-ups (UIPI) and leave Ctrl/Shift logically held in other apps.</summary>
    public static void Chord(byte key, params byte[] mods)
    {
        const uint KEYUP = 2;
        var list = new List<INPUT>();
        INPUT K(byte vk, bool up) => new INPUT { type = 1, wVk = vk, wScan = (ushort)MapVirtualKeyW(vk, 0), dwFlags = up ? KEYUP : 0 };
        foreach (var m in mods) list.Add(K(m, false));
        list.Add(K(key, false));
        list.Add(K(key, true));
        for (int i = mods.Length - 1; i >= 0; i--) list.Add(K(mods[i], true));
        var arr = list.ToArray();
        uint sent = SendInput((uint)arr.Length, arr, Marshal.SizeOf<INPUT>());
        if (sent != arr.Length)
            Log.Warn($"hotkey: SendInput sent {sent}/{arr.Length} (err {Marshal.GetLastWin32Error()}); an elevated window may be in front");
    }
}

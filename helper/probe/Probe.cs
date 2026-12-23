// GPU Orbit phase-1 probe: native reads. READ ONLY.
// Kept to C# 5 so Windows PowerShell 5.1's Add-Type can compile it without a .NET SDK.
// Nothing here writes to firmware: only the ATKACPI DSTS "get" method is ever called.
using System;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

namespace GpuOrbitProbe
{
    public static class Acpi
    {
        const uint CONTROL_CODE = 0x0022240C;   // FILE_ANY_ACCESS, METHOD_BUFFERED
        const uint DSTS = 0x53545344;           // "get"
        const uint DEVS = 0x53564544;           // "set": used ONLY by SetMux below
        public const uint GPUEco = 0x00090020;
        public const uint GPUMux = 0x00090016;

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sa, uint disp, uint flags, IntPtr tmpl);
        [DllImport("kernel32.dll", SetLastError = true)]
        static extern bool DeviceIoControl(IntPtr h, uint code, byte[] inBuf, uint inLen, byte[] outBuf, uint outLen, out uint ret, IntPtr ov);
        [DllImport("kernel32.dll")]
        static extern bool CloseHandle(IntPtr h);

        static IntPtr handle = new IntPtr(-1);
        public static string OpenInfo = "not opened";

        public static bool Open()
        {
            if (handle != new IntPtr(-1)) return true;
            // G-Helper opens with GENERIC_READ|GENERIC_WRITE. The IOCTL is FILE_ANY_ACCESS, so fall back to 0 access.
            uint[] accesses = { 0xC0000000, 0 };
            string[] names = { @"\\.\ATKACPI", @"\\.\\ATKACPI" };
            StringBuilder sb = new StringBuilder();
            foreach (string n in names)
                foreach (uint a in accesses)
                {
                    IntPtr h = CreateFileW(n, a, 3, IntPtr.Zero, 3, 0x80, IntPtr.Zero);
                    if (h != new IntPtr(-1))
                    {
                        handle = h;
                        OpenInfo = string.Format("opened {0} access=0x{1:X}", n, a);
                        return true;
                    }
                    sb.AppendFormat("{0} access=0x{1:X} -> err {2}; ", n, a, Marshal.GetLastWin32Error());
                }
            OpenInfo = "FAILED: " + sb.ToString();
            return false;
        }

        // Returns the raw DSTS value (G-Helper subtracts 65536; that is done by the caller for display).
        public static long Dsts(uint deviceId) { return Call(DSTS, deviceId, 0); }

        // The ONLY firmware write in this project: the GPU MUX device, value 0 or 1. Returns the raw
        // result (G-Helper treats 1 as OK). Callers must check the guards (Eco off, dGPU present).
        public static long SetMux(uint value)
        {
            if (value > 1) throw new ArgumentOutOfRangeException("value");
            return Call(DEVS, GPUMux, value);
        }

        static long Call(uint method, uint deviceId, uint value)
        {
            if (!Open()) return long.MinValue;
            byte[] args = new byte[8];
            BitConverter.GetBytes(deviceId).CopyTo(args, 0);
            BitConverter.GetBytes(value).CopyTo(args, 4);
            byte[] inBuf = new byte[8 + args.Length];
            BitConverter.GetBytes(method).CopyTo(inBuf, 0);
            BitConverter.GetBytes((uint)args.Length).CopyTo(inBuf, 4);
            args.CopyTo(inBuf, 8);
            byte[] outBuf = new byte[16];
            uint ret;
            if (!DeviceIoControl(handle, CONTROL_CODE, inBuf, (uint)inBuf.Length, outBuf, (uint)outBuf.Length, out ret, IntPtr.Zero))
                return long.MinValue + Marshal.GetLastWin32Error();
            return BitConverter.ToInt32(outBuf, 0);
        }
    }

    public static class Dev
    {
        [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
        static extern int CM_Locate_DevNodeW(out uint devInst, string id, uint flags);
        [DllImport("cfgmgr32.dll")]
        static extern int CM_Get_DevNode_Status(out uint status, out uint problem, uint devInst, uint flags);
        [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
        static extern int CM_Get_DevNode_PropertyW(uint devInst, ref DEVPROPKEY key, out uint type, byte[] buf, ref uint size, uint flags);

        [StructLayout(LayoutKind.Sequential)]
        struct DEVPROPKEY { public Guid fmtid; public uint pid; }

        // DEVPKEY_Device_PowerData -> CM_POWER_DATA; PD_MostRecentPowerState at offset 4 (1=D0 .. 4=D3)
        static DEVPROPKEY PowerData = new DEVPROPKEY { fmtid = new Guid("a45c254e-df1c-4efd-8020-67d146a850e0"), pid = 32 };

        // Returns "absent", or "present D0 status=0x.. problem=N". Never talks to the GPU driver.
        public static string Read(string instanceId)
        {
            uint dn;
            int cr = CM_Locate_DevNodeW(out dn, instanceId, 0);   // CM_LOCATE_DEVNODE_NORMAL: present devices only
            if (cr != 0) return "absent(cr=" + cr + ")";
            uint st, prob;
            CM_Get_DevNode_Status(out st, out prob, dn, 0);
            string d = "D?";
            byte[] buf = new byte[64];
            uint size = (uint)buf.Length, type;
            if (CM_Get_DevNode_PropertyW(dn, ref PowerData, out type, buf, ref size, 0) == 0 && size >= 8)
            {
                int ps = BitConverter.ToInt32(buf, 4);
                d = ps >= 1 && ps <= 4 ? "D" + (ps - 1) : "D?" + ps;
            }
            return string.Format("present {0} status=0x{1:X} problem={2}", d, st, prob);
        }
    }

    public static class Power
    {
        [StructLayout(LayoutKind.Sequential)]
        struct SYSTEM_POWER_STATUS { public byte AC; public byte Flag; public byte Pct; public byte Saver; public int Life; public int Full; }
        [DllImport("kernel32.dll")]
        static extern bool GetSystemPowerStatus(out SYSTEM_POWER_STATUS s);

        public static string Read()
        {
            SYSTEM_POWER_STATUS s;
            if (!GetSystemPowerStatus(out s)) return "?";
            string ac = s.AC == 1 ? "AC" : s.AC == 0 ? "battery" : "unknown";
            return ac + " " + (s.Pct == 255 ? "?" : s.Pct.ToString()) + "%";
        }
    }

    public static class Keys
    {
        [DllImport("user32.dll")]
        static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
        const uint KEYUP = 2;

        // Presses modifiers + key, like G-Helper's own RegisterHotKey bindings expect.
        public static void Chord(byte[] mods, byte key)
        {
            foreach (byte m in mods) keybd_event(m, 0, 0, UIntPtr.Zero);
            keybd_event(key, 0, 0, UIntPtr.Zero);
            Thread.Sleep(30);
            keybd_event(key, 0, KEYUP, UIntPtr.Zero);
            for (int i = mods.Length - 1; i >= 0; i--) keybd_event(mods[i], 0, KEYUP, UIntPtr.Zero);
        }
    }
}

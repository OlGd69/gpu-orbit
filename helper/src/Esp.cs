#nullable disable
using System;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

namespace OrbitShared;

/// <summary>
/// ADMIN. The two systems' files on the EFI partition, the one place that is never encrypted and that both can write to:
/// \EFI\Orbit\windows.json and linux.json. Each system writes only its own. Also compiled into the setup.
/// Windows keeps this partition open all the time, through fast startup and hibernation too, and so may remember an older state of
/// its file table than Linux left. That is why both files are made once, at their full size, and from then on only overwritten in
/// place: nothing in the file table changes any more. Reading goes past Windows' cache for the same reason.
/// A write is all or nothing: a file has two halves, each with a first line "orbit 1 <number> <bytes> <SHA-256 of the JSON>", then the
/// JSON, then line ends. What is new goes over the older half (or the one that isn't whole) with the next number; the whole half
/// with the highest number counts. If the power goes in between, that is still the one from before.
/// </summary>
static class Esp
{
    public const int Half = 32768, Size = 2 * Half;
    const string Folder = @"\EFI\Orbit";
    /// <summary>The partition Windows starts from. Replaced in tests.</summary>
    public static Func<string> Root = () =>
    {
        using (var k = Registry.LocalMachine.OpenSubKey(@"SYSTEM\Setup"))
            return k?.GetValue("SystemPartition") is string p && p.StartsWith(@"\Device\", StringComparison.Ordinal) ? @"\\?\GLOBALROOT" + p : "";
    };

    static string Place()
    {
        string r = Root();
        if (r == "" || GetFileAttributes(r + @"\EFI\Microsoft\Boot") == uint.MaxValue) throw new IOException("this PC has no EFI partition Windows starts from");
        return r + Folder;
    }
    static string Name(string who) => who is "windows" or "linux" ? @"\" + who + ".json" : throw new ArgumentException(who);

    /// <summary>What a system left, "" when nothing.</summary>
    public static string Read(string who)
    {
        string f = Place() + Name(who);
        return Newest(Bytes(f), out _, out _);
    }

    static byte[] Bytes(string f)
    {
        if (GetFileAttributes(f) == uint.MaxValue) return new byte[0];
        using (var h = Open(f, 0x80000000, 3, 0x20000000))                   // no buffering: whole sectors into aligned memory
        {
            IntPtr m = VirtualAlloc(IntPtr.Zero, (UIntPtr)Size, 0x3000, 4);
            if (m == IntPtr.Zero) throw new OutOfMemoryException();
            try
            {
                if (!ReadFile(h, m, Size, out int n, IntPtr.Zero)) throw Failed("reading", f);
                var b = new byte[n];
                Marshal.Copy(m, b, 0, n);
                return b;
            }
            finally { VirtualFree(m, UIntPtr.Zero, 0x8000); }
        }
    }

    /// <summary>The JSON of the newest whole half, its number, and which half (-1: none is whole).</summary>
    static string Newest(byte[] b, out uint number, out int half)
    {
        string best = "";
        number = 0; half = -1;
        for (int i = 0; i < 2; i++)
        {
            int at = i * Half, end = at;
            if (b.Length < at + Half) break;
            while (end < at + 120 && b[end] != 10) end++;
            var w = Encoding.ASCII.GetString(b, at, end - at).Split(' ');
            if (w.Length != 5 || w[0] != "orbit" || w[1] != "1" || !uint.TryParse(w[2], out uint n) || !int.TryParse(w[3], out int len) || len < 0 || len > at + Half - end - 1) continue;
            if (half >= 0 && n <= number || !string.Equals(Hash(b, end + 1, len), w[4], StringComparison.OrdinalIgnoreCase)) continue;
            (best, number, half) = (Encoding.UTF8.GetString(b, end + 1, len), n, i);
        }
        return best;
    }
    static string Hash(byte[] b, int at, int n) { using (var s = SHA256.Create()) return BitConverter.ToString(s.ComputeHash(b, at, n)).Replace("-", ""); }

    /// <summary>Ours. The first time both files are made.</summary>
    public static void Write(string json)
    {
        var data = Encoding.UTF8.GetBytes(json);
        if (data.Length > Half - 128) throw new IOException($"too much to share ({data.Length} bytes)");
        string dir = Place(), file = dir + Name("windows");
        if (GetFileAttributes(dir) == uint.MaxValue)
        {
            if (GetDiskFreeSpaceEx(Root() + @"\", out ulong free, out _, out _) && free < 1 << 20) throw new IOException("the EFI partition is full");
            if (!CreateDirectory(dir, IntPtr.Zero)) throw Failed("making", dir);
        }
        foreach (string who in new[] { "linux", "windows" })                 // theirs too, once: Linux then has nothing to add to the file table either
            if (GetFileAttributes(dir + Name(who)) == uint.MaxValue) Put(dir + Name(who), Blank(Size), 0, 1);
        var now = Bytes(file);
        if (now.Length < Size) { Put(file, Blank(Size), 0, 3); now = Blank(Size); }       // it was cut short while being made
        Newest(now, out uint n, out int at);
        var b = Blank(Half);
        var head = Encoding.ASCII.GetBytes($"orbit 1 {n + 1} {data.Length} {Hash(data, 0, data.Length)}\n");
        head.CopyTo(b, 0); data.CopyTo(b, head.Length);
        Put(file, b, at == 0 ? Half : 0, 3);
        if (Newest(Bytes(file), out uint m, out _) != json || m != n + 1) throw new IOException("what was written to the EFI partition doesn't read back");
    }
    /// <summary>Orbit leaves Windows. Linux still has it: ours is emptied. It doesn't: both files go.</summary>
    public static void Leave()
    {
        string dir = Root() + Folder;
        if (Root() == "" || GetFileAttributes(dir) == uint.MaxValue) return;
        if (Read("linux").Contains("\"state\"")) { Write("{}"); return; }
        foreach (string who in new[] { "linux", "windows" }) DeleteFile(dir + Name(who));
        RemoveDirectory(dir);
    }

    static byte[] Blank(int n) { var b = new byte[n]; for (int i = 0; i < n; i++) b[i] = 10; return b; }

    static void Put(string file, byte[] b, int at, uint how)
    {
        using (var h = Open(file, 0x40000000, how, 0x80000000))              // written through to the disk
            if (!SetFilePointerEx(h, at, IntPtr.Zero, 0) || !WriteFile(h, b, b.Length, out int n, IntPtr.Zero) || n != b.Length || !FlushFileBuffers(h)) throw Failed("writing", file);
    }

    static SafeFileHandle Open(string f, uint access, uint how, uint flags)
    {
        var h = CreateFile(f, access, 1, IntPtr.Zero, how, flags, IntPtr.Zero);
        return h.IsInvalid ? throw Failed("opening", f) : h;
    }
    static IOException Failed(string what, string f) => new IOException($"{what} {Path.GetFileName(f)} on the EFI partition: error {Marshal.GetLastWin32Error()}");

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern SafeFileHandle CreateFile(string name, uint access, uint share, IntPtr sec, uint how, uint flags, IntPtr template);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern uint GetFileAttributes(string name);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern bool DeleteFile(string name);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern bool RemoveDirectory(string name);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool CreateDirectory(string name, IntPtr sec);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool GetDiskFreeSpaceEx(string dir, out ulong mine, out ulong total, out ulong free);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool ReadFile(SafeFileHandle h, IntPtr to, int n, out int got, IntPtr ov);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool WriteFile(SafeFileHandle h, byte[] from, int n, out int put, IntPtr ov);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool SetFilePointerEx(SafeFileHandle h, long to, IntPtr now, uint from);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool FlushFileBuffers(SafeFileHandle h);
    [DllImport("kernel32.dll", SetLastError = true)] static extern IntPtr VirtualAlloc(IntPtr at, UIntPtr size, uint type, uint protect);
    [DllImport("kernel32.dll")] static extern bool VirtualFree(IntPtr at, UIntPtr size, uint type);
}

/// <summary>A Linux partition on one of the disks. Their list can be read without being an administrator.</summary>
static class LinuxDisk
{
    static readonly Guid[] kinds = {
        new Guid("0FC63DAF-8483-4772-8E79-3D69D8477DE4"), new Guid("4F68BCE3-E8CD-4DB1-96E7-FBCAF984B709"), new Guid("BC13C2FF-59E6-4262-A352-B275FD6F7172"),       // files, root, boot
        new Guid("933AC7E1-2EB4-4F13-B844-0E14E2AEF915"), new Guid("E6D6D379-F507-44C2-A23C-238F2A3DF928"), new Guid("CA7D7CCB-63ED-4C53-861C-1742536059CC") };     // home, LVM, LUKS
    public static bool There()
    {
        for (int disk = 0; disk < 8; disk++)
            using (var h = CreateFile(@"\\.\PhysicalDrive" + disk, 0, 3, IntPtr.Zero, 3, 0, IntPtr.Zero))
            {
                if (h.IsInvalid) continue;
                var b = new byte[48 + 144 * 128];
                if (!DeviceIoControl(h, 0x70050, IntPtr.Zero, 0, b, b.Length, out _, IntPtr.Zero)) continue;         // IOCTL_DISK_GET_DRIVE_LAYOUT_EX
                int count = Math.Min(BitConverter.ToInt32(b, 4), 128);
                for (int i = 0; i < count; i++)
                {
                    int at = 48 + 144 * i;
                    if (BitConverter.ToInt64(b, at + 16) == 0) continue;
                    int style = BitConverter.ToInt32(b, at);
                    if (style == 1 && kinds.Contains(new Guid(b.Skip(at + 32).Take(16).ToArray())) || style == 0 && (b[at + 32] == 0x83 || b[at + 32] == 0x8E)) return true;
                }
            }
        return false;
    }
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern SafeFileHandle CreateFile(string name, uint access, uint share, IntPtr sec, uint how, uint flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool DeviceIoControl(SafeFileHandle h, uint code, IntPtr i, int il, byte[] o, int ol, out int got, IntPtr ov);
}

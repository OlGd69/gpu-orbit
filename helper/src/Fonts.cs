using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>
/// The settings window's two font buttons. "Choose installed" is Windows' own font dialog. "Import" is a file dialog: the
/// file is copied to GPU Orbit's folder and the taskbar loads it from there, so nothing is installed in Windows and
/// explorer needn't restart. The answer comes later, as {"t":"font",...}.
/// </summary>
static unsafe class Fonts
{
    public static readonly string Dir = Path.Combine(Log.Dir, "fonts");
    static int open;

    /// <summary>pick | import. `current`: the family in use, shown first in the dialog.</summary>
    public static string Command(string arg, Action<JsonObject> send)
    {
        var kv = arg.Split(' ', 2);
        if (kv[0] is not ("pick" or "import")) return "usage: font pick [current] | import";
        if (kv[0] == "import" && Sim.On && Sim.Apart == "") return "refused: this laptop is simulated";
        if (Interlocked.Exchange(ref open, 1) == 1) return "already open";
        var t = new Thread(() =>
        {
            try
            {
                SetThreadDpiAwarenessContext(-4);               // sharp, whatever the display's scale
                if ((kv[0] == "pick" ? Pick(kv.Length > 1 ? kv[1] : "") : Import()) is JsonObject r) { Log.Info("font " + r.ToJsonString()); send(r); }
            }
            catch (Exception e) { Log.Warn("font: " + e.Message); send(Failed("Couldn\u2019t use that font")); }
            finally { Volatile.Write(ref open, 0); }
        }) { IsBackground = true };
        t.SetApartmentState(ApartmentState.STA);
        t.Start();
        return "ok";
    }

    static JsonObject Failed(string why) => new() { ["t"] = "font", ["error"] = why };

    // ---------------- an installed one ----------------

    static JsonObject? Pick(string current)
    {
        LOGFONTW f = default;
        f.CharSet = 1;
        f.Height = -28;
        f.Weight = 400;
        for (int i = 0; i < Math.Min(31, current.Length); i++) f.Face[i] = current[i];
        IntPtr owner = Owner();
        try
        {
            // scalable screen fonts, no vertical ones; the hook hides size and script, which mean nothing here
            var c = new CHOOSEFONTW { Size = sizeof(CHOOSEFONTW), Owner = owner, Font = &f, Hook = Marshal.GetFunctionPointerForDelegate(hide), Flags = 0x1 | 0x8 | 0x40 | 0x20000 | 0x1000000 };
            if (!ChooseFontW(&c)) return null;
        }
        finally { DestroyWindow(owner); }
        if (f.Face[0] == 0) return null;                       // OK with nothing picked
        int weight = f.Weight;
        string family = Family(&f, ref weight) ?? new string(f.Face);
        return new() { ["t"] = "font", ["family"] = family, ["file"] = "", ["weight"] = new[] { 400, 500, 600, 700 }.MinBy(w => Math.Abs(w - weight)) };
    }

    delegate IntPtr HookProc(IntPtr dlg, uint msg, IntPtr w, IntPtr l);
    static readonly HookProc hide = (dlg, msg, _, _) =>
    {
        if (msg == 0x110) foreach (int id in new[] { 0x442, 0x472, 0x446, 0x474 }) ShowWindow(GetDlgItem(dlg, id), 0);     // stc3 cmb3, stc7 cmb5
        return 0;
    };

    /// <summary>GDI's "Segoe UI Semibold" is Segoe UI at 600 to the taskbar.</summary>
    static string? Family(LOGFONTW* f, ref int weight)
    {
        IntPtr factory = 0, interop = 0, font = 0, family = 0, names = 0;
        try
        {
            var iid = new Guid("b859ee5a-d838-4b5b-a2e8-1adc7d93db48");
            if (DWriteCreateFactory(0, &iid, &factory) < 0) return null;
            if (((delegate* unmanaged<IntPtr, IntPtr*, int>)Slot(factory, 17))(factory, &interop) < 0) return null;            // GetGdiInterop
            if (((delegate* unmanaged<IntPtr, LOGFONTW*, IntPtr*, int>)Slot(interop, 3))(interop, f, &font) < 0) return null;  // CreateFontFromLOGFONT
            weight = ((delegate* unmanaged<IntPtr, int>)Slot(font, 4))(font);                                                  // GetWeight
            if (((delegate* unmanaged<IntPtr, IntPtr*, int>)Slot(font, 3))(font, &family) < 0) return null;                    // GetFontFamily
            if (((delegate* unmanaged<IntPtr, IntPtr*, int>)Slot(family, 6))(family, &names) < 0) return null;                 // GetFamilyNames
            uint i = 0, n = 0;
            int has = 0;
            fixed (char* en = "en-us") ((delegate* unmanaged<IntPtr, char*, uint*, int*, int>)Slot(names, 4))(names, en, &i, &has);
            if (has == 0) i = 0;
            if (((delegate* unmanaged<IntPtr, uint, uint*, int>)Slot(names, 7))(names, i, &n) < 0 || n > 200) return null;     // GetStringLength
            var s = new char[n + 1];
            fixed (char* p = s) if (((delegate* unmanaged<IntPtr, uint, char*, uint, int>)Slot(names, 8))(names, i, p, n + 1) < 0) return null;
            return new string(s, 0, (int)n);
        }
        finally { foreach (var o in new[] { names, family, font, interop, factory }) if (o != 0) Marshal.Release(o); }
    }
    static void* Slot(IntPtr o, int n) => (*(void***)o)[n];

    // ---------------- a file ----------------

    static JsonObject? Import() => PickFile("Import a font for GPU Orbit", "Fonts (*.ttf, *.otf, *.ttc)\0*.ttf;*.otf;*.ttc\0\0") is string f ? Add(f) : null;

    /// <summary>Windows' file window. A shortcut is given as itself, not as what it leads to. Null: cancelled.</summary>
    public static string? PickFile(string heading, string kinds)
    {
        SetThreadDpiAwarenessContext(-4);
        var path = new char[1024];
        IntPtr owner = Owner();
        try
        {
            fixed (char* p = path, filter = kinds, title = heading)
            {
                // explorer's look; the file has to exist; leave the current folder alone
                var o = new OPENFILENAMEW { Size = sizeof(OPENFILENAMEW), Owner = owner, Filter = filter, File = p, MaxFile = path.Length, Title = title, Flags = 0x100000 | 0x80000 | 0x1000 | 0x800 | 0x8 | 0x4 };
                if (!GetOpenFileNameW(&o)) return null;
            }
        }
        finally { DestroyWindow(owner); }
        return new string(path, 0, Array.IndexOf(path, '\0'));
    }

    /// <summary>Copy it in, if it is a font.</summary>
    public static JsonObject Add(string path)
    {
        var info = new FileInfo(path);
        if (info.Length > 64 << 20) return Failed("That file is too big");
        byte[] b = File.ReadAllBytes(path);
        if (NameOf(b) is not string family) return Failed("That file isn\u2019t a font");
        Directory.CreateDirectory(Dir);
        string to = Path.Combine(Dir, info.Name);
        if (!string.Equals(Path.GetFullPath(path), to, StringComparison.OrdinalIgnoreCase))
        {
            // the taskbar may be holding the same one from an earlier import
            for (int i = 2; File.Exists(to) && !File.ReadAllBytes(to).AsSpan().SequenceEqual(b); i++)
                to = Path.Combine(Dir, $"{Path.GetFileNameWithoutExtension(info.Name)}-{i}{info.Extension}");
            if (!File.Exists(to)) File.WriteAllBytes(to, b);
        }
        return new() { ["t"] = "font", ["family"] = family, ["file"] = to };
    }

    /// <summary>The family's name from the font's own name table: the typographic one (16), else the plain one (1). Null: not a font.</summary>
    public static string? NameOf(byte[] b)
    {
        try
        {
            int U16(int at) => b[at] << 8 | b[at + 1];
            int U32(int at) => checked((int)((uint)U16(at) << 16 | (uint)U16(at + 2)));
            int font = Encoding.ASCII.GetString(b, 0, 4) == "ttcf" ? U32(12) : 0;            // a collection: its first
            if (U32(font) is not (0x00010000 or 0x4F54544F or 0x74727565)) return null;
            for (int i = 0, t = font + 12; i < U16(font + 4); i++, t += 16)
            {
                if (Encoding.ASCII.GetString(b, t, 4) != "name") continue;
                int name = U32(t + 8), text = name + U16(name + 4), best = -1;
                string? found = null;
                for (int k = 0, r = name + 6; k < U16(name + 2); k++, r += 12)
                {
                    int id = U16(r + 6);
                    if (U16(r) != 3 || id is not (1 or 16)) continue;                          // Windows' own records, UTF-16
                    int score = (id == 16 ? 2 : 0) + (U16(r + 4) == 0x409 ? 1 : 0);
                    if (score <= best) continue;
                    best = score;
                    found = Encoding.BigEndianUnicode.GetString(b, text + U16(r + 10), U16(r + 8)).Trim();
                }
                return string.IsNullOrEmpty(found) || found.Any(char.IsControl) ? null : found;
            }
        }
        catch (Exception e) when (e is IndexOutOfRangeException or ArgumentException or OverflowException) { }
        return null;
    }

    // ---------------- Windows ----------------

    /// <summary>The dialogs open over this: a window nobody sees, in the middle of the main display and in front.</summary>
    static IntPtr Owner()
    {
        int w = GetSystemMetrics(0), h = GetSystemMetrics(1);
        IntPtr o = CreateWindowExW(0x8 | 0x80, "Static", "GPU Orbit", 0x80000000, w / 2 - w / 8, h / 4, 0, 0, 0, 0, 0, 0);
        ShowWindow(o, 5);
        SetForegroundWindow(o);
        return o;
    }

    [StructLayout(LayoutKind.Sequential)]
    struct LOGFONTW
    {
        public int Height, Width, Escapement, Orientation, Weight;
        public byte Italic, Underline, StrikeOut, CharSet, OutPrecision, ClipPrecision, Quality, PitchAndFamily;
        public fixed char Face[32];
    }
    [StructLayout(LayoutKind.Sequential)]
    struct CHOOSEFONTW
    {
        public int Size;
        public IntPtr Owner, Dc;
        public LOGFONTW* Font;
        public int PointSize, Flags;
        public uint Color;
        public IntPtr Data, Hook;
        public char* Template;
        public IntPtr Instance;
        public char* Style;
        public ushort FontType, Pad;
        public int SizeMin, SizeMax;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct OPENFILENAMEW
    {
        public int Size;
        public IntPtr Owner, Instance;
        public char* Filter, CustomFilter;
        public int MaxCustomFilter, FilterIndex;
        public char* File;
        public int MaxFile;
        public char* FileTitle;
        public int MaxFileTitle;
        public char* InitialDir, Title;
        public int Flags;
        public ushort FileOffset, FileExtension;
        public char* DefExt;
        public IntPtr Data, Hook;
        public char* Template;
        public IntPtr Reserved;
        public int Reserved2, FlagsEx;
    }
    [DllImport("comdlg32.dll")] static extern bool ChooseFontW(CHOOSEFONTW* c);
    [DllImport("comdlg32.dll")] static extern bool GetOpenFileNameW(OPENFILENAMEW* o);
    [DllImport("dwrite.dll")] static extern int DWriteCreateFactory(int type, Guid* iid, IntPtr* factory);
    [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
    [DllImport("user32.dll")] static extern int GetSystemMetrics(int n);
    [DllImport("user32.dll")] static extern IntPtr GetDlgItem(IntPtr d, int id);
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr w, int how);
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr w);
    [DllImport("user32.dll")] static extern bool DestroyWindow(IntPtr w);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr CreateWindowExW(uint ex, string cls, string name, uint style, int x, int y, int w, int h, IntPtr parent, IntPtr menu, IntPtr inst, IntPtr p);
}

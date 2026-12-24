using System.Runtime.InteropServices;

namespace GpuOrbit;

/// <summary>
/// One hidden window on its own thread, for the three things Windows only delivers to a window:
///  - that Windows is restarting or shutting down, which is when a queued MUX change is written. (It must be a
///    top-level window: message-only ones are not told.)
///  - raw touchpad reports (Raw Input), while the widget's menu is open: explorer never sees a two-finger swipe
///    over the menu (Windows takes it first), so it is read here and passed on as "swipe left/right";
///  - a notification when the widget can't be in the taskbar to say so itself. The tray icon a notification
///    needs is there only while it shows.
/// </summary>
static unsafe class HelperWindow
{
    const uint WM_QUERYENDSESSION = 0x0011, WM_ENDSESSION = 0x0016, LOGOFF = 0x80000000, CLOSEAPP = 1, WM_INPUT = 0x00FF, WM_APP = 0x8000, WM_PAD = WM_APP + 1, WM_NOTICE = WM_APP + 2, WM_TRAY = WM_APP + 3;
    const int NIN_BALLOONHIDE = 0x403, NIN_BALLOONTIMEOUT = 0x404, NIN_BALLOONUSERCLICK = 0x405;

    static IntPtr hwnd;
    static WndProc? proc;                       // kept alive: Windows calls it
    static readonly object gate = new();
    static (string title, string text, Action? click) notice;
    static Action? onClick;
    static DateTime padUntil;

    public static Action? SessionEnding;        // restart or shutdown, for certain (not a sign-out)
    public static Action? Asked;                // Windows asks whether it may restart or shut down. It gives up on us after 5 s
    public static Action<bool>? Swiped;         // true: right

    public static void Start()
    {
        var ready = new ManualResetEventSlim();
        new Thread(() => Loop(ready)) { IsBackground = true, Name = "window" }.Start();
        ready.Wait(3000);
    }

    /// <summary>Listen to the touchpad (the menu is open) or stop. Stops by itself after 10 minutes.</summary>
    public static string Pad(bool on)
    {
        padUntil = on ? DateTime.UtcNow.AddMinutes(10) : DateTime.MinValue;
        PostMessage(hwnd, WM_PAD, on ? 1 : 0, 0);
        return "ok";
    }

    public static void Notify(string title, string text, Action? click)
    {
        lock (gate) notice = (title, text, click);
        PostMessage(hwnd, WM_NOTICE, 0, 0);
    }

    static void Loop(ManualResetEventSlim ready)
    {
        proc = Handle;
        var wc = new WNDCLASS { lpfnWndProc = Marshal.GetFunctionPointerForDelegate(proc), lpszClassName = "GpuOrbitHelper" };
        RegisterClass(ref wc);
        hwnd = CreateWindowEx(0x80, "GpuOrbitHelper", "GPU Orbit Helper", 0x80000000, 0, 0, 0, 0, 0, 0, 0, 0);   // WS_POPUP, never shown
        if (hwnd == IntPtr.Zero) Log.Warn($"window: not created ({Marshal.GetLastWin32Error()})");
        SetProcessShutdownParameters(0x100, 0);     // told last, once every other app has let Windows go
        ready.Set();
        while (GetMessage(out var m, 0, 0, 0) > 0) DispatchMessage(ref m);
    }

    static IntPtr Handle(IntPtr h, uint msg, IntPtr w, IntPtr l)
    {
        try
        {
            switch (msg)
            {
                case WM_QUERYENDSESSION:
                    if (((uint)(l.ToInt64() & 0xFFFFFFFF) & (LOGOFF | CLOSEAPP)) == 0) Asked?.Invoke();
                    return 1;
                case WM_ENDSESSION:
                    uint how = (uint)(l.ToInt64() & 0xFFFFFFFF);
                    Log.Info($"end of session: sure={w != 0} flags={how:x}");
                    if (w != 0 && (how & (LOGOFF | CLOSEAPP)) == 0) SessionEnding?.Invoke();
                    return 0;
                case WM_PAD: Register(w != 0); return 0;
                case WM_NOTICE: ShowNotice(); return 0;
                case WM_TRAY:
                    int what = (int)(l & 0xFFFF);
                    if (what == NIN_BALLOONUSERCLICK) onClick?.Invoke();
                    if (what is NIN_BALLOONUSERCLICK or NIN_BALLOONHIDE or NIN_BALLOONTIMEOUT) RemoveIcon();
                    return 0;
                case WM_INPUT:
                    if (DateTime.UtcNow > padUntil) Register(false);
                    else ReadInput(l);
                    break;                      // DefWindowProc frees it
            }
        }
        catch (Exception e) { Log.Warn("window: " + e.Message); }
        return DefWindowProc(h, msg, w, l);
    }

    // ---- touchpad ----

    static readonly Dictionary<IntPtr, PadDevice> devices = new();
    static readonly SwipeDetector detector = new();
    static bool registered;
    static int reports, swipes;

    static void Register(bool on)
    {
        if (on == registered) return;
        var d = new RAWINPUTDEVICE { page = 0x0D, usage = 0x05, flags = on ? 0x100u : 0x1u, target = on ? hwnd : 0 };   // INPUTSINK | REMOVE
        if (!RegisterRawInputDevices(&d, 1, (uint)sizeof(RAWINPUTDEVICE))) { Log.Warn($"touchpad: register failed ({Marshal.GetLastWin32Error()})"); return; }
        registered = on;
        if (!on) Log.Info($"touchpad: heard {reports} reports, {swipes} swipes while the menu was open");
        reports = swipes = 0;
        detector.Reset();
    }

    static void ReadInput(IntPtr handle)
    {
        uint size = 0, head = (uint)sizeof(RAWINPUTHEADER);
        GetRawInputData(handle, 0x10000003, null, &size, head);
        if (size == 0 || size > 65536) return;
        var buf = new byte[size];
        fixed (byte* b = buf)
        {
            if (GetRawInputData(handle, 0x10000003, b, &size, head) != size) return;
            var h = (RAWINPUTHEADER*)b;
            if (h->type != 2) return;                                    // RIM_TYPEHID
            if (!devices.TryGetValue(h->device, out var dev)) devices[h->device] = dev = new PadDevice(h->device);
            if (!dev.Ok) return;
            uint each = *(uint*)(b + head), count = *(uint*)(b + head + 4);
            reports += (int)count;
            for (uint i = 0; i < count; i++)
                if (dev.Read(b + head + 8 + i * each, each) is List<Finger> f && detector.Frame(f, Environment.TickCount64) is int dir and not 0)
                {
                    Log.Info($"touchpad: swipe {(dir > 0 ? "right" : "left")}");
                    swipes++;
                    Swiped?.Invoke(dir > 0);
                }
        }
    }

    public readonly record struct Finger(int Id, double X, double Y);        // mm

    /// <summary>Decodes a precision touchpad's reports: which fingers are down, and where, in mm.</summary>
    sealed class PadDevice
    {
        readonly byte[] pre = [];
        readonly List<(ushort link, double sx, double sy)> slots = new();
        readonly List<Finger> frame = new();
        int expected;
        public bool Ok => slots.Count > 0;

        public PadDevice(IntPtr device)
        {
            uint n = 0;
            GetRawInputDeviceInfo(device, 0x20000005, null, &n);             // RIDI_PREPARSEDDATA
            if (n == 0) return;
            pre = new byte[n];
            fixed (byte* p = pre)
            {
                if (GetRawInputDeviceInfo(device, 0x20000005, p, &n) == uint.MaxValue) return;
                var caps = new ushort[32];
                fixed (ushort* c = caps) if (HidP_GetCaps(p, c) != Success) return;
                ushort nv = caps[24];                                       // NumberInputValueCaps
                if (nv == 0) return;
                var vals = new byte[nv * 72];
                fixed (byte* v = vals)
                {
                    if (HidP_GetValueCaps(0, v, &nv, p) != Success) return;
                    var x = new Dictionary<ushort, double>();
                    var y = new Dictionary<ushort, double>();
                    for (int i = 0; i < nv; i++)
                    {
                        byte* k = v + i * 72;
                        ushort page = *(ushort*)k, link = *(ushort*)(k + 6), usage = *(ushort*)(k + 56);
                        if (page != 1 || usage is not (0x30 or 0x31)) continue;
                        (usage == 0x30 ? x : y)[link] = Scale(*(uint*)(k + 32), *(uint*)(k + 36), *(int*)(k + 40), *(int*)(k + 44), *(int*)(k + 48), *(int*)(k + 52));
                    }
                    foreach (var (link, sx) in x) if (y.TryGetValue(link, out double sy)) slots.Add((link, sx, sy));
                }
            }
            Log.Info($"touchpad: {slots.Count} finger slots, {(Ok ? $"{slots[0].sx * 1000:0.0} x {slots[0].sy * 1000:0.0} um per step" : "not usable")}");
        }

        // mm per logical step, from the pad's own description of its size
        static double Scale(uint exp, uint units, int lmin, int lmax, int pmin, int pmax)
        {
            if (lmax <= lmin) return 0.01;
            if (pmax <= pmin) return 100.0 / (lmax - lmin);                 // no size given: assume 100 mm
            int e = (int)(exp & 0xF); if (e > 7) e -= 16;
            double unit = (units & 0xF) == 3 ? 25.4 : 10;                   // inches, or cm
            return (pmax - pmin) * Math.Pow(10, e) * unit / (lmax - lmin);
        }

        /// <summary>One report. A frame with more fingers than a report holds spans several: null until complete.</summary>
        public List<Finger>? Read(byte* report, uint len)
        {
            fixed (byte* p = pre)
            {
                uint n;
                if (HidP_GetUsageValue(0, 0x0D, 0, 0x54, &n, p, report, len) == Success && n > 0)      // contact count: first report
                {
                    frame.Clear();
                    expected = (int)n;
                }
                if (expected == 0) return null;
                ushort* down = stackalloc ushort[16];
                foreach (var (link, sx, sy) in slots)
                {
                    if (expected == 0) break;
                    expected--;
                    uint nd = 16;
                    if (HidP_GetUsages(0, 0x0D, link, down, &nd, p, report, len) != Success) continue;
                    bool tip = false;
                    for (int i = 0; i < nd; i++) tip |= down[i] == 0x42;
                    uint id, x, y;
                    if (!tip || HidP_GetUsageValue(0, 0x0D, link, 0x51, &id, p, report, len) != Success
                        || HidP_GetUsageValue(0, 1, link, 0x30, &x, p, report, len) != Success
                        || HidP_GetUsageValue(0, 1, link, 0x31, &y, p, report, len) != Success) continue;
                    frame.Add(new Finger((int)id, x * sx, y * sy));
                }
                return expected == 0 ? frame : null;
            }
        }
    }

    /// <summary>Two fingers moving sideways together by 6 mm: one swipe, then nothing until they lift.</summary>
    public sealed class SwipeDetector
    {
        const double Far = 6;
        readonly Dictionary<int, Finger> from = new();
        bool done;
        long last;

        public void Reset() { from.Clear(); done = false; }

        /// <summary>1 right, -1 left, 0 nothing.</summary>
        public int Frame(List<Finger> f, long ms)
        {
            if (ms - last > 300) Reset();                                   // the pad reports all the time while touched
            last = ms;
            if (f.Count == 0) { Reset(); return 0; }
            if (f.Count > 2) { done = true; return 0; }                     // three or more: Windows' own gestures
            if (f.Count < 2) { from.Clear(); return 0; }                    // one lifted: `done` stays until both have
            if (from.Count != 2 || !from.ContainsKey(f[0].Id) || !from.ContainsKey(f[1].Id))
            {
                from.Clear();
                foreach (var g in f) from[g.Id] = g;
                return 0;
            }
            if (done) return 0;
            double dx0 = f[0].X - from[f[0].Id].X, dx1 = f[1].X - from[f[1].Id].X;
            double dy0 = f[0].Y - from[f[0].Id].Y, dy1 = f[1].Y - from[f[1].Id].Y;
            double dx = (dx0 + dx1) / 2, dy = (dy0 + dy1) / 2;
            if (Math.Abs(dy) >= Far && Math.Abs(dy) >= Math.Abs(dx)) { done = true; return 0; }        // scrolling up or down
            if (Math.Abs(dx) < Far || Math.Abs(dx) < 1.5 * Math.Abs(dy) || dx0 * dx1 <= 0) return 0;   // or pinching
            done = true;
            return dx > 0 ? 1 : -1;
        }
    }

    // ---- notification ----

    static void ShowNotice()
    {
        (string title, string text, Action? click) n;
        lock (gate) n = notice;
        onClick = n.click;
        var d = Icon();
        d.flags = 0x1 | 0x2 | 0x4 | 0x10;                                   // MESSAGE | ICON | TIP | INFO
        d.icon = LoadIcon(0, 32515);                                        // IDI_WARNING
        d.tip = "GPU Orbit";
        d.infoTitle = n.title;
        d.info = n.text;
        d.infoFlags = 2;                                                    // NIIF_WARNING
        if (!Shell_NotifyIcon(0, ref d)) Shell_NotifyIcon(1, ref d);
        Log.Info($"notice: {n.title} | {n.text}");
    }

    static void RemoveIcon() { var d = Icon(); Shell_NotifyIcon(2, ref d); }

    static NOTIFYICONDATA Icon() => new()
    {
        size = (uint)Marshal.SizeOf<NOTIFYICONDATA>(), hwnd = hwnd, id = 1, callback = WM_TRAY, tip = "", info = "", infoTitle = "",
    };

    // ---- Windows ----

    const int Success = 0x00110000;                                         // HIDP_STATUS_SUCCESS
    delegate IntPtr WndProc(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [StructLayout(LayoutKind.Sequential)] struct RAWINPUTDEVICE { public ushort page, usage; public uint flags; public IntPtr target; }
    [StructLayout(LayoutKind.Sequential)] struct RAWINPUTHEADER { public uint type, size; public IntPtr device, wParam; }
    [StructLayout(LayoutKind.Sequential)] struct MSG { public IntPtr h; public uint m; public IntPtr w, l; public uint t; public int x, y; public uint p; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct WNDCLASS
    {
        public uint style; public IntPtr lpfnWndProc; public int cbClsExtra, cbWndExtra;
        public IntPtr hInstance, hIcon, hCursor, hbrBackground; public string? lpszMenuName; public string lpszClassName;
    }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct NOTIFYICONDATA
    {
        public uint size; public IntPtr hwnd; public uint id, flags, callback; public IntPtr icon;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string tip;
        public uint state, stateMask;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string info;
        public uint version;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string infoTitle;
        public uint infoFlags; public Guid guid; public IntPtr balloonIcon;
    }
    [DllImport("user32", CharSet = CharSet.Unicode)] static extern ushort RegisterClass(ref WNDCLASS c);
    [DllImport("user32", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr CreateWindowEx(uint ex, string cls, string name, uint style, int x, int y, int w, int h, IntPtr parent, IntPtr menu, IntPtr inst, IntPtr p);
    [DllImport("user32", CharSet = CharSet.Unicode)] static extern IntPtr DefWindowProc(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32", CharSet = CharSet.Unicode)] static extern int GetMessage(out MSG m, IntPtr h, uint a, uint b);
    [DllImport("user32", CharSet = CharSet.Unicode)] static extern IntPtr DispatchMessage(ref MSG m);
    [DllImport("user32", CharSet = CharSet.Unicode)] static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("kernel32")] static extern bool SetProcessShutdownParameters(uint level, uint flags);
    [DllImport("user32")] static extern IntPtr LoadIcon(IntPtr inst, IntPtr name);
    [DllImport("user32", SetLastError = true)] static extern bool RegisterRawInputDevices(RAWINPUTDEVICE* d, uint n, uint size);
    [DllImport("user32")] static extern uint GetRawInputData(IntPtr h, uint cmd, void* data, uint* size, uint head);
    [DllImport("user32", EntryPoint = "GetRawInputDeviceInfoW")] static extern uint GetRawInputDeviceInfo(IntPtr h, uint cmd, void* data, uint* size);
    [DllImport("shell32", CharSet = CharSet.Unicode, EntryPoint = "Shell_NotifyIconW")] static extern bool Shell_NotifyIcon(uint msg, ref NOTIFYICONDATA d);
    [DllImport("hid")] static extern int HidP_GetCaps(byte* pre, ushort* caps);
    [DllImport("hid")] static extern int HidP_GetValueCaps(int type, byte* caps, ushort* n, byte* pre);
    [DllImport("hid")] static extern int HidP_GetUsageValue(int type, ushort page, ushort link, ushort usage, uint* v, byte* pre, byte* report, uint len);
    [DllImport("hid")] static extern int HidP_GetUsages(int type, ushort page, ushort link, ushort* list, uint* n, byte* pre, byte* report, uint len);
}

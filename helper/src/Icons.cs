using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace GpuOrbit;

/// <summary>
/// Icons the user brought for their own buttons: a picture, a drawing (SVG), or the icon of a program or shortcut. Each is made into
/// 48 x 48 pixels here and only those are kept and sent, so the taskbar never opens a file or decodes one. One in black, white or grey is
/// drawn in the ink of its tile, as the built-in icons are; one with colours of its own keeps them.
/// </summary>
static unsafe class Icons
{
    public sealed class Icon
    {
        public string Id { get; set; } = "";                    // "i" + 8 hex of what it looks like: the same picture twice is one icon
        public bool Tint { get; set; }
        public string Px { get; set; } = "";                    // base64: the coverage of each pixel if Tint, else BGRA, premultiplied
    }

    public const int Side = 48, Most = 15;
    const int Big = 1024, TooBig = 16 << 20;
    static string ListFile => Path.Combine(Log.Dir, "script-icons.json");
    static readonly object gate = new();
    static List<Icon>? list;

    public static bool IsId(string s) => Regex.IsMatch(s, "^i[0-9a-f]{8}$");
    public static bool Has(string id) { lock (gate) return All.Exists(i => i.Id == id); }

    static List<Icon> All
    {
        get
        {
            if (list != null) return list;
            try { list = File.Exists(ListFile) ? JsonSerializer.Deserialize<List<Icon>>(File.ReadAllText(ListFile)) ?? new() : new(); }
            catch (Exception e) when (e is IOException or JsonException or UnauthorizedAccessException) { Log.Warn("icons: " + e.Message); list = new(); }
            list.RemoveAll(i => !IsId(i.Id ?? "") || (i.Px ?? "").Length != (Side * Side * (i.Tint ? 1 : 4) + 2) / 3 * 4);
            return list;
        }
    }

    static void Keep()
    {
        Directory.CreateDirectory(Log.Dir);
        File.WriteAllText(ListFile + ".tmp", JsonSerializer.Serialize(list));
        File.Move(ListFile + ".tmp", ListFile, true);
    }

    public static JsonObject Latest
    {
        get
        {
            lock (gate)
                return new()
                {
                    ["t"] = "icons",
                    ["items"] = string.Join(",", All.Select(i => i.Id)),
                    ["b"] = new JsonObject(All.Select(i => KeyValuePair.Create(i.Id, (JsonNode?)new JsonObject { ["tint"] = i.Tint, ["px"] = i.Px }))),
                };
        }
    }

    /// <summary>Take it in; the oldest that no button uses makes room. Throws Bad with what to say.</summary>
    public static string Add(string path, Func<string, bool> used) => Take(Read(path), used);

    public static string Take((byte[] px, int w, int h) pic, Func<string, bool> used)
    {
        var icon = Make(pic.px, pic.w, pic.h);
        lock (gate)
        {
            if (All.Exists(i => i.Id == icon.Id)) return icon.Id;
            while (All.Count >= Most)
            {
                int at = All.FindIndex(i => !used(i.Id));
                All.RemoveAt(Math.Max(at, 0));
            }
            All.Add(icon);
            Keep();
        }
        return icon.Id;
    }

    public static bool Remove(string id, Func<string, bool> used)
    {
        lock (gate)
        {
            if (used(id) || All.RemoveAll(i => i.Id == id) == 0) return false;
            Keep();
            return true;
        }
    }

    public sealed class Bad : Exception { public Bad(string say) : base(say) { } }

    // ---------------- from any size to 48 x 48 ----------------

    /// <summary>Its empty margins off, centred, and small. px: BGRA, premultiplied.</summary>
    public static Icon Make(byte[] px, int w, int h)
    {
        int l = w, t = h, r = -1, b = -1;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if (px[(y * w + x) * 4 + 3] > 8) { l = Math.Min(l, x); r = Math.Max(r, x); t = Math.Min(t, y); b = Math.Max(b, y); }
        if (r < 0) throw new Bad("Not a picture");               // nothing on it
        int cw = r - l + 1, ch = b - t + 1;

        // one shade of grey, with something around it: a sign, not a picture
        double n = 0, sum = 0, sq = 0, clear = 0;
        bool colour = false;
        for (int y = t; y <= b; y++)
            for (int x = l; x <= r; x++)
            {
                int i = (y * w + x) * 4, a = px[i + 3];
                if (a < 128) clear++;
                if (a < 200) continue;
                int hi = Math.Max(px[i], Math.Max(px[i + 1], px[i + 2])), lo = Math.Min(px[i], Math.Min(px[i + 1], px[i + 2]));
                if ((hi - lo) * 255 / a > 24) colour = true;
                double v = hi * 255.0 / a;
                n++; sum += v; sq += v * v;
            }
        double spread = n == 0 ? 0 : Math.Sqrt(Math.Max(0, sq / n - sum / n * (sum / n)));
        bool tint = !colour && spread < 20 && clear > 0.08 * cw * ch;
        bool solid = clear < 0.01 * cw * ch;                     // a photo or a screenshot: it gets round corners

        double fit = tint ? Side - 4 : Side, k = Math.Max(cw, ch) / fit, ox = (Side - cw / k) / 2, oy = (Side - ch / k) / 2;
        var o = new byte[Side * Side * 4];
        for (int y = 0; y < Side; y++)
            for (int x = 0; x < Side; x++)
            {
                double x0 = (x - ox) * k, x1 = x0 + k, y0 = (y - oy) * k, y1 = y0 + k;
                double s0 = 0, s1 = 0, s2 = 0, s3 = 0;
                for (int v = Math.Max(0, (int)Math.Floor(y0)); v < Math.Min(ch, y1); v++)
                    for (int u = Math.Max(0, (int)Math.Floor(x0)); u < Math.Min(cw, x1); u++)
                    {
                        double part = (Math.Min(u + 1, x1) - Math.Max(u, x0)) * (Math.Min(v + 1, y1) - Math.Max(v, y0));
                        if (part <= 0) continue;
                        int i = ((v + t) * w + u + l) * 4;
                        s0 += px[i] * part; s1 += px[i + 1] * part; s2 += px[i + 2] * part; s3 += px[i + 3] * part;
                    }
                double round = solid ? Corner(x + 0.5, y + 0.5, ox, oy, Side - 2 * ox, Side - 2 * oy, 11) : 1, f = round / (k * k);
                int at = (y * Side + x) * 4;
                o[at] = Byte(s0 * f); o[at + 1] = Byte(s1 * f); o[at + 2] = Byte(s2 * f); o[at + 3] = Byte(s3 * f);
            }
        if (tint) o = Enumerable.Range(0, Side * Side).Select(i => o[i * 4 + 3]).ToArray();
        string id = "i" + Convert.ToHexString(SHA256.HashData(o))[..8].ToLowerInvariant();
        return new() { Id = id, Tint = tint, Px = Convert.ToBase64String(o) };
    }
    static byte Byte(double v) => (byte)Math.Clamp((int)Math.Round(v), 0, 255);
    static double Corner(double x, double y, double l, double t, double w, double h, double r)
    {
        r = Math.Min(r, Math.Min(w, h) / 2);
        double dx = Math.Max(Math.Max(l + r - x, x - (l + w - r)), 0), dy = Math.Max(Math.Max(t + r - y, y - (t + h - r)), 0);
        return Math.Clamp(r - Math.Sqrt(dx * dx + dy * dy) + 0.5, 0, 1);
    }

    // ---------------- reading a file ----------------

    public static (byte[] px, int w, int h) Read(string path)
    {
        string ext = Path.GetExtension(path).ToLowerInvariant();
        if (!File.Exists(path)) throw new Bad("File not found");
        void* wic = null;
        try
        {
            Guid clsid = new("cacaf262-9370-4615-a13b-9f5539da4c0a"), iid = new("ec5ec8a9-c395-4314-9c77-54d7a935ff70");
            Ok(CoCreateInstance(&clsid, null, 1, &iid, &wic));
            if (ext is ".exe" or ".lnk") return OfProgram(wic, path);
            if (new FileInfo(path).Length > TooBig) throw new Bad("That file is too big");
            byte[] file = File.ReadAllBytes(path);
            return ext == ".svg" ? OfDrawing(wic, file) : OfPicture(wic, file);
        }
        catch (COMException e) { Log.Info($"icons: {ext}: 0x{e.HResult:x8}"); throw new Bad("Not a picture"); }
        finally { Free(wic); }
    }

    static (byte[], int, int) OfPicture(void* wic, byte[] file)
    {
        void* stream = null, dec = null, best = null;
        try
        {
            stream = Stream(file);
            Ok(((delegate* unmanaged[Stdcall]<void*, void*, Guid*, uint, void**, int>)At(wic, 4))(wic, stream, null, 0, &dec));
            uint n = 0, most = 0;
            Ok(((delegate* unmanaged[Stdcall]<void*, uint*, int>)At(dec, 12))(dec, &n));
            for (uint i = 0; i < Math.Min(n, 32); i++)           // an .ico has several sizes
            {
                void* f = null;
                if (((delegate* unmanaged[Stdcall]<void*, uint, void**, int>)At(dec, 13))(dec, i, &f) < 0) continue;
                var (w, _) = Size(f);
                if (w > most) { most = w; Free(best); best = f; } else Free(f);
            }
            if (best == null) throw new Bad("Not a picture");
            return Pixels(wic, best);
        }
        finally { Free(best); Free(dec); Free(stream); }
    }

    /// <summary>The icon Windows shows for it.</summary>
    static (byte[], int, int) OfProgram(void* wic, string path)
    {
        void* item = null, src = null;
        IntPtr bmp = 0;
        try
        {
            Guid iid = new("bcc18b79-ba16-442f-80c4-8a59c30c463b");
            fixed (char* p = path) Ok(SHCreateItemFromParsingName(p, null, &iid, &item));
            Ok(((delegate* unmanaged[Stdcall]<void*, SIZE, int, IntPtr*, int>)At(item, 3))(item, new SIZE { W = 256, H = 256 }, 0x4 | 0x1, &bmp));     // the icon, larger is fine
            Ok(((delegate* unmanaged[Stdcall]<void*, IntPtr, IntPtr, int, void**, int>)At(wic, 21))(wic, bmp, 0, 1, &src));                              // premultiplied
            return Pixels(wic, src);
        }
        finally { Free(src); if (bmp != 0) DeleteObject(bmp); Free(item); }
    }

    static (byte[], int, int) OfDrawing(void* wic, byte[] file)
    {
        const int s = 384;
        void* stream = null, bmp = null, d2d = null, rt = null, dc = null, doc = null;
        try
        {
            byte[] xml = Encoding.UTF8.GetBytes(Whole(Scripts.TextOf(file) ?? throw new Bad("Not a picture")));
            Guid format = Pbgra, iid = new("06152247-6f50-465a-9245-118bfd3b6007"), five = new("7836d248-68cc-4df6-b9e8-de991bf62eb7");
            Ok(((delegate* unmanaged[Stdcall]<void*, uint, uint, Guid*, int, void**, int>)At(wic, 17))(wic, s, s, &format, 2, &bmp));
            Ok(D2D1CreateFactory(0, &iid, null, &d2d));
            var props = new TARGET { Format = 87, Alpha = 1, DpiX = 96, DpiY = 96 };
            Ok(((delegate* unmanaged[Stdcall]<void*, void*, TARGET*, void**, int>)At(d2d, 13))(d2d, bmp, &props, &rt));
            Ok(((delegate* unmanaged[Stdcall]<void*, Guid*, void**, int>)At(rt, 0))(rt, &five, &dc));
            stream = Stream(xml);
            Ok(((delegate* unmanaged[Stdcall]<void*, void*, SIZEF, void**, int>)At(dc, 115))(dc, stream, new SIZEF { W = s, H = s }, &doc));
            ((delegate* unmanaged[Stdcall]<void*, void>)At(dc, 48))(dc);
            ((delegate* unmanaged[Stdcall]<void*, void*, void>)At(dc, 116))(dc, doc);
            Ok(((delegate* unmanaged[Stdcall]<void*, ulong*, ulong*, int>)At(dc, 49))(dc, null, null));
            return Pixels(wic, bmp);
        }
        finally { Free(doc); Free(dc); Free(rt); Free(d2d); Free(bmp); Free(stream); }
    }

    /// <summary>So that it fills what it is drawn on, whatever size it says it has.</summary>
    public static string Whole(string svg)
    {
        svg = Regex.Replace(svg, @"<!DOCTYPE[^>\[]*(\[[^\]]*\])?[^>]*>", "", RegexOptions.IgnoreCase).Replace("currentColor", "#000000");
        return Regex.Replace(svg, @"<svg\b[^>]*>", m =>
        {
            string tag = m.Value;
            string Of(string name) => Regex.Match(tag, $@"\s{name}\s*=\s*[""']\s*([\d.]+)\s*(px)?\s*[""']").Groups[1].Value;
            string w = Of("width"), h = Of("height");
            bool box = Regex.IsMatch(tag, @"\sviewBox\s*=");
            if (!box && (w == "" || h == "")) return tag;
            tag = Regex.Replace(tag, @"\s(width|height)\s*=\s*(""[^""]*""|'[^']*')", "");
            return box ? tag : tag.Insert(4, $" viewBox=\"0 0 {w} {h}\"");
        }, RegexOptions.None, TimeSpan.FromSeconds(1));
    }

    static (byte[], int, int) Pixels(void* wic, void* src)
    {
        void* small = null, conv = null;
        try
        {
            var (w, h) = Size(src);
            if (w == 0 || h == 0 || w > 20000 || h > 20000) throw new Bad("Not a picture");
            void* from = src;
            if (w > Big || h > Big)
            {
                double k = (double)Big / Math.Max(w, h);
                w = Math.Max(1, (uint)(w * k)); h = Math.Max(1, (uint)(h * k));
                Ok(((delegate* unmanaged[Stdcall]<void*, void**, int>)At(wic, 11))(wic, &small));
                Ok(((delegate* unmanaged[Stdcall]<void*, void*, uint, uint, int, int>)At(small, 8))(small, src, w, h, 3));
                from = small;
            }
            Guid format = Pbgra;
            Ok(((delegate* unmanaged[Stdcall]<void*, void**, int>)At(wic, 10))(wic, &conv));
            Ok(((delegate* unmanaged[Stdcall]<void*, void*, Guid*, int, void*, double, int, int>)At(conv, 8))(conv, from, &format, 0, null, 0, 0));
            var px = new byte[w * h * 4];
            fixed (byte* p = px) Ok(((delegate* unmanaged[Stdcall]<void*, void*, uint, uint, byte*, int>)At(conv, 7))(conv, null, w * 4, (uint)px.Length, p));
            return (px, (int)w, (int)h);
        }
        finally { Free(conv); Free(small); }
    }

    static readonly Guid Pbgra = new("6fddc324-4e03-4bfe-b185-3d77768dc910");
    static (uint, uint) Size(void* src) { uint w = 0, h = 0; Ok(((delegate* unmanaged[Stdcall]<void*, uint*, uint*, int>)At(src, 3))(src, &w, &h)); return (w, h); }
    static void* Stream(byte[] b) { fixed (byte* p = b) { void* s = SHCreateMemStream(p, (uint)b.Length); return s != null ? s : throw new Bad("Not a picture"); } }
    static void* At(void* o, int i) => (*(void***)o)[i];
    static void Free(void* o) { if (o != null) ((delegate* unmanaged[Stdcall]<void*, uint>)At(o, 2))(o); }
    static void Ok(int hr) { if (hr < 0) throw new COMException("", hr); }

    [StructLayout(LayoutKind.Sequential)] struct SIZE { public int W, H; }
    [StructLayout(LayoutKind.Sequential)] struct SIZEF { public float W, H; }
    [StructLayout(LayoutKind.Sequential)] struct TARGET { public int Type, Format, Alpha; public float DpiX, DpiY; public int Usage, Level; }
    [DllImport("ole32.dll")] static extern int CoCreateInstance(Guid* clsid, void* outer, uint where, Guid* iid, void** o);
    [DllImport("shlwapi.dll")] static extern void* SHCreateMemStream(byte* p, uint n);
    [DllImport("shell32.dll")] static extern int SHCreateItemFromParsingName(char* path, void* bind, Guid* iid, void** o);
    [DllImport("d2d1.dll")] static extern int D2D1CreateFactory(int type, Guid* iid, void* options, void** o);
    [DllImport("gdi32.dll")] static extern int DeleteObject(IntPtr o);
}

using System;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Shapes;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;
using Path = System.IO.Path;

namespace OrbitSetup;

// Dual boot. Windows and Linux can't run at the same time, so each leaves the other a file on the EFI partition, which is never
// encrypted (helper\src\Esp.cs, Share.cs; Linux's half is shared.py). Only administrators can read it: before anything is
// installed that takes the approval installing needs anyway; later the helper's task leaves a copy in Places.Safe.
// dual-boot-windows.json next to our log says for the helper what was chosen here.

class DualBoot
{
    public bool Linux, Waiting, Wants;                                       // Waiting: a GPU mode is queued. Wants: said so before
    public bool Unknown;                                                     // what Linux left couldn't be read yet
    public string Name = "Linux", Other = "", Mine = "";                     // Other, Mine: started | installed, "" neither
    /// <summary>It was begun over there, and this is where it goes on.</summary>
    public bool Again => Other != "" && Mine == "";
}

static class Dual
{
    const string Note = "dual-boot-windows.json";
    public static Func<bool> LinuxThere = OrbitShared.LinuxDisk.There;                        // replaced in tests
    static string Copy => Path.Combine(Places.Safe, "shared.json");

    /// <summary>them: what Linux left, when it was just read.</summary>
    public static DualBoot Look(string them = null)
    {
        var d = new DualBoot { Linux = LinuxThere() };
        if (!d.Linux) return d;
        if (them == null) { d.Unknown = !File.Exists(Copy); them = Read(Copy); }
        string us = Read(Note);
        d.Mine = Text(us, "state"); d.Wants = Regex.IsMatch(us, "\"wants\"\\s*:\\s*true");
        d.Other = Text(them, "state") is "started" or "installed" ? Text(them, "state") : "";
        if (d.Other != "" && Text(them, "os") is var n && n != "") d.Name = n;
        d.Waiting = Regex.Match(Read("state.json"), "\"MuxQueued\"\\s*:\\s*(-?\\d+)") is var q && q.Success && q.Groups[1].Value != "-1";
        return d;
    }

    static string Read(string file)
    {
        try { return File.ReadAllText(Path.Combine(Places.Data, file)); }
        catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { return ""; }
    }
    static string Text(string json, string name) => Regex.Match(json, "\"" + name + "\"\\s*:\\s*\"([\\w .+-]{1,40})\"").Groups[1].Value;

    /// <summary>other: what was found on Linux, for the row in the settings when Orbit isn't wanted there from here.</summary>
    public static void Write(string state, bool wants, string other = "")
    {
        Directory.CreateDirectory(Places.Data);
        string to = Path.Combine(Places.Data, Note), tmp = to + ".tmp";
        File.WriteAllText(tmp, "{\"os\": \"Windows\", \"state\": \"" + state + "\", \"wants\": " + (wants ? "true" : "false") + ", \"orbit\": \"" + Payload.WidgetVersion + "\"" + (other != "" ? ", \"linux\": \"" + other + "\"" : "") + "}\n");
        if (File.Exists(to)) File.Replace(tmp, to, null); else File.Move(tmp, to);
        Log.Line("dual boot: " + state + (wants ? ", Linux too" : ""));
    }
    public static void Forget() { try { File.Delete(Path.Combine(Places.Data, Note)); } catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { } }

}

/// <summary>The two systems' glyphs, in one colour like the icons. The widget has the same Tux.</summary>
static class Glyph
{
    static Canvas Draw(double w, double h, double k, params string[] all)
    {
        var c = new Canvas { Width = w * k, Height = h * k, IsHitTestVisible = false };
        foreach (string d in all) c.Children.Add(new System.Windows.Shapes.Path { Data = Geometry.Parse(d), Fill = new SolidColorBrush(C.Text), RenderTransform = new ScaleTransform(k, k) });
        return c;
    }
    /// <summary>100 x 120. Eyes, beak and belly are holes.</summary>
    public static Canvas Tux(double high) => Draw(100, 120, high / 120,
        "F0 M50,2 C35,2 29,13 29,27 C29,39 25,45 19,56 C12,69 10,80 13,91 C15,99 22,104 31,104 L69,104 C78,104 85,99 87,91 C90,80 88,69 81,56 C75,45 71,39 71,27 C71,13 65,2 50,2 Z M42,17 A4.2,5.2 0 1 1 41.99,17 Z M58,17 A4.2,5.2 0 1 1 57.99,17 Z M50,30 L58,34.5 C55,40 45,40 42,34.5 Z M50,48 C39,48 31,64 31,77 C31,88 39,94 50,94 C61,94 69,88 69,77 C69,64 61,48 50,48 Z",
        "M18,109 H43 A5,5 0 0 1 43,119 H18 A5,5 0 0 1 18,109 Z M57,109 H82 A5,5 0 0 1 82,119 H57 A5,5 0 0 1 57,109 Z");
    public static Canvas Windows(double high) => Draw(100, 100, high / 100, "M0,0 H47 V47 H0 Z M53,0 H100 V47 H53 Z M0,53 H47 V100 H0 Z M53,53 H100 V100 H53 Z");
}

partial class Setup
{
    DualBoot dual; Page dualPage;
    bool linuxToo, connected;
    Rectangle dualLine; Canvas dualRow; Pill dualAsk; TextBlock dualHead, dualSub; Canvas dualMark;
    const double DualLine = 128;
    /// <summary>The other setup was here first: its button goes on from there.</summary>
    bool Finishing => dualPage != null && page >= 0 && pages[page] == dualPage && dual.Again && !connected;

    void BuildDual()
    {
        var p = dualPage = new Page();
        dualHead = Ui.Text(44, 500, C.White); dualHead.Width = Inner;
        dualMark = Glyph.Tux(38); dualMark.Opacity = 0;
        var top = new Canvas(); top.Children.Add(dualHead); top.Children.Add(Ui.At(dualMark, Inner - 32, 11));
        p.Add(top, Pad, 40);
        dualSub = Ui.Text(13, 400, C.Sub); dualSub.Width = Inner - 62; dualSub.TextWrapping = TextWrapping.Wrap; Ui.Tall(dualSub, 40);
        p.Add(dualSub, W - Pad - dualSub.Width, 98);
        // Windows, a line, Linux
        var row = new Canvas();
        row.Children.Add(Ui.At(Glyph.Windows(60), 0, 14));
        row.Children.Add(Ui.At(M.Box(DualLine, 4, 2, new SolidColorBrush(C.Track)), 76, 42));
        row.Children.Add(Ui.At(dualLine = M.Box(0, 4, 2, new SolidColorBrush(C.On)), 76, 42));
        row.Children.Add(Ui.At(Glyph.Tux(88), 220, 0));
        p.Add(row, Pad + 6, 158);
        dualAsk = Switch("db.ask", () => linuxToo, v => { if (Both) Link(v); else linuxToo = v; }, () => dual.Name);
        p.Add(dualAsk, Pad, 272);
        // a queued GPU mode is written as Windows restarts: not on the way to Linux
        dualRow = new Canvas { Width = Inner, Height = 60 };
        dualRow.Children.Add(M.Box(Inner, 60, 24, new SolidColorBrush(C.Tile)));
        var name = Ui.Text(13, 600, C.Text); var how = Ui.Text(11, 400, C.Sub); name.Width = how.Width = Inner - 64;
        dualRow.Children.Add(Ui.At(name, 44, 13)); dualRow.Children.Add(Ui.At(how, 44, 31));
        dualRow.Children.Add(Ui.At(new Ellipse { Width = 8, Height = 8, Fill = new SolidColorBrush(C.Amber) }, 20, 26));
        words.Add(() => { name.Text = Strings.Of("gpu"); how.Text = Strings.Of("db.gpu.no"); });
        p.Add(dualRow, Pad, 346);
        words.Add(DualWords);
        DualState();
        pages.Add(p);
    }
    bool Both => dual.Mine == "installed" && dual.Other == "installed";
    void DualState()
    {
        connected = Both && dual.Wants;
        linuxToo = dual.Wants;
        dualLine.Width = connected ? DualLine : 0;
        dualAsk.Visibility = dual.Again ? Visibility.Hidden : Visibility.Visible;             // also when connected: switching it off is how sharing stops
        dualRow.Visibility = dual.Waiting ? Visibility.Visible : Visibility.Hidden;
    }

    /// <summary>The page after this one needs Windows' approval first (what Linux left is on the EFI partition): only the arrow itself asks for it.</summary>
    bool Gated => dualPage != null && dual.Unknown && page + 1 < pages.Count && pages[page + 1] == dualPage;
    void AskFirst() => Approve(() => Go(page + 1));
    void Approve(Action then)
    {
        if (!next.IsEnabled) return;
        next.IsEnabled = false;
        double o0 = next.Opacity; A.Go("nextfade", 240, E.Out, t => next.Opacity = o0 + (0.35 - o0) * t);
        var th = new Thread(() =>
        {
            DualBoot found = null;
            try { found = job.DualApproved(); } catch (Trouble e) { Log.Line("dual boot: " + e.Message); }
            Dispatcher.BeginInvoke(new Action(() =>
            {
                if (found != null) dual = found;                             // declined: the page asks without knowing, and installing asks Windows again
                dual.Unknown = false;
                DualState();
                foreach (var w in words) w();
                next.IsEnabled = true;
                A.Go("nextfade", 240, E.Out, t => next.Opacity = 0.35 + 0.65 * t);
                Activate();
                then();
            }));
        }) { IsBackground = true, Name = "dual boot" };
        th.SetApartmentState(ApartmentState.STA);
        th.Start();
    }
    void DualWords()
    {
        // Tux takes the place of the name at the end of the line
        double w = connected ? Inner - 70 - 42 : Inner - 70;
        dualHead.Width = connected ? Inner - 42 : Inner;
        Ui.Fit(dualHead, Strings.Of(connected ? "db.on" : dual.Again ? "db.again" : "db"), 44, w);
        Canvas.SetTop(dualHead, (44 - dualHead.FontSize) * 0.6);
        dualMark.Opacity = connected ? 1 : 0;
        dualSub.Text = connected ? "" : string.Format(Strings.Of(dual.Again ? "db.again.d" : "db.sub"), dual.Name);
    }
    /// <summary>Finish dual boot setup: the line closes, and the arrow is back.</summary>
    void Connect()
    {
        Link(true);
        PlaceNext(false); PlaceDots();
    }
    void Link(bool on)
    {
        connected = linuxToo = on;
        double w0 = dualLine.Width, o0 = dualHead.Opacity, m0 = dualMark.Opacity;
        A.Go("dual", 700, E.InOut, t => dualLine.Width = w0 + ((on ? DualLine : 0) - w0) * t);
        A.Go("dualsaid", 220, E.InOut, t => { dualHead.Opacity = dualSub.Opacity = o0 * (1 - t); dualMark.Opacity = m0 * (1 - t); }, on ? 300 : 0, () =>
        {
            DualWords(); dualMark.Opacity = 0;
            A.Go("dualsaid", 260, E.InOut, t => { dualHead.Opacity = dualSub.Opacity = t; dualMark.Opacity = connected ? t : 0; });
        });
    }
}

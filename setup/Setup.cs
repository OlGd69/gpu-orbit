using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;
using System.Windows.Threading;
using Path = System.IO.Path;

namespace OrbitSetup;

static class Entry
{
    /// <summary>
    /// (nothing)             the setup
    /// --page dual           the dual boot page and its installing alone (the row in the widget's settings)
    /// --uninstall           removing it (Windows' list of apps and the widget's settings start this)
    /// --demo [fail] [auto]  every page, with nothing read or changed. fail: declined | download | widget | asus, once. auto: plays itself.
    ///                       again: dual boot, begun on Linux. both: set up on both. single: no Linux here
    /// --demo uninstall      the same for removing
    /// --unpack folder       what is inside, for the helper when it updates itself (Releases.cs)
    /// --admin ...           the copy Windows approved (see Admin)
    /// </summary>
    [STAThread]
    public static int Main(string[] a)
    {
        if (a.Length > 0 && a[0] == "--admin") return Admin.Work(a.Skip(1).ToArray());
        if (a.Length == 2 && a[0] == "--unpack")
        {
            foreach (var (from, to) in new[] { ("helper", "helper.exe"), ("widget.dll", "widget.dll"), ("widget.wh.cpp", "widget.wh.cpp"), ("version", "version") })
                File.WriteAllBytes(Path.Combine(a[1], to), Payload.Get(from));
            return 0;
        }
        bool demo = a.Contains("--demo"), remove = a.Contains("--uninstall") || demo && a.Contains("uninstall");
        if (remove && !demo && Moved()) return 0;
        using (var one = new Mutex(true, "Local\\gpu-orbit-setup" + (demo ? "-demo" : ""), out bool first))
        {
            if (!first) return 0;
            string fail = a.FirstOrDefault(x => x == "declined" || x == "download" || x == "widget" || x == "asus" || x == "again" || x == "both" || x == "single") ?? "";
            var w = new Setup(demo ? new DemoJob(fail) : (Job)new RealJob(), demo, remove, a.SkipWhile(x => x != "--page").Skip(1).FirstOrDefault() == "dual");
            if (a.Contains("auto")) w.PlayItself();
            new Application { ShutdownMode = ShutdownMode.OnMainWindowClose }.Run(w);
        }
        return 0;
    }

    /// <summary>The installed copy can't delete itself, so a copy in the temp folder does the removing.</summary>
    static bool Moved()
    {
        string me = Process.GetCurrentProcess().MainModule.FileName;
        if (!me.StartsWith(Places.Data + "\\", StringComparison.OrdinalIgnoreCase)) return false;
        string to = Path.Combine(Path.GetTempPath(), "OrbitSetup-" + Guid.NewGuid().ToString("N").Substring(0, 8) + ".exe");
        File.Copy(me, to);
        Process.Start(new ProcessStartInfo(to, "--uninstall") { UseShellExecute = false })?.Dispose();
        return true;
    }
}

/// <summary>What is on one page; its parts slide in one after the other.</summary>
class Page : Canvas
{
    public readonly List<TranslateTransform> Moves = new List<TranslateTransform>();
    public readonly List<FrameworkElement> Holders = new List<FrameworkElement>();
    public T Add<T>(T e, double x, double y) where T : UIElement
    {
        var h = new Canvas(); var t = new TranslateTransform();
        h.RenderTransform = t;
        h.Children.Add(e);
        Children.Add(Ui.At(h, x, y));
        Moves.Add(t); Holders.Add(h);
        return e;
    }
}

partial class Setup : Window
{
    const double W = 360, H = 600, Pad = 28, Inner = W - 2 * Pad;
    public static FontFamily Font = new FontFamily("Segoe UI");
    readonly Job job; readonly bool demo;
    readonly Canvas root = new Canvas { Width = W, Height = H, ClipToBounds = true };
    readonly Orbit orbit = new Orbit();
    readonly List<Page> pages = new List<Page>();
    Page demoPage, permPage, actPage;
    readonly List<Action> words = new List<Action>();                       // sets every text again in the chosen language
    readonly ScaleTransform zoom = new ScaleTransform(1, 1); readonly TranslateTransform shift = new TranslateTransform();
    int page = -1;
    bool leaving;

    /// <summary>--page dual, from the settings: that page and its installing. The other choices stay as they were made.</summary>
    readonly bool onlyDual;
    bool AtWelcome => page == 0 && !onlyDual;

    public Setup(Job job, bool demo, bool remove, bool toDual = false)
    {
        this.job = job; this.demo = demo;
        Title = "Orbit Setup"; Width = W; Height = H;
        WindowStyle = WindowStyle.None; AllowsTransparency = true; ResizeMode = ResizeMode.NoResize; Background = Brushes.Transparent;
        WindowStartupLocation = WindowStartupLocation.Manual;
        // where the widget's menu will be: by the tray, whichever edge the taskbar is on
        Place(SystemParameters.WorkArea, SystemParameters.PrimaryScreenWidth, SystemParameters.PrimaryScreenHeight);
        TextOptions.SetTextFormattingMode(this, TextFormattingMode.Ideal);
        TextOptions.SetTextRenderingMode(this, TextRenderingMode.Grayscale);
        TextOptions.SetTextHintingMode(this, TextHintingMode.Animated);        // letters on the move don't snap from pixel to pixel
        LoadFont();
        choices = job.Now();
        dual = remove ? new DualBoot() : job.Dual();

        var card = new Border { Width = W, Height = H, CornerRadius = new CornerRadius(34), Background = new SolidColorBrush(C.Card), BorderBrush = new SolidColorBrush(C.Rgb(0xffffff, 0.12)), BorderThickness = new Thickness(1) };
        card.MouseLeftButtonDown += (s, e) => { try { DragMove(); } catch (InvalidOperationException) { } };
        root.Children.Add(card);
        root.RenderTransform = new TransformGroup { Children = { zoom, shift } };
        root.RenderTransformOrigin = new Point(0.75, 1);
        onlyDual = toDual && dual.Linux;
        if (remove) BuildRemove(); else { if (!onlyDual) { BuildWelcome(); BuildDemo(); BuildPermissions(); } if (dual.Linux) BuildDual(); BuildInstall(); }
        foreach (var p in pages) { p.Visibility = Visibility.Hidden; root.Children.Add(p); }
        root.Children.Add(orbit);
        BuildFrame();
        Content = root;
        SetLanguage(Strings.Index(choices.Language) >= 0 ? Strings.Index(choices.Language) : Strings.Mine());
        PreviewKeyDown += OnKey;
        SourceInitialized += (s, e) => ((System.Windows.Interop.HwndSource)PresentationSource.FromVisual(this)).AddHook(Wheel);
        root.Opacity = 0;
        Loaded += (s, e) =>
        {
            Go(0);
            Come();
            // Windows' approval, for what Linux left: right away, as "Set up" was clicked
            if (onlyDual && dual.Unknown) A.After(dualPage, 700, () => Approve(() => { PlaceNext(false); PlaceDots(); }));
        };
    }

    void LoadFont()
    {
        string dir = Path.Combine(Path.GetTempPath(), "orbit-setup-font"), file = Path.Combine(dir, "GoogleSansFlex.ttf");
        try
        {
            byte[] b = Payload.Get("font");
            Directory.CreateDirectory(dir);
            if (!File.Exists(file) || new FileInfo(file).Length != b.Length)
            {
                string part = file + "." + Guid.NewGuid().ToString("N");       // two at once don't get in each other's way
                File.WriteAllBytes(part, b);
                try { if (File.Exists(file)) File.Delete(file); File.Move(part, file); } catch (IOException) { File.Delete(part); }
            }
            fontDir = new Uri(dir + "\\");
        }
        catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { }       // Segoe UI then
    }
    Uri fontDir;

    // ==================== the frame: close, back, dots, next ====================
    Pill close, back, next;
    TextBlock nextIcon, nextWord;
    readonly List<Rectangle> dots = new List<Rectangle>();
    void BuildFrame()
    {
        close = new Pill(32, 32, C.Rgb(0x2b2930, 0), C.Tile) { Content = Ui.Icon("\uE711", 11, C.Sub) };
        close.Click += (s, e) => Leave();
        root.Children.Add(Ui.At(close, 18, 18));
        words.Add(() => close.Says = Strings.Of("close"));
        if (demo) { var t = Ui.Text(11, 600, C.Amber, TextAlignment.Left); t.Text = "Demo"; root.Children.Add(Ui.At(t, 52, 26)); }

        back = new Pill(44, 44, C.Tile, C.TileOver) { Content = Ui.Icon("\uE76B", 13, C.Text), Visibility = Visibility.Hidden };
        back.Click += (s, e) => Back();
        root.Children.Add(Ui.At(back, Pad, H - 72));
        words.Add(() => back.Says = Strings.Of("back"));

        if (pages.Count > 1)
            for (int i = 0; i < pages.Count; i++)
            {
                var d = new Rectangle { Width = 6, Height = 6, RadiusX = 3, RadiusY = 3, Fill = new SolidColorBrush(C.Track), Opacity = 0 };
                dots.Add(d);
                root.Children.Add(Ui.At(d, 0, H - 53));
            }

        var g = new Grid();
        nextIcon = Ui.Icon("\uE72A", 20, C.OnInk);
        nextWord = Ui.Text(16, 600, C.OnInk, TextAlignment.Center);
        nextWord.VerticalAlignment = VerticalAlignment.Center;
        nextWord.HorizontalAlignment = HorizontalAlignment.Center;
        nextWord.Opacity = 0;
        g.Children.Add(nextIcon); g.Children.Add(nextWord);
        next = new Pill(60, 60, C.On, C.OnOver, 30) { Content = g, IsDefault = true };
        next.Click += (s, e) => Next();
        root.Children.Add(next);
        words.Add(NextWord);
    }

    /// <summary>The arrow; on the last page it becomes a button with a word on it.</summary>
    void PlaceNext(bool now)
    {
        bool word = Wordy;
        double w = Finishing ? 232 : word ? 176 : 60, x = W - Pad - w, y = AtWelcome && !word ? 272 : H - 80;
        double x0 = Canvas.GetLeft(next), y0 = Canvas.GetTop(next), w0 = next.Width, o0 = nextWord.Opacity;
        if (double.IsNaN(x0)) { x0 = x; y0 = y; w0 = w; }
        A.Go("next", now ? 1 : 620, E.Quint, t =>
        {
            Ui.At(next, x0 + (x - x0) * t, y0 + (y - y0) * t);
            next.Width = w0 + (w - w0) * t;
            nextWord.Opacity = o0 + ((word ? 1 : 0) - o0) * t;
            nextIcon.Opacity = 1 - nextWord.Opacity;
        });
        NextWord();
    }
    bool Wordy => page >= 0 && (pages[page].Tag as string == "act" || Finishing);
    void NextWord()
    {
        string s = !Wordy ? Strings.Of("next") : Strings.Of(Finishing ? "db.finish" : state == "done" ? "finish" : state == "failed" ? "again" : removing ? "remove.b" : "install");
        next.Says = s;
        if (page < 0 || Wordy) Ui.Fit(nextWord, s, 16, Finishing ? 200 : 150);      // elsewhere the old word is just fading out
    }

    void Go(int to)
    {
        int dir = to > page ? 1 : -1, from = page;
        page = to;
        if (from >= 0)
        {
            var o = pages[from];
            o.IsHitTestVisible = false;
            for (int i = 0; i < o.Moves.Count; i++)
            {
                var m = o.Moves[i]; var h = o.Holders[i]; double x0 = m.X, a0 = h.Opacity;
                A.Go(m, 200, E.In, t => { m.X = x0 - 36 * dir * t; h.Opacity = a0 * (1 - t); });
            }
            A.After(o, 220, () => o.Visibility = Visibility.Hidden);
            if (o == demoPage) StopDemo();
        }
        var p = pages[to];
        A.Stop(p);
        p.Visibility = Visibility.Visible; p.IsHitTestVisible = true;
        for (int i = 0; i < p.Moves.Count; i++)
        {
            var m = p.Moves[i]; var h = p.Holders[i];
            m.X = 56 * dir; h.Opacity = 0;
            A.Go(m, 560, E.Quint, t => { m.X = 56 * dir * (1 - t); h.Opacity = t; }, (from < 0 ? 240 : 130) + 45 * i);
        }
        back.Visibility = to > 0 && state == "" ? Visibility.Visible : Visibility.Hidden;
        PlaceDots();
        PlaceNext(from < 0);
        PlaceOrbit(from < 0);
        if (from >= 0) orbit.Turn();
        if (removing) return;
        if (AtWelcome) Idle();
        else if (p == demoPage) StartDemo();
        else { A.Stop("idle"); orbit.Profile(1, 700); orbit.Mode(1, C.Mode[1], 0, 700); }
        if (p == actPage) LookAgain();
    }
    void PlaceDots()
    {
        int to = page;
        for (int i = 0; i < dots.Count; i++)
        {
            var d = dots[i]; bool on = i == to;
            double x = W / 2 - (dots.Count * 14 + 10) / 2.0 + i * 14 + (i > to ? 10 : 0), w = on ? 16 : 6, w0 = d.Width, o0 = d.Opacity, x0 = Canvas.GetLeft(d);
            if (o0 == 0) x0 = x;
            if (Wordy) x -= 60;                                                 // the wide button needs the room
            ((SolidColorBrush)d.Fill).Color = on ? C.On : C.Track;
            A.Go(d, 420, E.Out, t => { d.Width = w0 + (w - w0) * t; Canvas.SetLeft(d, x0 + (x - x0) * t); d.Opacity = o0 + ((AtWelcome || Finishing ? 0 : 1) - o0) * t; });
        }
    }

    /// <summary>The one orbit goes from page to page: the O of the name, then the widget, then a small mark, then the progress.</summary>
    void PlaceOrbit(bool now)
    {
        double x, y, s;
        if (removing) { x = Pad - 8; y = 116; s = 116; }
        else if (AtWelcome) { s = Big * 0.735 * 38 / 28.8; x = nameX - 4.6 * s / 38; y = nameY + Big * 0.735 / 2 - s / 2; }
        else if (pages[page] == demoPage) (x, y, s) = spot;
        else if (pages[page] != actPage) { s = 58; x = Pad - 6; y = 62; }
        else { s = 116; x = Pad - 8; y = 116; }
        if (now) { orbit.Width = orbit.Height = s; Ui.At(orbit, x, y); return; }
        double x0 = Canvas.GetLeft(orbit), y0 = Canvas.GetTop(orbit), s0 = orbit.Width;
        A.Go("orbit", 760, E.InOut, t =>
        {
            double k = s0 + (s - s0) * t;
            orbit.Width = orbit.Height = k;
            Ui.At(orbit, x0 + (x - x0) * t, y0 + (y - y0) * t);
        });
    }

    void Next()
    {
        if (leaving || state == "busy") return;
        if (Finishing) { Connect(); return; }
        if (Gated) { AskFirst(); return; }
        if (pages[page].Tag as string != "act") { Go(page + 1); return; }
        if (state == "done") Leave(); else Act();
    }
    void Back() { if (page > 0 && state == "" && !leaving) Go(page - 1); }
    void OnKey(object s, KeyEventArgs e)
    {
        if (e.Key is Key.Left or Key.Right) { if (!open) Sideways(e.Key == Key.Right, false); e.Handled = true; }
        else if (e.Key == Key.Escape) { if (open) OpenLanguages(false); else Leave(); }
        else if (e.Key == Key.Back || e.Key == Key.BrowserBack) Back();
    }

    // ---- sideways: arrow keys, two fingers on the touchpad, a tilting wheel ----
    /// <summary>A page on or back. Not what needs a click on purpose: installing, or Windows' approval. There the page only gives way a little.
    /// Over a pill with arrows it is that pill's own, as in the menu. A swipe stops at the pill's last choice; a key goes on to the page, so
    /// a pointer left lying there doesn't hold it up.</summary>
    void Sideways(bool on, bool swipe)
    {
        if (leaving || state != "" || page < 0) return;
        if (page == 1 && (gpu.IsMouseOver ? gpu : profile.IsMouseOver ? profile : null) is BigPill over && (over.Sideways(on ? 1 : -1) || swipe)) return;
        if (on && page + 1 < pages.Count && !Gated && next.IsEnabled) Go(page + 1);
        else if (!on && page > 0 && next.IsEnabled) Go(page - 1);
        else
            foreach (var m in pages[page].Moves) { double x0 = m.X; A.Go(m, 340, E.Line, t => m.X = x0 * (1 - t) + (on ? -12 : 12) * Math.Sin(Math.PI * t)); }
    }
    double tilt; long tiltAt; bool tilted;
    /// <summary>WM_MOUSEHWHEEL. A wheel sends 120 per notch, a touchpad many small steps that go on after the fingers have left: one page per gesture.</summary>
    IntPtr Wheel(IntPtr h, int msg, IntPtr w, IntPtr l, ref bool handled)
    {
        if (msg != 0x020E) return IntPtr.Zero;
        handled = true;
        long now = Environment.TickCount;
        int by = (short)((w.ToInt64() >> 16) & 0xffff);
        if (now - tiltAt > 220 || Math.Sign(by) != Math.Sign(tilt) && !tilted) { tilt = 0; tilted = false; }
        tiltAt = now;
        tilt += by;
        if (!tilted && Math.Abs(tilt) >= 60) { tilted = true; if (!open) Sideways(tilt > 0, true); }
        return IntPtr.Zero;
    }

    double fromX, fromY = 1;                                                 // which way the taskbar is
    internal void Place(Rect work, double screenW, double screenH)
    {
        double left = work.Left, top = work.Top, right = screenW - work.Right, bottom = screenH - work.Bottom, most = Math.Max(Math.Max(left, right), Math.Max(top, bottom));
        bool onTop = most > 0 && top == most && bottom < most, onLeft = most > 0 && !onTop && left == most && bottom < most, onRight = most > 0 && !onTop && !onLeft && right == most && bottom < most;
        fromX = onLeft ? -1 : onRight ? 1 : 0; fromY = onTop ? -1 : onLeft || onRight ? 0 : 1;
        Left = onLeft ? work.Left + 12 : work.Right - W - 12;
        Top = onTop ? work.Top + 12 : Math.Max(work.Top, work.Bottom - H - 12);
    }

    /// <summary>Opens and closes like the menu it will become.</summary>
    void Come() => A.Go("window", 520, E.Quint, t => { root.Opacity = Math.Min(1, t * 1.4); zoom.ScaleX = zoom.ScaleY = 0.86 + 0.14 * t; shift.X = 40 * fromX * (1 - t); shift.Y = 40 * fromY * (1 - t); });
    void Leave()
    {
        if (leaving || state == "busy") return;                              // not in the middle of installing
        leaving = true;
        double small = state == "done" ? 0.12 : 0.88;                        // done: into the taskbar
        A.Go("window", state == "done" ? 460 : 240, E.In, t => { root.Opacity = 1 - t; zoom.ScaleX = zoom.ScaleY = 1 - (1 - small) * t; shift.X = 30 * fromX * t; shift.Y = 30 * fromY * t; }, 0, Close);
    }
    protected override void OnClosing(System.ComponentModel.CancelEventArgs e) { if (state == "busy") e.Cancel = true; base.OnClosing(e); }

    // ==================== 1. Welcome ====================
    const double Big = 104;
    double nameX, nameY = 118;
    TextBlock rest;
    bool open;
    Canvas languages;
    Pill language;
    const double LangRow = 40;                                               // five rows of languages, clear of the arrow above them
    void BuildWelcome()
    {
        var p = new Page();
        // which build this is
        var which = Ui.Text(14, 400, C.Sub); which.Width = Inner;
        p.Add(which, Pad, 234);
        words.Add(() => which.Text = Channel.Name + " " + Channel.Version);
        var hello = Ui.Text(30, 400, C.Sub); hello.Width = Inner;
        p.Add(hello, Pad, 66);
        words.Add(() => Ui.Fit(hello, Strings.Of("welcome"), 30, Inner));
        rest = Ui.Text(Big, 500, C.White); rest.Text = "rbit";
        p.Add(rest, 0, 0);
        words.Add(() =>
        {
            double w = Ui.Wide(rest, "rbit", Big), o = Big * 0.735;
            var holder = (FrameworkElement)rest.Parent;
            var line = new FormattedText("rbit", System.Globalization.CultureInfo.InvariantCulture, FlowDirection.LeftToRight, new Typeface(Font, FontStyles.Normal, FontWeights.Medium, FontStretches.Normal), Big, Brushes.White, 1);
            Ui.At(holder, W - Pad + 4 - w, nameY + Big * 0.72 - line.Baseline);            // the letters' feet on the O's
            nameX = W - Pad + 4 - w - o - 5;
        });

        language = new Pill(Inner, 56, C.Tile, C.TileOver);
        var name = Ui.Text(15, 600, C.Text); var what = Ui.Text(11, 400, C.Sub);
        var g = new Canvas { Width = Inner - 4, Height = 52 };
        name.Width = what.Width = Inner - 70;
        var turn = new RotateTransform();
        var chev = Ui.Icon("\uE70E", 12, C.Sub); chev.RenderTransform = turn; chev.RenderTransformOrigin = new Point(0.5, 0.5);
        g.Children.Add(Ui.At(what, 44, 8)); g.Children.Add(Ui.At(name, 44, 23)); g.Children.Add(Ui.At(chev, 20, 20));
        language.Content = g;
        language.Click += (s, e) => OpenLanguages(!open);
        turned = turn;
        p.Add(language, Pad, H - 84);

        languages = new Canvas { Width = Inner, Height = 5 * LangRow, Visibility = Visibility.Hidden };
        for (int i = 0; i < Strings.Names.Length; i++)
        {
            int n = i;
            var b = new Pill((Inner - 8) / 2, LangRow - 4, C.Tile, C.TileOver) { Opacity = 0, Says = Strings.Names[i] };
            var t = Ui.Text(13, 600, C.Text, TextAlignment.Right);
            t.Text = Strings.Names[i]; t.FontFamily = new FontFamily(fontDir, "./#Google Sans Flex, " + Strings.FallbackOf(i));
            t.VerticalAlignment = VerticalAlignment.Center; t.HorizontalAlignment = HorizontalAlignment.Right; t.Margin = new Thickness(0, 0, 18, 0);
            var box = new Grid { Width = (Inner - 8) / 2 - 4, Height = LangRow - 8 }; box.Children.Add(t);
            b.Content = box;
            b.Click += (s, e) => { SetLanguage(n); OpenLanguages(false); };
            languages.Children.Add(Ui.At(b, i % 2 * ((Inner - 8) / 2 + 8), i / 2 * LangRow));
            words.Add(() => { bool on = Strings.Lang == n; b.Colors(on ? C.On : C.Tile, on ? C.OnOver : C.TileOver); ((SolidColorBrush)t.Foreground).Color = on ? C.OnInk : C.Text; });
        }
        p.Add(languages, Pad, H - 84 - 5 * LangRow - 2);
        words.Add(() => { name.Text = Strings.Names[Strings.Lang]; what.Text = Strings.Lang == 0 ? Strings.Of("language") : Strings.Of("language") + " · Language"; language.Says = Strings.Of("language") + ", " + name.Text; });
        pages.Add(p);
    }
    RotateTransform turned;
    void OpenLanguages(bool on)
    {
        open = on;
        languages.Visibility = Visibility.Visible;
        double a0 = turned.Angle;
        A.Go("turn", 260, E.Out, t => turned.Angle = a0 + ((on ? 180 : 0) - a0) * t);
        for (int i = 0; i < languages.Children.Count; i++)
        {
            var b = languages.Children[i]; double o0 = b.Opacity, y = i / 2 * LangRow, y0 = Canvas.GetTop(b), to = on ? y : y + 14;
            if (on && o0 == 0) y0 = y + 18;
            A.Go(b, on ? 300 : 160, E.Out, t => { b.Opacity = o0 + ((on ? 1 : 0) - o0) * t; Canvas.SetTop(b, y0 + (to - y0) * t); }, on ? (4 - i / 2) * 35 : 0);
        }
        A.After("languages", 330, () => { if (!open) languages.Visibility = Visibility.Hidden; });
    }

    void SetLanguage(int n)
    {
        bool had = Strings.Lang != n && page >= 0;
        void Set()
        {
            Strings.Lang = n;
            if (fontDir != null) FontFamily = Font = new FontFamily(fontDir, "./#Google Sans Flex, " + Strings.FallbackOf(n));
            foreach (var w in words) w();
        }
        if (!had) { Set(); return; }
        var h = pages[page];
        A.Go("words", 130, E.In, t => h.Opacity = 1 - 0.8 * t, 0, () => { Set(); A.Go("words", 260, E.Out, t => h.Opacity = 0.2 + 0.8 * t); });
    }

    /// <summary>On the first page the O goes through the modes by itself.</summary>
    void Idle(int n = 1)
    {
        int[] profile = { 1, 2, 1, 0 }, mode = { 1, 2, 1, 0 };
        orbit.Profile(profile[n % 4]); orbit.Mode(mode[n % 4], C.Mode[mode[n % 4]], mode[n % 4] == 0 ? 1 : 0);
        A.After("idle", 2600, () => Idle(n + 1));
    }

    // ==================== 2. The tour: Tour.cs ====================

    // ==================== 3. Permissions ====================
    readonly Choices choices;
    readonly List<Pill> switches = new List<Pill>();
    TextBlock Paragraph(Page p, double y, double w, string key, double size, double tall)
    {
        var t = Ui.Text(size, 400, C.Sub); t.Width = w; t.TextWrapping = TextWrapping.Wrap; Ui.Tall(t, tall);
        p.Add(t, W - Pad - w, y);
        if (key != "") words.Add(() => t.Text = Strings.Of(key));
        return t;
    }
    void Heading(Page p, string key)
    {
        var t = Ui.Text(44, 500, C.White); t.Width = Inner;
        p.Add(t, Pad, 40);
        words.Add(() => Ui.Fit(t, Strings.Of(key), 44, Inner - 70));
    }
    /// <summary>A row with a switch on the left; get == null: no choice.</summary>
    Pill Switch(string key, Func<bool> get, Action<bool> set, Func<string> arg = null)
    {
        var b = new Pill(Inner, 66, C.Tile, get == null ? C.Tile : C.TileOver);
        var g = new Canvas { Width = Inner - 4, Height = 62 };
        var name = Ui.Text(14, 600, C.Text); var how = Ui.Text(11, 400, C.Sub);
        name.Width = how.Width = Inner - 100; Ui.Rolls(how);
        g.Children.Add(Ui.At(name, 74, 13)); g.Children.Add(Ui.At(how, 74, 33));
        Action show = null;
        if (get == null)
        {
            var n = Ui.Text(11, 600, C.On, TextAlignment.Left);
            g.Children.Add(Ui.At(n, 20, 24));
            words.Add(() => Ui.Fit(n, Strings.Of("needed"), 11, 48));
            b.Cursor = Cursors.Arrow; b.Focusable = false;
        }
        else
        {
            var track = new Rectangle { Width = 42, Height = 24, RadiusX = 12, RadiusY = 12, Fill = new SolidColorBrush(C.Track) };
            var knob = new Ellipse { Width = 16, Height = 16, Fill = new SolidColorBrush(C.Sub) };
            g.Children.Add(Ui.At(track, 18, 19)); g.Children.Add(Ui.At(knob, 22, 23));
            show = () =>
            {
                bool on = get(); double x0 = Canvas.GetLeft(knob), x = on ? 40 : 22; Color a0 = ((SolidColorBrush)track.Fill).Color, k0 = ((SolidColorBrush)knob.Fill).Color;
                A.Go(track, 200, E.Sine, t => { Canvas.SetLeft(knob, x0 + (x - x0) * t); ((SolidColorBrush)track.Fill).Color = C.Mix(a0, on ? C.On : C.Track, t); ((SolidColorBrush)knob.Fill).Color = C.Mix(k0, on ? C.OnInk : C.Sub, t); });
                b.Says = string.Format(Strings.Of(key), arg?.Invoke() ?? "") + ", " + Strings.Of(on ? "on" : "off");
            };
            b.Click += (s, e) => { if (state != "") return; set(!get()); show(); };
            switches.Add(b);
        }
        b.Content = g;
        words.Add(() => { Ui.Fit(name, string.Format(Strings.Of(key), arg?.Invoke() ?? ""), 14, Inner - 100); Ui.Fit(how, Strings.Of(key + ".d"), 11, Inner - 100); if (get == null) b.Says = name.Text + ", " + Strings.Of("needed"); show?.Invoke(); });
        return b;
    }
    void BuildPermissions()
    {
        var p = permPage = new Page();
        Heading(p, "perm");
        Paragraph(p, 98, Inner - 62, "perm.sub", 13, 58);
        double y = 162;
        foreach (var b in new[] {
            Switch("p.widget", null, null),
            Switch("p.silent", () => choices.Silent, v => choices.Silent = v),
            Switch("p.apps", () => choices.Apps, v => choices.Apps = v),
            Switch("p.queue", () => choices.Queue, v => choices.Queue = v) }) { p.Add(b, Pad, y); y += 73; }
        Paragraph(p, y + 6, Inner, "privacy", 12, H - 84 - y - 6);
        pages.Add(p);
    }

    // ==================== 4. Install, and removing ====================
    class Row { public string Key; public TextBlock Name, How; public Ellipse Light; public Part Part; public string State = ""; }
    readonly List<Row> rows = new List<Row>();
    TextBlock title, big, small, terms;
    string state = "", bigKey = "", smallKey = "", smallArg = "", now = "";
    bool removing, keepSettings = true;
    int landed;
    void Status(Page p)
    {
        big = Ui.Text(20, 600, C.Text); big.Width = 176;
        small = Ui.Text(13, 400, C.Sub); small.Width = 176; small.TextWrapping = TextWrapping.Wrap; Ui.Tall(small, 88);
        p.Add(big, W - Pad - 176, 128); p.Add(small, W - Pad - 176, 156);
        words.Add(ShowStatus);
        title = Ui.Text(44, 500, C.White); title.Width = Inner;
        p.Add(title, Pad, 40);
        words.Add(ShowTitle);
    }
    void ShowTitle() => Ui.Fit(title, Strings.Of(state == "done" ? removing ? "removed" : "done" : state == "failed" ? "notdone" : removing ? "remove" : "install"), 44, Inner);
    void ShowStatus()
    {
        string b = bigKey == "" ? "" : bigKey.StartsWith("=") ? bigKey.Substring(1) : Strings.Of(bigKey);
        Ui.Fit(big, b, 20, 176);
        string s = smallKey == "" ? "" : string.Format(Strings.Of(smallKey), smallArg);
        if (state != "done" && smallKey is "ready" or "working" or "remove.sub")                // the widget goes in or out of explorer
        {
            string flash = Strings.Of("flash");
            s += (flash[0] > 0x2E80 ? "" : " ") + flash;
        }
        small.Text = s;
        Canvas.SetTop((UIElement)small.Parent, b == "" ? 136 : 156);
    }
    void Status(string b, string s, string arg = "")
    {
        if (b == bigKey && s == smallKey && arg == smallArg) return;
        bigKey = b; smallKey = s; smallArg = arg;
        double o = small.Opacity;
        A.Go("status", 120, E.In, t => big.Opacity = small.Opacity = o * (1 - t), 0, () => { ShowStatus(); A.Go("status", 240, E.Out, t => big.Opacity = small.Opacity = t); });
    }

    void BuildInstall()
    {
        var p = actPage = new Page { Tag = "act" };
        Status(p);
        var tile = new Canvas { Width = Inner, Height = 208 };
        tile.Children.Add(new Rectangle { Width = Inner, Height = 208, RadiusX = 28, RadiusY = 28, Fill = new SolidColorBrush(C.Tile) });
        for (int i = 0; i < 4; i++)
        {
            var r = new Row { Name = Ui.Text(13, 600, C.Text), How = Ui.Text(11, 400, C.Sub), Light = new Ellipse { Width = 8, Height = 8, Fill = new SolidColorBrush(C.Track) } };
            r.Name.Width = r.How.Width = Inner - 64;
            tile.Children.Add(Ui.At(r.Name, 44, 15 + i * 48)); tile.Children.Add(Ui.At(r.How, 44, 32 + i * 48)); tile.Children.Add(Ui.At(r.Light, 20, 28 + i * 48));
            rows.Add(r);
        }
        p.Add(tile, Pad, 248);
        terms = Paragraph(p, 464, Inner, "", 11, 50);
        words.Add(ShowRows);
        pages.Add(p);
    }
    void LookAgain()
    {
        var parts = job.Look();
        for (int i = 0; i < rows.Count; i++) { rows[i].Part = parts[i]; rows[i].Key = parts[i].Key; rows[i].State = ""; }
        bigKey = ""; smallKey = !job.Asus ? "err.asus" : parts.Any(x => x.State == "get") ? "working" : "ready"; smallArg = "";
        ShowStatus(); ShowRows();
        next.Opacity = job.Asus ? 1 : 0.35;
    }
    void ShowRows()
    {
        if (rows.Count == 0 || rows[0].Part == null) return;
        foreach (var r in rows)
        {
            r.Name.Text = r.Part.Name;
            string s = r.State == "" ? r.Part.State : r.State;
            r.How.Text = Strings.Of(s) + (s == "here" && r.Part.Version != "" ? " · " + r.Part.Version : "");
            Light(r.Light, s == "here" || s == "ok" ? C.Profile[0] : s == "run" ? C.Amber : s == "fail" ? C.Fail : C.Track, s == "run");
        }
        string what = string.Join(", ", rows.Where(r => r.Part.State == "get").Select(r => r.Part.Name));
        terms.Text = what == "" || state != "" ? "" : string.Format(Strings.Of("terms"), what);
    }
    static void Light(Ellipse e, Color c, bool beat)
    {
        var b = (SolidColorBrush)e.Fill; var c0 = b.Color;
        A.Go((e, "c"), 260, E.Sine, t => b.Color = C.Mix(c0, c, t));
        if (!beat) { A.Stop((e, "beat")); e.Opacity = 1; return; }
        void Beat() => A.Go((e, "beat"), 900, E.Line, t => e.Opacity = 0.65 + 0.35 * Math.Cos(2 * Math.PI * t), 0, Beat);
        if (A.Still) return;
        Beat();
    }

    void BuildRemove()
    {
        removing = true;
        var p = new Page { Tag = "act" };
        Status(p);
        smallKey = "remove.sub";
        p.Add(Switch("keep", () => keepSettings, v => keepSettings = v), Pad, 262);
        pages.Add(p);
    }

    void Busy(double spin = 0) { A.Go((orbit, "spin"), 2600, E.Line, t => { orbit.Spin = 360 * t; orbit.InvalidateVisual(); }, 0, () => { if (state == "busy" && !A.Still) Busy(); }); }

    void Act()
    {
        if (!removing && !job.Asus) return;
        state = "busy";
        landed = 0; now = "";
        back.Visibility = Visibility.Hidden;
        foreach (var d in dots) d.Visibility = Visibility.Hidden;
        next.IsEnabled = false; next.Opacity = 1;
        A.Go("nextfade", 240, E.Out, t => next.Opacity = 1 - t);
        double c0 = close.Opacity; A.Go("closefade", 240, E.Out, t => close.Opacity = c0 * (1 - t));
        foreach (var r in rows) r.State = "wait";
        ShowTitle(); ShowRows();
        Status(removing ? "removing" : "=Orbit", removing ? "flash" : "working");
        orbit.Filled(0.15, C.Profile[1], 700, E.InOut);
        Busy();
        Tell tell = (k, s) => Dispatcher.BeginInvoke(new Action(() => Told(k, s)));
        var c = new Choices { Silent = choices.Silent, Apps = choices.Apps, Queue = choices.Queue, Dual = dual.Linux, LinuxToo = linuxToo, OnLinux = dual.Other, Language = Strings.Lang == Strings.Mine() ? "auto" : Strings.Codes[Strings.Lang] };
        bool keep = keepSettings;
        var th = new Thread(() =>
        {
            Trouble bad = null;
            try { if (removing) job.Remove(keep, tell); else job.Install(c, tell); }
            catch (Trouble e) { bad = e; }
            catch (Exception e) { Log.Line(e.ToString()); bad = new Trouble("err.admin"); }
            Dispatcher.BeginInvoke(new Action(() => Ended(bad)));
        }) { IsBackground = true, Name = "setup" };
        th.SetApartmentState(ApartmentState.STA);
        th.Start();
    }

    void Told(string key, string s)
    {
        if (state != "busy") return;
        if (key == "approve")
        {
            if (s == "run") Status("=Windows", "approve"); else Status(removing ? "removing" : "=Orbit", removing ? "flash" : "working");
            return;
        }
        var r = rows.FirstOrDefault(x => x.Key == key);
        if (r != null)
        {
            if (s == "ok" && r.State != "ok" && r.State != "here") landed++;
            r.State = s == "ok" && r.Part.State == "here" ? "here" : s;
            ShowRows();
            if (s == "run") { now = r.Part.Name; Status("=" + now, "run"); }
        }
        double n = Math.Max(1, rows.Count);
        if (s == "ok") orbit.Filled(3 * landed / n, C.Profile[1], 700, E.Out);
        else if (s == "run") orbit.Filled(3 * (landed + 0.85) / n, C.Profile[1], 14_000, E.Out);       // creeps while it can't know
    }

    void Ended(Trouble bad)
    {
        state = bad == null ? "done" : "failed";
        foreach (var r in rows) if (bad != null && (r.State == "wait" || r.State == "run")) r.State = "";
        ShowTitle(); ShowRows();
        if (bad == null)
        {
            if (!removing && linuxToo && dual.Other != "installed") Status("", "db.next", dual.Name); else Status("", removing ? "remove.sub" : "done.sub");
            orbit.Filled(removing ? 0 : 3, C.Profile[0], 900, E.InOut);
        }
        else { Status("", bad.Key, bad.Arg); orbit.Filled(Math.Max(1, orbit.Fill), C.Fail, 500, E.Out); }
        orbit.Turn();
        next.IsEnabled = true;
        NextWord();
        A.Go("nextfade", 320, E.Out, t => next.Opacity = t);
        A.Go("closefade", 320, E.Out, t => close.Opacity = t);
    }

    // ==================== plays itself ====================
    /// <summary>--demo auto: every page in turn, for showing it to someone.</summary>
    public void PlayItself()
    {
        void At(double ms, Action f) => A.After(new object(), ms, () => { if (!leaving) f(); });
        Loaded += (s, e) =>
        {
            if (removing) { At(2500, Next); return; }
            if (onlyDual) { At(2600, () => dualAsk.RaiseEvent(new RoutedEventArgs(Button.ClickEvent))); At(4800, Next); At(7200, Next); return; }
            At(2600, () => OpenLanguages(true)); At(4000, () => { SetLanguage(1); OpenLanguages(false); });
            At(6000, () => OpenLanguages(true)); At(7000, () => { SetLanguage(0); OpenLanguages(false); });
            At(8600, Next);                                                  // the tour, once through
            double t = 8600 + Lasts.Sum() - 300;
            At(t, Next);                                                     // Permissions
            At(t + 2200, () => switches[0].RaiseEvent(new RoutedEventArgs(Button.ClickEvent)));
            At(t + 3600, () => switches[1].RaiseEvent(new RoutedEventArgs(Button.ClickEvent)));
            t += 5600; At(t, Next);
            if (dual.Linux)
            {                                                                // Dual boot
                if (dual.Again) { At(t + 2600, Next); t += 5200; } else { At(t + 2200, () => dualAsk.RaiseEvent(new RoutedEventArgs(Button.ClickEvent))); t += 4400; }
                At(t, Next);
            }
            At(t + 2400, Next);                                              // Install
        };
    }
}

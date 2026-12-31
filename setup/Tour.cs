using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;

namespace OrbitSetup;

// The second page: the widget and its real menu (Menu.cs), played through. The page looks at one part of the menu at a time,
// going down it: GPU mode, power profile, the tiles, the battery. The last scene opens the whole menu from the widget.
// The parts can be clicked; the demo then waits, and goes on after a while.

partial class Setup
{
    class Item { public string Key; public FrameworkElement What; public int Row; public double Y; public readonly TranslateTransform Move = new TranslateTransform(); }
    static readonly double[] Lasts = { 9200, 8000, 7600, 9800, 9600 };
    const double K = 2.25, WidgetY = 168, Near = 0.95, Far = 0.68, FarK = 0.87;       // the widget and the menu, close up and as a whole
    const double CardW = 344, CardH = 480;                                   // kCardW; seven rows
    static readonly double[] Rows = { 12, 84, 156, 220, 284, 348, 412 };
    static readonly int[][] Shown = { new[] { 0 }, new[] { 1 }, new[] { 4, 5 }, new[] { 2, 3 }, new[] { 0, 1, 2, 3, 4, 5, 6 } };
    readonly List<Item> items = new List<Item>(); readonly Rectangle[] story = new Rectangle[5];
    readonly Canvas card = new Canvas { Width = CardW, Height = CardH };
    readonly Rectangle plate = new Rectangle { Width = CardW, Height = CardH, RadiusX = 28, RadiusY = 28, Fill = new SolidColorBrush(C.Card), Stroke = new SolidColorBrush(Color.FromArgb(0x30, 255, 255, 255)), StrokeThickness = 1, Opacity = 0 };
    readonly ScaleTransform cardSize = new ScaleTransform(Near, Near), cardOpen = new ScaleTransform(1, 1, CardW / 2, CardH); readonly TranslateTransform cardAt = new TranslateTransform(), cardRise = new TranslateTransform();
    readonly Label label = new Label(); readonly ScaleTransform labelSize = new ScaleTransform(K, K); readonly TranslateTransform labelAt = new TranslateTransform();
    readonly Canvas click = new Canvas { Background = Brushes.Transparent, Cursor = Cursors.Hand, Visibility = Visibility.Hidden };
    readonly Pointer pointer = new Pointer();
    readonly TextBlock lead = Ui.Text(19, 400, C.Sub), head = Ui.Text(45, 500, C.White), caption = Ui.Text(13, 400, C.Sub);
    BigPill gpu, profile; SmallTile kb, flash, opt, fn, gh; BarPill health, power, updates;
    int scene = -1, take, visit;                                             // take: a script from before a click is void. visit: so is anything from another scene
    string says = "c.eco";
    int running, power0 = 1; bool pending, gpuBusy, profileBusy, menuOpen;
    int limit = 100; bool slider, applying;

    void BuildDemo()
    {
        var p = new Page();
        lead.Width = head.Width = caption.Width = Inner;
        p.Add(lead, Pad, 56); p.Add(head, Pad, 78);

        gpu = new BigPill(d => { Touched(); AskGpu(gpuShown + d); });
        profile = new BigPill(d => { Touched(); AskProfile(power0 + d); });
        health = new BarPill(320, "\uEB52", C.Profile[2]); power = new BarPill(320, "\uEBA0", C.Profile[0]); updates = new BarPill(156, "\uE930", C.Profile[1]);
        kb = new SmallTile("t.kb", "\uE765", () => { Touched(); Toggle(kb); });
        flash = new SmallTile("t.flash", "\uE706", () => { Touched(); Toggle(flash); });
        opt = new SmallTile("t.opt", "bolt", () => { Touched(); AskOptimized(); });
        fn = new SmallTile("t.fn", "\uE785", () => { Touched(); AskFn(); });
        gh = new SmallTile("G-Helper", "\uE8A7", null);
        card.Children.Add(plate);
        void Put(string key, FrameworkElement e, int row, double x)
        {
            var it = new Item { Key = key, What = e, Row = row, Y = Rows[row] };
            var box = new Canvas { RenderTransform = it.Move, Opacity = 0 }; box.Children.Add(e);
            it.What = box; items.Add(it); card.Children.Add(Ui.At(box, 12 + x, it.Y));
        }
        Put("gpu", gpu, 0, 0); Put("prof", profile, 1, 0); Put("health", health, 2, 0); Put("power", power, 3, 0);
        Put("kb", kb, 4, 0); Put("flash", flash, 4, 164); Put("opt", opt, 5, 0); Put("fn", fn, 5, 164); Put("upd", updates, 6, 0); Put("gh", gh, 6, 164);
        card.RenderTransform = new TransformGroup { Children = { cardOpen, cardRise, cardSize, cardAt } };
        p.Add(card, 0, 0);

        label.RenderTransform = new TransformGroup { Children = { labelSize, labelAt } };
        p.Add(label, 0, 0);
        click.MouseLeftButtonDown += (s, e) => { e.Handled = true; Touched(); if (menuOpen) CloseMenu(); else OpenMenu(); };
        p.Add(click, 0, 0);
        caption.TextWrapping = TextWrapping.Wrap; caption.Height = 38;
        p.Add(caption, Pad, 448);
        // how far it is, and the way to any scene
        for (int i = 0; i < 5; i++)
        {
            int n = i;
            var hit = new Canvas { Width = 38, Height = 24, Background = Brushes.Transparent, Cursor = Cursors.Hand };
            hit.Children.Add(Ui.At(new Rectangle { Width = 34, Height = 4, RadiusX = 2, RadiusY = 2, Fill = new SolidColorBrush(C.Track) }, 0, 10));
            hit.Children.Add(Ui.At(story[i] = new Rectangle { Width = 0, Height = 4, RadiusX = 2, RadiusY = 2, Fill = new SolidColorBrush(C.On) }, 0, 10));
            hit.MouseLeftButtonDown += (s, e) => { e.Handled = true; Play(n); };
            p.Add(hit, W - Pad - 4 - (5 - i) * 38 + 4, 22);
        }
        p.Add(pointer, 0, 0);
        words.Add(() => { Headline(Math.Max(0, scene)); caption.Text = Strings.Of(says); label.Jump(C.ModeName(running), C.Mode[running]); Reset(); });
        pages.Add(demoPage = p);
    }

    // ---- what the menu shows (RefreshMenu, RefreshBattery) ----
    int gpuShown => pending ? 2 : target >= 0 ? target : running;
    int target = -1, wanted = -1;
    void ShowGpu(bool now = false)
    {
        int s = gpuShown;
        string sub = Strings.Of(target >= 0 ? "w.switching" : pending ? "restart" : "gpu");
        if (now) gpu.Set(C.ModeName(s), sub, s, C.Mode[s]); else gpu.Say(C.ModeName(s), sub, s, C.Mode[s]);
        gpu.Pulse(target >= 0);
        gpu.Ends(target < 0 && s > 0, target < 0 && s < 2);
    }
    void ShowProfile(bool now = false)
    {
        int s = wanted >= 0 ? wanted : power0;
        string sub = Strings.Of(wanted >= 0 ? "w.switching" : "profile");
        if (now) profile.Set(C.ProfileName(s), sub, s, C.Profile[s]); else profile.Say(C.ProfileName(s), sub, s, C.Profile[s]);
        profile.Ends(wanted < 0 && s > 0, wanted < 0 && s < 2);
    }
    static string OnOff(bool on) => Strings.Of(on ? "on" : "off");
    void ShowTiles(bool now = false)
    {
        kb.Set(kb.On, () => OnOff(kb.On), now); flash.Set(flash.On, () => OnOff(flash.On), now);
        opt.Set(opt.On, () => Strings.Of(opt.On ? "w.eco" : "off"), now);
        fn.Set(fn.On, () => fn.Busy ? Strings.Of(fn.On ? "w.toff" : "w.ton") : OnOff(fn.On), now);
        gh.Set(false, () => Strings.Of("w.open"), now);
    }
    static string F(string key, params object[] a) => string.Format(Strings.Of(key), a);
    const double Charge = 92;
    void ShowHealth(bool now = false)
    {
        if (slider || applying)
        {
            health.Fill(limit, now); health.Colour(C.On, true, "", limit, now);
            health.Say(now, Strings.Of("m.limit"), Strings.Pct(limit.ToString()), Strings.Of(applying ? "w.applying" : limit < 100 ? "w.release" : "w.drag") is var s && s.Contains("{0}") ? string.Format(s, 80, 100) : s);
        }
        else
        {
            health.Fill(96.8, now); health.Colour(C.Profile[2], false, "\uEB52", -1, now);
            health.Say(now, Strings.Of("m.health"), Strings.Pct("96.8"), F("w.limit", Strings.Pct(inForce.ToString())), Strings.Of("m.good"));
        }
        health.Pulse(applying);
    }
    int inForce = 100;
    void ShowPower(bool now = false)
    {
        bool full = inForce <= Charge;
        power.Say(now, Strings.Of("w.ac") + "  ·  " + Strings.Of("w.best"), Strings.Pct("92"), full ? "~14 W" : "+38 W", full ? Strings.Of("w.holding") : F("w.min", 12));
    }
    /// <summary>Everything as it is, without motion.</summary>
    void Reset()
    {
        ShowGpu(true); ShowProfile(true); ShowTiles(true); ShowHealth(true); ShowPower(true);
        power.Colour(C.Profile[0], false, "", (int)Charge, true); updates.Say(true, Strings.Of("w.uptodate"), F("w.checked", "9:41")); updates.Fill(0, true);
    }

    // ---- what a click does; the times are what they take on a laptop, shortened ----
    /// <summary>For what lands later: not when the demo has gone on to another scene, but also after a click.</summary>
    void Later(double ms, Action f) { int mine = visit; A.After(new object(), ms, () => { if (mine == visit && page == 1) f(); }); }
    void AskGpu(int to)
    {
        if (gpuBusy || to < 0 || to > 2) return;
        if (to == 2)
        {   // the MUX: at the next start
            pending = true; ShowGpu();
            label.Full(C.ModeName(2), C.Mode[2], 2, () => C.ModeName(running), C.Mode[running], () => label.Slot.Restart(true, C.Mode[2]));
            Caption("c.ultimate");
            return;
        }
        if (pending)
        {
            pending = false; ShowGpu(); label.Slot.Restart(false, C.Mode[2]);
            label.Full(Strings.Of("cancelled"), C.Amber, 1, () => C.ModeName(running), C.Mode[running]);
            Caption(running == 0 ? "c.eco" : "c.hybrid");
            return;
        }
        gpuBusy = true; target = to; ShowGpu();
        label.Wait(Strings.Of("switching")); orbit.Turn();
        Caption(to == 0 ? "c.eco" : "c.hybrid");
        Later(2300, () =>
        {
            running = to; target = -1; ShowGpu(); gpuBusy = false;
            orbit.Mode(to, C.Mode[to], to == 0 ? 1 : 0); label.Land(C.ModeName(to), C.Mode[to]);
        });
    }
    void AskProfile(int to)
    {
        if (profileBusy || to < 0 || to > 2) return;
        profileBusy = true; int from = power0; wanted = to; ShowProfile();
        profile.Stripes(C.Profile[from], C.Profile[to]); orbit.Await(from, to);
        Later(1500, () => { power0 = to; wanted = -1; profileBusy = false; ShowProfile(); profile.Landed(); orbit.Arrived(); orbit.Profile(to); });
    }
    void Toggle(SmallTile t) { t.Set(!t.On, () => OnOff(t.On)); }
    void AskFn()
    {
        fn.Pulse(true); ShowTiles();
        Later(1800, () =>
        {
            fn.Pulse(false); fn.Set(!fn.On, () => fn.Busy ? Strings.Of(fn.On ? "w.toff" : "w.ton") : OnOff(fn.On));
            if (fn.On) { label.Slot.Mark(2, 1); label.Full("Fn Lk", C.Mode[0], 1, () => C.ModeName(running), C.Mode[running]); }
        });
    }
    void AskOptimized()
    {
        bool on = !opt.On;
        opt.Set(on, () => Strings.Of(opt.On ? "w.eco" : "off"));
        label.Slot.Auto(on, C.Mode[running]);
        label.Full(Strings.Of(on ? "t.opt" : "w.manual"), C.Mode[running], 1, () => C.ModeName(running), C.Mode[running]);
    }
    void SetLimit(int v)
    {
        slider = false; applying = true; ShowHealth();
        label.Wait(Strings.Of("switching"));
        Later(2000, () =>
        {
            applying = false; inForce = v; ShowHealth(); ShowPower();
            if (v <= Charge) { power.Hold(); power.Hatch(v); }
            label.Slot.Mark(1, v); label.Full(Strings.Pct(v.ToString()), C.Profile[0], 2, () => C.ModeName(running), C.Mode[running]);
        });
    }

    // ---- opening and closing (OpenMenu, CloseMenu) ----
    /// <summary>Rows come in from the bottom one up, 45 ms apart; the bars fill as theirs does.</summary>
    void RowsIn(int[] rows, double wait)
    {
        for (int k = 0; k < rows.Length; k++)
        {
            double delay = wait + 40 + 45 * (rows.Length - 1 - k);
            foreach (var it in items.Where(i => i.Row == rows[k]))
            {
                var i = it; i.What.Opacity = 0; i.Move.Y = 10; i.What.IsHitTestVisible = true;
                A.Go((i, "o"), 220, E.InOut, t => i.What.Opacity = t, delay); A.Go((i, "y"), 260, E.InOut, t => i.Move.Y = 10 * (1 - t), delay);
            }
            if (rows[k] == 2) health.Open(96.8, delay, false);
            if (rows[k] == 3) { power.Open(Charge, delay, inForce > Charge); if (inForce <= Charge) power.Hatch(inForce, true); }
        }
    }
    void RowsOut(IEnumerable<int> rows, double ms = 150)
    {
        foreach (var it in items.Where(i => rows.Contains(i.Row))) { var i = it; double o0 = i.What.Opacity; i.What.IsHitTestVisible = false; A.Stop((i, "y")); A.Go((i, "o"), ms, E.InOut, t => i.What.Opacity = o0 * (1 - t)); }
    }
    void OpenMenu()
    {
        menuOpen = true;
        A.Go("menu", 180, E.InOut, t => card.Opacity = t);
        A.Go("menuat", 320, E.InOut, t => { cardRise.Y = 18 * (1 - t); cardOpen.ScaleX = cardOpen.ScaleY = 0.94 + 0.06 * t; });
        plate.Opacity = 1;
        RowsIn(Shown[4], 0);
    }
    void CloseMenu()
    {
        menuOpen = false;
        double o0 = card.Opacity;
        A.Go("menu", 150, E.InOut, t => card.Opacity = o0 * (1 - t));
        A.Go("menuat", 160, E.InOut, t => { cardRise.Y = 12 * t; cardOpen.ScaleX = cardOpen.ScaleY = 1 - 0.04 * t; });
        foreach (var i in items) i.What.IsHitTestVisible = false;
    }

    // ---- the demo ----
    void Headline(int n) { Ui.Fit(lead, Strings.Of("s" + n), 19, Inner); Ui.Fit(head, Strings.Of("s" + n + ".b"), 45, Inner); }
    void Caption(string key)
    {
        if (says == key) return;
        says = key;
        double o0 = caption.Opacity;
        A.Go("caption", 150, E.InOut, t => caption.Opacity = o0 * (1 - t), 0, () => { caption.Text = Strings.Of(says); A.Go("caption", 170, E.InOut, t => caption.Opacity = t); });
    }
    void At(double ms, Action f) { int mine = take; A.After(new object(), ms, () => { if (mine == take && page == 1 && !leaving) f(); }); }
    /// <summary>Moves the pointer onto something, clicks it a moment later, and lets it know as a mouse would.</summary>
    void Click(double ms, FrameworkElement e, double x, double y, Action<bool> over, Action f)
    {
        At(ms, () => pointer.To(e.TranslatePoint(new Point(x, y), demoPage)));
        At(ms + 640, () => over?.Invoke(true));
        At(ms + 900, f);
        At(ms + 1500, () => over?.Invoke(false));
    }
    void StartDemo() { A.Stop("idle"); scene = -1; Play(0); }
    void Touched()
    {
        if (page != 1) return;
        take++; pointer.Hide(); A.Stop("story");
        int n = scene; At(6000, () => Play((n + 1) % 5));                      // no more clicks: on with it
    }
    void StopDemo() { take++; visit++; pointer.Hide(); A.Stop("story"); gpu.Pulse(false); health.Pulse(false); fn.Pulse(false); }

    void Play(int n)
    {
        int from = scene;
        take++; visit++; scene = n;
        pointer.Hide();
        for (int i = 0; i < 5; i++) { double w0 = story[i].Width, to = i < n ? 34 : 0; int k = i; if (i != n) A.Go(story[k], 200, E.InOut, t => story[k].Width = w0 + (to - w0) * t); else { A.Stop(story[k]); story[k].Width = 0; } }
        void Over() { if (scene == n && page == 1) Play((n + 1) % 5); }
        if (A.Still) { story[n].Width = 34; A.After("story", Lasts[n], Over); }        // without motion it still turns the pages
        else A.Go("story", Lasts[n], E.Line, t => story[n].Width = 34 * t, 0, Over);
        // the words change as the widget's do: out upwards, in from below
        if (from < 0) Headline(n);
        else foreach (var (t0, big) in new[] { (lead, false), (head, true) })
        {
            var t = t0; var y = t.RenderTransform as TranslateTransform ?? new TranslateTransform(); t.RenderTransform = y; double o0 = t.Opacity, rise = big ? 10 : 6;
            A.Go(t, 220, E.InOut, k => { t.Opacity = o0 * (1 - k); y.Y = -rise * k; }, 0, () => { Headline(n); A.Go(t, 260, E.InOut, k => { t.Opacity = k; y.Y = rise * (1 - k); }); });
        }
        Begin(n, from);
        Look(n, from);
        if (n == 0) GpuScene(); else if (n == 1) PowerScene(); else if (n == 2) TileScene(); else if (n == 3) BatteryScene(); else MenuScene();
    }
    /// <summary>What was still on its way in the last scene is there now; the first one starts from Eco again.</summary>
    void Begin(int n, int from)
    {
        gpu.Pulse(false); fn.Pulse(false); fn.Busy = false; gpuBusy = profileBusy = slider = applying = false; target = wanted = -1; pending = false;
        orbit.Arrived(); label.Slot.Restart(false, C.Mode[2]);
        int mode = n == 0 ? 0 : Math.Max(1, running);
        if (n == 0) { limit = inForce = 100; fn.On = false; kb.On = true; flash.On = opt.On = false; label.Slot.Auto(false, C.Mode[1]); power0 = 1; orbit.Profile(1); }
        if (n == 3) { limit = inForce = 100; }
        running = mode;
        orbit.Mode(mode, C.Mode[mode], mode == 0 ? 1 : 0); label.Turn(C.ModeName(mode), C.Mode[mode]);
        void Now() { ShowGpu(true); ShowProfile(true); ShowTiles(true); ShowHealth(true); ShowPower(true); }
        if (from < 0) { Now(); label.Jump(C.ModeName(mode), C.Mode[mode]); label.Slot.Clear(); } else A.After("set", 155, Now);       // once the old rows are gone
    }
    /// <summary>Goes along the menu to a scene's rows.</summary>
    void Look(int n, int from)
    {
        bool whole = n == 4;
        A.Stop("menu"); A.Stop("menuat");
        double k0 = cardSize.ScaleX, x0 = cardAt.X, y0 = cardAt.Y, k = whole ? Far : Near, top = n < 2 ? 326 : 298;
        double x = whole ? (W - CardW * Far) / 2 : Pad - 12 * Near, y = whole ? 144 : top - Rows[Shown[n].Min()] * Near;
        if (from == 4 || whole || from < 0)
        {   // between the close-ups and the whole menu it closes first
            double o0 = card.Opacity; bool open = menuOpen; menuOpen = false;
            RowsOut(Enumerable.Range(0, 7));
            if (open) CloseMenu();
            A.After("card", from < 0 ? 1 : 165, () =>
            {
                cardSize.ScaleX = cardSize.ScaleY = k; cardAt.X = x; cardAt.Y = y; plate.Opacity = 0; cardRise.Y = 0; cardOpen.ScaleX = cardOpen.ScaleY = 1;
                card.Opacity = whole ? 0 : 1; card.IsHitTestVisible = true;
                if (!whole) RowsIn(Shown[n], from < 0 ? 260 : 420);
            });
        }
        else
        {
            A.Stop("card"); card.Opacity = 1;
            RowsOut(Enumerable.Range(0, 7).Except(Shown[n]));
            A.Go("card", 620, E.InOut, t => { cardAt.X = x0 + (x - x0) * t; cardAt.Y = y0 + (y - y0) * t; });
            RowsIn(Shown[n], 240);
        }
        click.Visibility = whole ? Visibility.Visible : Visibility.Hidden;
        PlaceWidget(from < 0);
    }
    /// <summary>The widget: large above the parts, and its own size where the menu opens over it.</summary>
    void PlaceWidget(bool now)
    {
        bool whole = scene == 4;
        double k = whole ? FarK : K, x = whole ? (W - 135 * FarK) / 2 : Pad - 1, y = whole ? 480 : WidgetY;
        click.Width = 135 * k; click.Height = 38 * k; Canvas.SetLeft(click, x); Canvas.SetTop(click, y);
        spot = (x, y, 38 * k);
        PlaceOrbit(false);
        if (now) { labelSize.ScaleX = labelSize.ScaleY = k; labelAt.X = x; labelAt.Y = y; return; }
        double k0 = labelSize.ScaleX, x0 = labelAt.X, y0 = labelAt.Y;
        A.Go("label", 760, E.InOut, t => { labelSize.ScaleX = labelSize.ScaleY = k0 + (k - k0) * t; labelAt.X = x0 + (x - x0) * t; labelAt.Y = y0 + (y - y0) * t; });
    }
    (double x, double y, double s) spot = (Pad - 1, WidgetY, 38 * K);

    void GpuScene()
    {
        Caption("c.eco");
        Click(900, gpu.Arrows[1], 20, 22, on => gpu.Over(1, on), () => AskGpu(1));
        Click(5200, gpu.Arrows[1], 20, 22, on => gpu.Over(1, on), () => AskGpu(2));
        At(7000, pointer.Hide);
    }
    void PowerScene()
    {
        Caption("c.profile");
        Click(900, profile.Arrows[1], 20, 22, on => profile.Over(1, on), () => AskProfile(2));
        Click(4300, profile.Arrows[0], 20, 22, on => profile.Over(0, on), () => AskProfile(1));
        At(6100, pointer.Hide);
    }
    void TileScene()
    {
        Caption("c.settings");
        Click(900, fn, 70, 34, fn.Over, () => { AskFn(); Caption("c.fn"); });
        Click(5300, flash, 70, 34, flash.Over, () => Toggle(flash));
        At(6700, pointer.Hide);
    }
    void BatteryScene()
    {
        Caption("c.health");
        Click(1700, health, 130, 38, null, () => { slider = true; limit = 100; ShowHealth(); Caption("c.limit"); });
        // the handle at 100 % is taken to 80: it goes over at the halfway point, as in the menu
        At(3300, () => pointer.To(health.TranslatePoint(new Point(300, 34), demoPage), 500));
        At(3950, () => pointer.To(health.TranslatePoint(new Point(256, 34), demoPage), 700));
        At(4300, () => { if (slider) { limit = 80; ShowHealth(); } });
        At(5000, () => { if (slider) SetLimit(80); });
        At(5500, pointer.Hide);
    }
    void MenuScene()
    {
        Caption("");                                                         // the menu needs the room
        Click(700, click, 60, 20, null, () => { if (!menuOpen) OpenMenu(); });
        Click(3300, profile.Arrows[1], 20, 22, on => profile.Over(1, on), () => AskProfile(2));
        Click(5400, kb, 70, 34, kb.Over, () => Toggle(kb));
        Click(7000, click, 60, 20, null, () => { if (menuOpen) CloseMenu(); });
        At(8300, pointer.Hide);
    }
}

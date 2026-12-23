using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Linq;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;

namespace OrbitSetup;

/// <summary>The widget's colours (windhawk\gpu-orbit.wh.cpp).</summary>
static class C
{
    public static Color Rgb(int v, double a = 1) => Color.FromArgb((byte)Math.Round(a * 255), (byte)(v >> 16), (byte)(v >> 8), (byte)v);
    public static readonly Color Card = Rgb(0x1c1b1f), Tile = Rgb(0x2b2930), TileOver = Rgb(0x37343d), On = Rgb(0xd0bcff), OnOver = Rgb(0xdccdff), OnInk = Rgb(0x381e72),
        Text = Rgb(0xe6e1e5), Sub = Rgb(0xcac4d0), Ink = Rgb(0x1b1b1f), Track = Rgb(0x49454f), Amber = Rgb(0xd18a2c), Fail = Rgb(0xff453a), White = Rgb(0xffffff);
    public static string ModeName(int m) => Strings.Of("mode" + m);
    public static string ProfileName(int p) => Strings.Of("profile" + p);
    public static readonly Color[] Mode = { Rgb(0xf2f4f7), Rgb(0xf5d361), Rgb(0xc9b3ff) }, Profile = { Rgb(0xb5dc5a), Rgb(0x5fdcec), Rgb(0xff5c60) };
    /// <summary>Mixed in perceptual space, like the keyboard fades.</summary>
    public static Color Mix(Color a, Color b, double t)
    {
        double F(byte x, byte y) => Math.Pow(Math.Pow(x / 255.0, 2.2) * (1 - t) + Math.Pow(y / 255.0, 2.2) * t, 1 / 2.2) * 255;
        return Color.FromArgb((byte)(a.A + (b.A - a.A) * t), (byte)F(a.R, b.R), (byte)F(a.G, b.G), (byte)F(a.B, b.B));
    }
}

static class E
{
    public static double Sine(double t) => 0.5 - 0.5 * Math.Cos(Math.PI * t);
    public static double Out(double t) => 1 - Math.Pow(1 - t, 3);
    public static double In(double t) => t * t * t;
    public static double InOut(double t) => t < 0.5 ? 4 * t * t * t : 1 - Math.Pow(-2 * t + 2, 3) / 2;
    public static double Quint(double t) => 1 - Math.Pow(1 - t, 5);
    public static double Line(double t) => t;
}

/// <summary>All motion runs on one clock; a new animation with the same key takes over from the old one.</summary>
static class A
{
    class Run { public object Key; public double Delay, Ms, Start; public Func<double, double> Ease; public Action<double> F; public Action Done; }
    static readonly List<Run> runs = new List<Run>();
    static double next = double.NaN; static TimeSpan last;                   // next: when what a Done starts begins
    static bool hooked;
    /// <summary>Windows' "Animation effects" is off: everything goes to its end at once. (Waits stay.)</summary>
    public static bool Still = !SystemParameters.ClientAreaAnimation;

    public static void Go(object key, double ms, Func<double, double> ease, Action<double> f, double delay = 0, Action done = null)
    {
        Stop(key);
        if (Still && f != null) ms = 1;
        runs.Add(new Run { Key = key, Ms = Math.Max(ms, 1), Delay = delay, Ease = ease, F = f, Done = done, Start = next });
        if (!hooked) { hooked = true; CompositionTarget.Rendering += Frame; }
    }
    /// <summary>Calls done after a while.</summary>
    public static void After(object key, double ms, Action done) => Go(key, ms, E.Line, null, 0, done);
    public static void Stop(object key) => runs.RemoveAll(r => r.Key.Equals(key));

    /// <summary>Timed by when the frame is shown, and one after the other without a gap: that is what keeps it even.</summary>
    static void Frame(object s, EventArgs e)
    {
        var at = ((RenderingEventArgs)e).RenderingTime;
        if (at == last) return;                                            // WPF asks more than once for some frames
        last = at; double now = at.TotalMilliseconds;
        foreach (var r in runs.ToArray())
        {
            if (!runs.Contains(r)) continue;                               // stopped by one before it
            if (double.IsNaN(r.Start)) r.Start = now;
            double t = (now - r.Start - r.Delay) / r.Ms;
            if (t < 0) continue;
            r.F?.Invoke(t >= 1 ? r.Ease(1) : r.Ease(t));
            if (t >= 1) { runs.Remove(r); double end = r.Start + r.Delay + r.Ms; next = now - end < 50 ? end : now; r.Done?.Invoke(); next = double.NaN; }
        }
        if (runs.Count == 0) { CompositionTarget.Rendering -= Frame; hooked = false; }
    }
}

/// <summary>The widget's orbit, in its own 38 x 38 units (main.qml): three arcs, a core, and it can spin.</summary>
class Orbit : FrameworkElement
{
    public double Fill = 2, Spin, Core = 1;                                // Fill: lit arcs, 0..3. Core: mode, 0..2
    public Color Ring = C.Profile[1], Dot = C.Mode[1];
    public double Hollow, Track = 0.09;
    double wait, breath; int waitFrom, waitTo;                             // a requested profile on its way (ringWait in the widget)
    public Orbit() { IsHitTestVisible = false; }

    protected override void OnRender(DrawingContext d)
    {
        double k = ActualWidth / 38;
        if (k <= 0) return;
        d.PushTransform(new ScaleTransform(k, k));
        d.PushTransform(new RotateTransform(Spin, 19, 19));
        const double cap = 2.8 / 13 * 180 / Math.PI;                       // the round ends, as an angle
        Color ring = M.Lerp(Ring, C.Profile[waitTo], 0.45 * breath * wait);
        for (int i = 0; i < 3; i++)
        {
            double from = -84 + 120 * i, seen = Math.Max(0, Math.Min(1, Fill - i)) * (108 + cap), a = Math.Min(1, seen / cap);
            Arc(d, from, 108, C.Rgb(0xffffff, Track));
            if (wait > 0 && i > waitFrom && i <= waitTo) { var g = C.Profile[waitTo]; Arc(d, from, 108, Color.FromArgb((byte)(255 * wait * (0.18 + 0.5 * breath)), g.R, g.G, g.B)); }
            if (seen < 0.01) continue;
            if (wait > 0 && i <= waitFrom && i > waitTo) a *= 1 - 0.65 * breath * wait;
            var c = Color.FromArgb((byte)(255 * a), ring.R, ring.G, ring.B);
            // shorter than its own round ends, the segment shrinks to nothing instead of stopping at a dot
            if (seen >= cap) Arc(d, from, Math.Max(0.1, seen - cap), c); else Arc(d, from - cap / 2 + seen / 2 - 0.05, 0.1, c, seen * Math.PI / 180 * 13);
        }
        d.Pop();
        double r = 4.8 + 2.1 * Core;
        d.DrawEllipse(Fresh(Color.FromArgb((byte)(255 * (1 - 0.85 * Hollow)), Dot.R, Dot.G, Dot.B)), new Pen(Fresh(Dot), 1.5), new Point(19, 19), r, r);
        d.Pop();
    }
    static Brush Fresh(Color c) { var b = new SolidColorBrush(c); b.Freeze(); return b; }
    static void Arc(DrawingContext d, double from, double sweep, Color c, double thick = 2.8)
    {
        Point At(double a) => new Point(19 + 13 * Math.Cos(a * Math.PI / 180), 19 + 13 * Math.Sin(a * Math.PI / 180));
        var g = new StreamGeometry();
        using (var x = g.Open()) { x.BeginFigure(At(from), false, false); x.ArcTo(At(from + sweep), new Size(13, 13), 0, sweep > 180, SweepDirection.Clockwise, true, false); }
        g.Freeze();
        d.DrawGeometry(null, new Pen(Fresh(c), thick) { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round }, g);
    }

    // ---- moves, as the widget makes them ----
    public void Profile(int p, double ms = 1300)
    {
        double f0 = Fill; Color c0 = Ring;
        A.Go((this, "ring"), ms, E.Sine, t => { Fill = f0 + (p + 1 - f0) * t; Ring = C.Mix(c0, C.Profile[p], t); InvalidateVisual(); });
    }
    /// <summary>The ring breathes towards a profile that was asked for, 1.12 s a breath; Arrived ends it.</summary>
    public void Await(int from, int to)
    {
        waitFrom = from; waitTo = to;
        void Breathe() => A.Go((this, "breath"), 1120, E.Line, t => { breath = 0.5 - 0.5 * Math.Cos(2 * Math.PI * t); InvalidateVisual(); }, 0, () => { if (wait > 0.001 && !A.Still) Breathe(); });
        double w0 = wait; A.Go((this, "wait"), 300, E.Sine, t => wait = w0 + (1 - w0) * t); Breathe();
    }
    public void Arrived() { double w0 = wait; A.Go((this, "wait"), 300, E.Sine, t => { wait = w0 * (1 - t); InvalidateVisual(); }); }
    public void Mode(double m, Color to, double hollow, double ms = 1200)
    {
        double m0 = Core, h0 = Hollow; Color c0 = Dot;
        A.Go((this, "core"), ms, E.InOut, t => { Core = m0 + (m - m0) * t; Hollow = h0 + (hollow - h0) * t; Dot = C.Mix(c0, to, t); InvalidateVisual(); });
    }
    public void Turn() { A.Go((this, "spin"), 1600, E.InOut, t => { Spin = 360 * t; InvalidateVisual(); }); }
    public void Filled(double to, Color c, double ms, Func<double, double> ease)
    {
        double f0 = Fill; Color c0 = Ring;
        A.Go((this, "ring"), ms, ease, t => { Fill = f0 + (to - f0) * t; Ring = C.Mix(c0, c, t); InvalidateVisual(); });
    }
}

/// <summary>A real button (keyboard, focus, screen readers) that looks like the menu's pills.</summary>
class Pill : Button
{
    public readonly SolidColorBrush Back;
    Color rest, over;
    readonly ScaleTransform press = new ScaleTransform(1, 1);
    public Pill(double w, double h, Color rest, Color over, double radius = -1)
    {
        Width = w; Height = h; this.rest = rest; this.over = over;
        Background = Back = new SolidColorBrush(rest);
        Cursor = Cursors.Hand;
        RenderTransform = press; RenderTransformOrigin = new Point(0.5, 0.5);
        var b = new FrameworkElementFactory(typeof(Border), "b");
        b.SetBinding(Border.BackgroundProperty, new Binding("Background") { RelativeSource = RelativeSource.TemplatedParent });
        b.SetValue(Border.CornerRadiusProperty, new CornerRadius(radius < 0 ? h / 2 : radius));
        b.SetValue(Border.BorderThicknessProperty, new Thickness(2));
        b.SetValue(Border.BorderBrushProperty, Brushes.Transparent);
        b.AppendChild(new FrameworkElementFactory(typeof(ContentPresenter)));
        var tpl = new ControlTemplate(typeof(Button)) { VisualTree = b };
        FocusVisualStyle = null;
        var focus = new Trigger { Property = IsKeyboardFocusedProperty, Value = true };
        focus.Setters.Add(new Setter(Border.BorderBrushProperty, new SolidColorBrush(C.White), "b"));
        tpl.Triggers.Add(focus);
        Template = tpl;
        MouseEnter += (s, e) => Paint(over, 140);
        MouseLeave += (s, e) => { Paint(this.rest, 180); Scale(1); };
        PreviewMouseLeftButtonDown += (s, e) => Scale(0.965);
        PreviewMouseLeftButtonUp += (s, e) => Scale(1);
        // the frame is for people using the keyboard, not after each click
        PreviewMouseLeftButtonUp += (s, e) => Dispatcher.BeginInvoke(new Action(() => { if (IsKeyboardFocused) Keyboard.ClearFocus(); }));
    }
    void Scale(double to) { double s0 = press.ScaleX; A.Go((this, "press"), 120, E.Out, t => press.ScaleX = press.ScaleY = s0 + (to - s0) * t); }
    void Paint(Color to, double ms) { var c0 = Back.Color; A.Go((this, "back"), ms, E.Sine, t => Back.Color = C.Mix(c0, to, t)); }
    public void Colors(Color rest, Color over, double ms = 300) { this.rest = rest; this.over = over; Paint(IsMouseOver ? over : rest, ms); }
    public string Says { set { AutomationProperties.SetName(this, value); } }
}

static class Ui
{
    public static readonly FontFamily Icons = new FontFamily("Segoe Fluent Icons, Segoe MDL2 Assets");
    /// <summary>A text that is never cut or runs into something: it gets smaller to its Width on one line (or what Fit says), to Tall
    /// when it wraps. Small print (Rolls) only a little: a longer one scrolls. So no language needs a look of its own.</summary>
    public static TextBlock Text(double size, int weight, Color c, TextAlignment a = TextAlignment.Right)
    {
        var t = new TextBlock
        {
            FontSize = size, FontWeight = FontWeight.FromOpenTypeWeight(weight), Foreground = new SolidColorBrush(c), TextAlignment = a, IsHitTestVisible = false,
            TextWrapping = TextWrapping.NoWrap, Tag = new Room { Size = size }
        };
        foreach (var p in new[] { TextBlock.TextProperty, FrameworkElement.WidthProperty })
            DependencyPropertyDescriptor.FromProperty(p, typeof(TextBlock)).AddValueChanged(t, (s, e) => Room.Give(t));
        return t;
    }
    class Room
    {
        public double Size, Width = double.NaN, Tall = double.PositiveInfinity;
        public static void Give(TextBlock t)
        {
            var r = (Room)t.Tag;
            double w = double.IsNaN(r.Width) ? t.Width : r.Width, size = r.Size;
            if (double.IsNaN(w) || t.Text == "") return;
            double wide = t.TextWrapping == TextWrapping.NoWrap ? Wide(t, t.Text, size) : 0;
            bool roll = r.Rolls && wide * 0.88 > w;
            if (wide > w && !roll) size = Math.Max(size * 0.5, size * w / wide - 0.05);
            while (wide == 0 && size > r.Size * 0.6 && High(t, size, w) > r.Tall) size -= 0.5;
            if (Math.Abs(t.FontSize - size) > 0.01) t.FontSize = size;
            if (roll || r.Move != null) Roll(t, r, roll ? wide - w + 2 : 0, w);
        }
        public bool Rolls; TextAlignment rest; public TranslateTransform Move;
        /// <summary>As in the menu: 1.4 s at each end, 28 px a second between them, soft where it is cut off.</summary>
        static void Roll(TextBlock t, Room r, double over, double w)
        {
            A.Stop((t, "roll"));
            if (r.Move == null) { r.rest = t.TextAlignment; r.Move = new TranslateTransform(); }
            if (over <= 0) { t.TextAlignment = r.rest; t.TextEffects = null; t.OpacityMask = null; t.ClipToBounds = false; r.Move = null; return; }
            t.TextAlignment = TextAlignment.Left; t.ClipToBounds = true; r.Move.X = 0;
            t.TextEffects = new TextEffectCollection { new TextEffect(r.Move, null, null, 0, int.MaxValue) };
            GradientStop l = new GradientStop(Colors.Black, 0), e = new GradientStop(Colors.Transparent, 1);
            t.OpacityMask = new LinearGradientBrush(new GradientStopCollection { l, new GradientStop(Colors.Black, 14 / w), new GradientStop(Colors.Black, 1 - 14 / w), e }, new Point(0, 0), new Point(w, 0)) { MappingMode = BrushMappingMode.Absolute };
            if (A.Still) return;
            double travel = Math.Max(800, over / 28 * 1000), all = 2 * 1400 + 2 * travel;
            void Go() => A.Go((t, "roll"), all, E.Line, x =>
            {
                double at = x * all, k = at < 1400 ? 0 : at < 1400 + travel ? E.Sine((at - 1400) / travel) : at < 2800 + travel ? 1 : 1 - E.Sine((at - 2800 - travel) / travel);
                r.Move.X = -over * k;
                l.Color = Color.FromArgb((byte)(255 * (1 - k)), 0, 0, 0); e.Color = Color.FromArgb((byte)(255 * k), 0, 0, 0);
            }, 0, Go);
            Go();
        }
    }
    /// <summary>Read once, no number or state: when much too long it scrolls.</summary>
    public static void Rolls(TextBlock t) => ((Room)t.Tag).Rolls = true;
    /// <summary>A text over several lines may be this high.</summary>
    public static void Tall(TextBlock t, double high) => ((Room)t.Tag).Tall = high;
    static double High(TextBlock t, double size, double width) => new FormattedText(t.Text, CultureInfo(), FlowDirection.LeftToRight, new Typeface(Family(t), t.FontStyle, t.FontWeight, t.FontStretch), size, Brushes.White, 1) { MaxTextWidth = width }.Height;
    public static TextBlock Icon(string glyph, double size, Color c) => new TextBlock
    {
        Text = glyph, FontFamily = Icons, FontSize = size, Foreground = new SolidColorBrush(c), HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center, IsHitTestVisible = false
    };
    public static T At<T>(T e, double x, double y) where T : UIElement { Canvas.SetLeft(e, x); Canvas.SetTop(e, y); return e; }
    public static double Wide(TextBlock t, string s, double size)
    {
        var f = new FormattedText(s, CultureInfo(), FlowDirection.LeftToRight, new Typeface(Family(t), t.FontStyle, t.FontWeight, t.FontStretch), size, Brushes.White, 1);
        return f.WidthIncludingTrailingWhitespace;
    }
    static System.Globalization.CultureInfo CultureInfo() => System.Globalization.CultureInfo.InvariantCulture;
    static FontFamily Family(TextBlock t) => t.ReadLocalValue(TextBlock.FontFamilyProperty) is FontFamily f ? f : Setup.Font;
    /// <summary>One line in less room than its Width, or another size.</summary>
    public static void Fit(TextBlock t, string s, double size, double width)
    {
        var r = (Room)t.Tag; r.Size = size; r.Width = width;
        t.Text = s;
        Room.Give(t);
    }
}

using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;

namespace OrbitSetup;

// The widget and its menu for the demo, in their own sizes, colours, timings and easings: each part names what it copies
// from windhawk\gpu-orbit.wh.cpp. Change them there first, then here.

/// <summary>DA() in the widget: everything in the menu moves with a cubic ease in and out.</summary>
static class M
{
    public const double Beat = 560;                                          // MakePulse
    /// <summary>XAML's ColorAnimation: plain sRGB (AnimateColor, 350 ms).</summary>
    public static Color Lerp(Color a, Color b, double t) => Color.FromArgb((byte)Math.Round(a.A + (b.A - a.A) * t), (byte)Math.Round(a.R + (b.R - a.R) * t), (byte)Math.Round(a.G + (b.G - a.G) * t), (byte)Math.Round(a.B + (b.B - a.B) * t));
    public static void Paint(SolidColorBrush b, Color to, double ms = 350) { var c0 = b.Color; A.Go((b, "c"), ms, E.InOut, t => b.Color = Lerp(c0, to, t)); }
    public static void Paint(SolidColorBrush b, Color to, bool now) { if (now) { A.Stop((b, "c")); b.Color = to; } else Paint(b, to); }
    public static void Fade(UIElement e, double to, double ms, double delay = 0) { double o0 = e.Opacity; A.Go((e, "o"), ms, E.InOut, t => e.Opacity = o0 + (to - o0) * t, delay); }
    /// <summary>1 to 0.4 and back while something is on its way.</summary>
    public static void Pulse(UIElement e, bool on)
    {
        if (!on || A.Still) { A.Stop((e, "pulse")); e.Opacity = 1; return; }
        void Down() => A.Go((e, "pulse"), Beat, E.Sine, t => e.Opacity = 1 - 0.6 * t, 0, () => A.Go((e, "pulse"), Beat, E.Sine, t => e.Opacity = 0.4 + 0.6 * t, 0, Down));
        Down();
    }
    public static Rectangle Box(double w, double h, double r, Brush b) => new Rectangle { Width = w, Height = h, RadiusX = r, RadiusY = r, Fill = b, IsHitTestVisible = false };
    public static StreamGeometry Poly(bool closed, params double[] xy)
    {
        var g = new StreamGeometry();
        using (var c = g.Open()) { c.BeginFigure(new Point(xy[0], xy[1]), closed, closed); for (int i = 2; i < xy.Length; i += 2) c.LineTo(new Point(xy[i], xy[i + 1]), true, true); }
        g.Freeze();
        return g;
    }
}

/// <summary>MakeBatGlyph / SetBatGlyph: the battery, 20 units wide, filled to a level.</summary>
class BatteryMark : FrameworkElement
{
    double level, stroke; Color ink; bool bolt;
    public BatteryMark(double w, double strokePx, Color c) { Width = w; Height = w * 0.6; stroke = strokePx * 20 / w; ink = c; IsHitTestVisible = false; }
    public void Set(double pct, bool charging, Color c) { level = pct; bolt = charging; ink = c; InvalidateVisual(); }
    protected override void OnRender(DrawingContext d) { d.PushTransform(new ScaleTransform(Width / 20, Width / 20)); Draw(d, level, bolt, stroke, ink); d.Pop(); }
    public static void Draw(DrawingContext d, double pct, bool bolt, double sw, Color c)
    {
        var b = new SolidColorBrush(c); var pen = new Pen(b, sw);
        d.DrawRoundedRectangle(null, pen, new Rect(sw / 2, sw / 2, 17.4 - sw, 12 - sw), 2.8 - sw / 2, 2.8 - sw / 2);
        d.DrawRoundedRectangle(b, null, new Rect(17.9, 4, 1.7, 4), 0.8, 0.8);
        double i = sw + 1.1, top = i, bot = 12 - i, right = i + Math.Max((bot - top) * 0.4, (17.4 - 2 * i) * pct / 100);
        if (!bolt) { if (pct > 0) d.DrawRectangle(b, null, new Rect(i, top, right - i, bot - top)); return; }
        d.DrawGeometry(b, null, M.Poly(true, 10, 1.8, 6.4, 6.6, 8.7, 6.6, 7.6, 10.2, 11.2, 5.4, 8.9, 5.4));
        // the level in two pieces, 1 unit clear of the bolt
        double L(double y) => 10 - 0.75 * (y - 1.8) - 1; double L2(double y) => 8.7 - 1.1 / 3.6 * (y - 6.6) - 1;
        double R(double y) => 10 - 1.1 / 3.6 * (y - 1.8) + 1; double R2(double y) => 11.2 - 0.75 * (y - 5.4) + 1;
        double X(double x) => Math.Min(x, right);
        d.DrawGeometry(b, null, M.Poly(true, i, top, X(L(top)), top, X(L(7.4)), 7.4, X(L2(7.4)), 7.4, X(L2(bot)), bot, i, bot));
        if (right > R(4.6)) d.DrawGeometry(b, null, M.Poly(true, X(R(top)), top, right, top, right, bot, X(R2(bot)), bot, X(R2(4.6)), 4.6, X(R(4.6)), 4.6));
    }
}

/// <summary>The glyph slot at the widget's right: the restart mark, Optimized's bolt, and for a moment the battery or the padlock.</summary>
class Slot : FrameworkElement
{
    double restart, turn, auto, mark; int kind; double level; Color ink = C.Mode[2], mode = C.Mode[1];
    bool wantRestart, wantAuto;
    public Slot() { Width = 135; Height = 38; IsHitTestVisible = false; }
    protected override void OnRender(DrawingContext d)
    {
        void At(double op, double spin, Action draw)
        {
            if (op < 0.004) return;
            d.PushOpacity(op); d.PushTransform(new TranslateTransform(5 + 7 * (1 - op), 0)); d.PushTransform(new ScaleTransform(1.28, 1.28, 123, 19)); d.PushTransform(new RotateTransform(spin, 123, 19));
            draw();
            for (int i = 0; i < 4; i++) d.Pop();
        }
        Pen P(Color c, double w) => new Pen(new SolidColorBrush(c), w) { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round, LineJoin = PenLineJoin.Round };
        At(restart, turn, () =>
        {
            Point On(double a) => new Point(123 + 5 * Math.Cos(a * Math.PI / 180), 19 + 5 * Math.Sin(a * Math.PI / 180));
            var g = new StreamGeometry();
            using (var c = g.Open()) { c.BeginFigure(On(-40), false, false); c.ArcTo(On(250), new Size(5, 5), 0, true, SweepDirection.Clockwise, true, true); }
            d.DrawGeometry(null, P(ink, 1.6), g);
            d.DrawGeometry(null, P(ink, 1.6), M.Poly(false, 118.9, 13.4, 121.3, 14.3, 120.1, 16.6));
        });
        At(auto, 0, () => d.DrawGeometry(null, P(mode, 1.3), Bolt));
        At(mark, 0, () =>
        {
            if (kind == 1) { d.PushTransform(new TranslateTransform(117.6, 19 - 3.36)); d.PushTransform(new ScaleTransform(0.56, 0.56)); BatteryMark.Draw(d, level, false, 1 / 0.56, C.Profile[0]); d.Pop(); d.Pop(); return; }
            var g = new StreamGeometry();
            using (var c = g.Open()) { c.BeginFigure(new Point(121.1, 18.4), false, false); c.LineTo(new Point(121.1, 16.2), true, true); c.ArcTo(new Point(125.3, 16.2), new Size(2.1, 2.1), 0, false, SweepDirection.Clockwise, true, true); c.LineTo(new Point(125.3, 18.4), true, true); }
            d.DrawGeometry(null, P(C.Mode[0], 1.3), g);
            d.DrawRoundedRectangle(new SolidColorBrush(C.Mode[0]), null, new Rect(119.4, 18.2, 7.6, 5.6), 1.3, 1.3);
            d.DrawRoundedRectangle(new SolidColorBrush(C.Rgb(0x1c1b1f, 0.85)), null, new Rect(122.65, 19.9, 1.1, 2.1), 0.55, 0.55);
        });
    }
    public static readonly Geometry Bolt = Closed(124.4, 13.2, 120.4, 19.6, 123.1, 19.6, 121.6, 24.8, 125.6, 18.2, 122.9, 18.2);
    static Geometry Closed(params double[] xy) => M.Poly(true, xy);
    static double Quad(double t) => t < 0.5 ? 2 * t * t : 1 - Math.Pow(-2 * t + 2, 2) / 2;
    void Go(string what, double from, double to, double ms, Action<double> set, double delay = 0) => A.Go((this, what), ms, Quad, t => { set(from + (to - from) * t); InvalidateVisual(); }, delay);
    /// <summary>UpdateGlyphTarget: in from the right over 350 ms, turning once over 900.</summary>
    public void Restart(bool on, Color c)
    {
        if (on) ink = c;
        if (on == wantRestart) return;
        wantRestart = on;
        Go("restart", restart, on ? 1 : 0, 350, v => restart = v);
        if (on) A.Go((this, "turn"), 900, E.InOut, t => { turn = -360 * (1 - t); InvalidateVisual(); });
    }
    public void Auto(bool on, Color c) { mode = c; if (on == wantAuto) { InvalidateVisual(); return; } wantAuto = on; Go("auto", auto, on ? 1 : 0, 350, v => auto = v); }
    /// <summary>StartSlotMark: in with the label's text, two pulses, a while, and out. What stands in the slot steps aside.</summary>
    public void Mark(int what, double lvl)
    {
        kind = what; level = lvl;
        double r0 = wantRestart ? 1 : 0, a0 = wantAuto ? 1 : 0;
        Go("restart", restart, 0, 350, v => restart = v); Go("auto", auto, 0, 350, v => auto = v);
        void Pulse(int n, Action then) { if (n == 0 || A.Still) then(); else A.Go((this, "mark"), 280, E.Sine, t => { mark = 1 - 0.6 * t; InvalidateVisual(); }, 0, () => A.Go((this, "mark"), 280, E.Sine, t => { mark = 0.4 + 0.6 * t; InvalidateVisual(); }, 0, () => Pulse(n - 1, then))); }
        A.Go((this, "mark"), 460, Quad, t => { mark = t; InvalidateVisual(); }, 220, () => Pulse(2, () => A.Go((this, "mark"), 300, Quad, t => { mark = 1 - t; InvalidateVisual(); }, 700, () =>
        { if (wantRestart) Go("restart", 0, r0, 350, v => restart = v); if (wantAuto) Go("auto", 0, a0, 350, v => auto = v); })));
    }
    public void Clear() { foreach (string k in new[] { "restart", "turn", "auto", "mark" }) A.Stop((this, k)); restart = auto = mark = turn = 0; wantRestart = wantAuto = false; InvalidateVisual(); }
}

/// <summary>The widget without its orbit (that one belongs to the whole setup): the label, its sequences, and the glyph slot. 135 x 38.</summary>
class Label : Canvas
{
    readonly TextBlock text = Ui.Text(19, 500, C.Mode[0], TextAlignment.Center); readonly TranslateTransform y = new TranslateTransform();
    public readonly Slot Slot = new Slot();
    bool waiting, running;
    public Label()
    {
        Width = 135; Height = 38; IsHitTestVisible = false;
        var clip = new Canvas { Width = 78, Height = 38, ClipToBounds = true };
        text.Width = 78; text.RenderTransform = y;
        clip.Children.Add(text);
        Children.Add(Ui.At(clip, 38, 0)); Children.Add(Slot);
    }
    public string Now => text.Text;
    /// <summary>SetLabel / FitLabel.</summary>
    public void Set(string s, Color c)
    {
        Ui.Fit(text, s, 19, 72);
        ((SolidColorBrush)text.Foreground).Color = c;
        SetTop(text, 19.5 - text.FontSize * text.FontFamily.LineSpacing / 2);
    }
    public void Jump(string s, Color c) { A.Stop(this); steps.Clear(); waiting = running = false; text.Opacity = 1; y.Y = 0; Set(s, c); }

    // the steps of RunFull: opacity and height, one after the other
    readonly Queue<(double ms, Func<double, double> ease, double op, double y, Action act)> steps = new Queue<(double, Func<double, double>, double, double, Action)>();
    void Step(double ms, Func<double, double> ease, double op, double to = double.NaN) => steps.Enqueue((ms, ease, op, to, null));
    void Do(Action a) => steps.Enqueue((0, null, 0, 0, a));
    void Next()
    {
        running = true;
        while (steps.Count > 0)
        {
            var s = steps.Dequeue();
            if (s.act != null) { s.act(); continue; }
            double o0 = text.Opacity, y0 = y.Y;
            A.Go(this, s.ms, s.ease, t => { text.Opacity = o0 + (s.op - o0) * t; if (!double.IsNaN(s.y)) y.Y = y0 + (s.y - y0) * t; }, 0, Next);
            return;
        }
        running = false;
    }
    void Out() => Step(220, E.InOut, 0, -8);
    void In(string s, Color c, double ms) { Do(() => { Set(s, c); y.Y = 8; }); Step(ms, E.InOut, 1, 0); }
    void Pulse() { Step(280, E.Sine, 0.4); Step(280, E.Sine, 1); }
    /// <summary>RunFull: out, the news in, pulses, out, what is so now.</summary>
    public void Full(string mid, Color c, int pulses, Func<string> end, Color endC, Action landed = null)
    {
        steps.Clear(); waiting = false;
        Out(); In(mid, c, 240);
        for (int i = 0; i < pulses; i++) Pulse();
        Out(); Do(() => { landed?.Invoke(); Set(end(), endC); y.Y = 8; }); Step(260, E.InOut, 1, 0);
        Next();
    }
    /// <summary>"switchwait": the word comes in and pulses until it lands.</summary>
    public void Wait(string mid)
    {
        steps.Clear(); waiting = true;
        Out(); In(mid, C.Amber, 240); Do(More);
        Next();
        void More() { if (!waiting || A.Still) return; Pulse(); Do(More); }
    }
    /// <summary>"live" after a wait: one more pulse, then the new mode.</summary>
    public void Land(string s, Color c, Action landed = null) { waiting = false; Pulse(); Out(); Do(() => { landed?.Invoke(); Set(s, c); y.Y = 8; }); Step(260, E.InOut, 1, 0); if (!running) Next(); }
    /// <summary>A name that was simply something else before.</summary>
    public void Turn(string s, Color c) { if (Now == s && !running) { Set(s, c); return; } steps.Clear(); waiting = false; Out(); In(s, c, 260); Next(); }
}

/// <summary>MakePill: a big pill with its two arrows.</summary>
class BigPill : Canvas
{
    public const double Wide = 320, High = 64;
    readonly SolidColorBrush back; readonly Rectangle stripes; readonly GradientStop[] stop = new GradientStop[6]; readonly TranslateTransform shift = new TranslateTransform();
    readonly TextBlock title = Ui.Text(20, 600, C.Ink, TextAlignment.Center), sub = Ui.Text(12, 500, C.Rgb(0x1b1b1f, 0.72), TextAlignment.Center);
    readonly Action<int> go;
    readonly Canvas mid = new Canvas { Width = 208, Height = High, IsHitTestVisible = false }; readonly TranslateTransform x = new TranslateTransform();
    public readonly Canvas[] Arrows = new Canvas[2]; readonly SolidColorBrush[] arrow = new SolidColorBrush[2]; readonly bool[] can = { true, true };
    string wantT = "", wantS = "", curT = "", curS = ""; double at; int dir = 1; bool sliding, striped, pulsing;
    public BigPill(Action<int> step)
    {
        go = step;
        Width = Wide; Height = High;
        Children.Add(M.Box(Wide, High, 32, back = new SolidColorBrush(C.Mode[0])));
        var b = new LinearGradientBrush { MappingMode = BrushMappingMode.Absolute, StartPoint = new Point(0, 0), EndPoint = new Point(14, 14), SpreadMethod = GradientSpreadMethod.Repeat, Transform = shift };
        for (int i = 0; i < 6; i++) b.GradientStops.Add(stop[i] = new GradientStop(C.White, 0));
        Children.Add(stripes = M.Box(Wide, High, 32, b)); stripes.Opacity = 0;
        title.Width = sub.Width = 208; mid.RenderTransform = x;
        mid.Children.Add(Ui.At(title, 0, 9)); mid.Children.Add(Ui.At(sub, 0, 36));
        Children.Add(Ui.At(mid, 56, 0));
        for (int i = 0; i < 2; i++)
        {
            int n = i;
            var a = Arrows[i] = new Canvas { Width = 40, Height = 40, Cursor = Cursors.Hand };
            a.Children.Add(new Ellipse { Width = 40, Height = 40, Fill = arrow[i] = new SolidColorBrush(Color.FromArgb(0x1f, 0, 0, 0)) });
            var g = new Grid { Width = 40, Height = 40, IsHitTestVisible = false }; g.Children.Add(Ui.Icon(i == 0 ? "\uE76B" : "\uE76C", 16, C.Ink)); a.Children.Add(g);
            a.MouseEnter += (s, e) => Over(n, true); a.MouseLeave += (s, e) => Over(n, false);
            a.MouseLeftButtonDown += (s, e) => { e.Handled = true; if (can[n]) step(n == 0 ? -1 : 1); };
            Children.Add(Ui.At(a, i == 0 ? 12 : Wide - 52, 12));
        }
    }
    /// <summary>A swipe or an arrow key with the pointer on it. False: it is at its end that way.</summary>
    public bool Sideways(int d)
    {
        if (can[d < 0 ? 0 : 1]) { go(d); return true; }
        return !can[0] && !can[1];                                           // on its way to the next one: not a page turn either
    }
    public void Over(int i, bool on) => M.Paint(arrow[i], Color.FromArgb((byte)(on && can[i] ? 0x38 : 0x1f), 0, 0, 0), 140);
    public void Ends(bool prev, bool next) { can[0] = prev; can[1] = next; for (int i = 0; i < 2; i++) { Arrows[i].Opacity = can[i] ? 1 : 0.25; if (!can[i]) Over(i, false); } }
    void Words(string t, string s) { Ui.Fit(title, t, 20, 208); Ui.Fit(sub, s, 12, 208); curT = t; curS = s; }
    public void Set(string t, string s, double idx, Color c)
    {
        A.Stop((this, "slide")); sliding = false; x.X = 0; mid.Opacity = 1; Pulse(false); wantT = t; wantS = s; at = idx; Words(t, s); M.Paint(back, c, true);
        foreach (string k in new[] { "scroll", "fill", "stripes" }) A.Stop((this, k)); striped = false; stripes.Opacity = 0;
    }
    /// <summary>SetPillText / SlideStep: out against the arrow over 220 ms and 18 px, in from its side over 240.</summary>
    public void Say(string t, string s, double idx, Color c)
    {
        M.Paint(back, c);
        wantT = t; wantS = s;
        if (idx != at) dir = idx > at ? 1 : -1;
        at = idx;
        if (!sliding && (t != curT || s != curS)) Slide();
    }
    void Slide()
    {
        sliding = true; int d = dir;
        A.Go((this, "slide"), 220, E.InOut, t => { mid.Opacity = 1 - t; x.X = -18 * d * t; }, 0, () =>
        {
            Words(wantT, wantS);
            A.Go((this, "slide"), 240, E.InOut, t => { mid.Opacity = t; x.X = 18 * d * (1 - t); }, 0, () => { sliding = false; if (wantT != curT || wantS != curS) Slide(); });
        });
    }
    public void Again() { if (!sliding) Words(wantT, wantS); }
    public void Pulse(bool on) { if (on != pulsing) { pulsing = on; M.Pulse(title, on); } }
    void Split(double w) { stop[0].Offset = 0; stop[1].Offset = stop[2].Offset = 0.5 - w / 2; stop[3].Offset = stop[4].Offset = 0.5 + w / 2; stop[5].Offset = 1; }
    /// <summary>ShowStripes: the old and the new colour, 20 px a second.</summary>
    public void Stripes(Color a, Color b)
    {
        foreach (int i in new[] { 0, 1, 4, 5 }) stop[i].Color = a;
        stop[2].Color = stop[3].Color = b;
        Split(0.5); striped = true;
        double o0 = stripes.Opacity; A.Go((this, "stripes"), 250, E.InOut, t => stripes.Opacity = o0 + (1 - o0) * t);
        void Scroll() => A.Go((this, "scroll"), 1400, E.Line, t => shift.X = 28 * t, 0, () => { if (striped && !A.Still) Scroll(); });
        Scroll();
    }
    /// <summary>EndStripes: the new colour's stripes widen until they fill the pill.</summary>
    public void Landed()
    {
        if (!striped) return;
        A.Go((this, "fill"), 450, E.InOut, t => Split(0.5 + 0.5 * t), 0, () => { striped = false; A.Stop((this, "scroll")); A.Stop((this, "stripes")); stripes.Opacity = 0; });
    }
}

/// <summary>MakeTile / SetTile.</summary>
class SmallTile : Canvas
{
    public const double Wide = 156, High = 56;
    public readonly string Key; public bool On, Busy;
    readonly SolidColorBrush back; readonly TextBlock title = Ui.Text(14, 600, C.Text, TextAlignment.Left), sub = Ui.Text(12, 400, C.Sub, TextAlignment.Left), icon; readonly Path bolt;
    readonly Canvas words = new Canvas { IsHitTestVisible = false };
    Func<string> says;
    public SmallTile(string key, string glyph, Action click)
    {
        Key = key; Width = Wide; Height = High;
        Children.Add(M.Box(Wide, High, 28, back = new SolidColorBrush(C.Tile))); Children[0].IsHitTestVisible = true;
        if (glyph == "bolt")
        {   // UseBoltIcon: the widget's own
            const double s = 1.45;
            bolt = new Path { Data = Slot.Bolt, Stroke = new SolidColorBrush(C.Text), StrokeThickness = 1.3, StrokeLineJoin = PenLineJoin.Round, IsHitTestVisible = false,
                RenderTransform = new MatrixTransform(s, 0, 0, s, -120.4 * s + (18 - 5.2 * s) / 2, -13.2 * s + (18 - 11.6 * s) / 2) };
            Children.Add(Ui.At(bolt, 16, 19));
        }
        else Children.Add(Ui.At(icon = Ui.Icon(glyph, 18, C.Text), 16, 19));
        title.Width = sub.Width = Wide - 58;
        words.Children.Add(Ui.At(title, 0, 10)); words.Children.Add(Ui.At(sub, 0, 28));
        Children.Add(Ui.At(words, 46, 0));
        if (click == null) return;
        Cursor = Cursors.Hand;
        MouseEnter += (s, e) => Over(true); MouseLeave += (s, e) => Over(false);
        MouseLeftButtonDown += (s, e) => { e.Handled = true; if (!Busy) click(); };
    }
    public void Over(bool on) => M.Fade(this, on ? 0.86 : 1, 140);
    public void Set(bool on, Func<string> how, bool now = false)
    {
        says = how;
        if (on != On || now) M.Paint(back, on ? C.On : C.Tile, now);
        On = on;
        Color ink = on ? C.OnInk : C.Text;
        foreach (var t in new[] { title, icon }) if (t != null) ((SolidColorBrush)t.Foreground).Color = ink;
        if (bolt != null) ((SolidColorBrush)bolt.Stroke).Color = ink;
        ((SolidColorBrush)sub.Foreground).Color = on ? Color.FromArgb(204, C.OnInk.R, C.OnInk.G, C.OnInk.B) : C.Sub;
        if (Key == "t.fn") icon.Text = on ? "\uE72E" : "\uE785";
        Again();
    }
    public void Pulse(bool on) { Busy = on; M.Pulse(words, on); }
    public void Again() { Ui.Fit(title, Strings.Of(Key), 14, Wide - 58); Ui.Fit(sub, says == null ? "" : says(), 12, Wide - 58); SetTop(title, 10 + (14 - title.FontSize) * 0.6); }
}

/// <summary>MakeBarPill: a tile whose fill is a value. What the fill covers is written in dark, the rest in its colour.</summary>
class BarPill : Canvas
{
    public const double High = 56;
    readonly double w; readonly SolidColorBrush fill; readonly Rectangle bar; readonly Canvas over, chev; readonly TranslateTransform drift = new TranslateTransform();
    readonly Canvas[] ink = new Canvas[2]; readonly TextBlock[] icon = new TextBlock[2], title = new TextBlock[2]; readonly BatteryMark[] bat = new BatteryMark[2];
    readonly TextBlock[,] seg = new TextBlock[2, 3], dot = new TextBlock[2, 2]; readonly Canvas[] words = new Canvas[2];
    string[] cur = { "", "", "", "" }, want = { "", "", "", "" }; bool busy, lavender, charging; int batPct = -1; Color colour;
    double px, limit = 100, charge;                                            // the fill's end now; hatched from the limit on
    public BarPill(double w, string glyph, Color c)
    {
        this.w = w; Width = w; Height = High; IsHitTestVisible = false; colour = c;
        Clip = new RectangleGeometry(new Rect(0, 0, w, High), 28, 28);
        Children.Add(M.Box(w, High, 0, new SolidColorBrush(C.Tile)));
        Children.Add(bar = M.Box(w, High, 0, fill = new SolidColorBrush(c)));
        // the hatch over the charge past the limit
        over = new Canvas { Width = w, Height = High, Visibility = Visibility.Hidden };
        var line = M.Lerp(C.Profile[0], Color.FromRgb(0, 0, 0), 0.45); line.A = 217; var none = line; none.A = 0;
        foreach (bool flip in new[] { false, true })
            over.Children.Add(M.Box(w, High, 0, new LinearGradientBrush { MappingMode = BrushMappingMode.Absolute, StartPoint = new Point(0, flip ? 6 : 0), EndPoint = new Point(6, flip ? 0 : 6), SpreadMethod = GradientSpreadMethod.Repeat,
                GradientStops = { new GradientStop(line, 0), new GradientStop(line, 0.3), new GradientStop(none, 0.3), new GradientStop(none, 1) } }));
        Children.Add(over);
        // the chevrons between the charge and the limit while charging
        chev = new Canvas { Width = w, Height = High, Opacity = 0 };
        var row = new Canvas { RenderTransform = drift }; var shade = new SolidColorBrush(Color.FromArgb(51, c.R, c.G, c.B));
        for (double x = -32; x < w + 16; x += 16) row.Children.Add(Ui.At(new Path { Data = M.Poly(true, 0, 0, 8, 0, 22, 28, 8, 56, 0, 56, 14, 28), Fill = shade }, x, 0));
        chev.Children.Add(row); Children.Add(chev);
        for (int i = 0; i < 2; i++)
        {
            var k = ink[i] = new Canvas { Width = w, Height = High }; Children.Add(k);
            icon[i] = Ui.Icon(glyph, 18, c); bat[i] = new BatteryMark(20, 1.5, c) { Visibility = Visibility.Hidden };
            k.Children.Add(Ui.At(icon[i], 16, 19)); k.Children.Add(Ui.At(bat[i], 16, 22));
            var t = words[i] = new Canvas(); k.Children.Add(Ui.At(t, 46, 0));
            title[i] = Moving(14, 600); t.Children.Add(Ui.At(title[i], 0, 10));
            for (int j = 0; j < 3; j++) { seg[i, j] = Moving(12, j == 0 ? 600 : 500); t.Children.Add(Ui.At(seg[i, j], 0, 28)); }
            for (int j = 0; j < 2; j++) { dot[i, j] = Moving(12, 500); dot[i, j].Text = "·"; t.Children.Add(Ui.At(dot[i, j], 0, 28)); }
        }
        Tint(); Put(0);
    }
    static TextBlock Moving(double size, int weight) { var t = Ui.Text(size, weight, C.Text, TextAlignment.Left); t.RenderTransform = new TranslateTransform(); return t; }
    void Tint()
    {
        Color c = fill.Color, light = M.Lerp(c, C.Tile, 0.2), dark = lavender ? C.OnInk : C.Ink;
        for (int i = 0; i < 2; i++)
        {
            Color main = i == 0 ? c : dark, small = i == 0 ? light : dark;
            ((SolidColorBrush)icon[i].Foreground).Color = ((SolidColorBrush)title[i].Foreground).Color = main;
            if (batPct >= 0) bat[i].Set(batPct, charging, main);
            for (int j = 0; j < 3; j++) ((SolidColorBrush)seg[i, j].Foreground).Color = small;
            for (int j = 0; j < 2; j++) ((SolidColorBrush)dot[i, j].Foreground).Color = small;
        }
    }
    void Put(double x)
    {
        px = x; bar.Width = Math.Max(0, x);
        ink[1].Clip = new RectangleGeometry(new Rect(0, 0, Math.Max(0, x), High)); ink[0].Clip = new RectangleGeometry(new Rect(Math.Min(w, Math.Max(0, x)), 0, Math.Max(0, w - x), High));
    }
    public double X(double pct) => w * pct / 100;
    /// <summary>SetBarFill: 300 ms.</summary>
    public void Fill(double pct, bool now = false) { double x0 = px, x1 = X(pct); if (now) { A.Stop((this, "fill")); Put(x1); } else A.Go((this, "fill"), 300, E.InOut, t => Put(x0 + (x1 - x0) * t)); }
    /// <summary>RunSweep: the menu opens, one front fills the bar and, while charging, the chevrons behind it.</summary>
    public void Open(double pct, double delay, bool charges, double lim = 100)
    {
        double to = X(pct), end = charges ? X(lim) : to;
        charge = pct; charging = charges; Hatch(100, true); Tint();
        Put(0); A.Stop((this, "chev"));
        chev.Opacity = charges ? 1 : 0; Between(to, to);
        if (charges) Drift();
        double Hold(double u) => u < 0.75 ? Math.Pow(u / 0.75, 3) / 2 : 0.5 + (u - 0.75) * 2;
        A.Go((this, "fill"), charges ? 320 : 480, charges ? Hold : E.InOut, t => { double f = end * t; Put(Math.Min(f, to)); if (charges) Between(to, Math.Max(to, Math.Min(f, end))); }, delay + 60);
    }
    void Between(double a, double b) => chev.Clip = new RectangleGeometry(new Rect(a, 0, Math.Max(0, b - a), High));
    void Drift() { if (!A.Still) A.Go((this, "drift"), 800, E.Line, t => drift.X = 16 * t, 0, () => { if (charging) Drift(); }); }
    /// <summary>SetBarCharge off: the chevrons fade over 250 ms.</summary>
    public void Hold() { charging = false; Tint(); double o0 = chev.Opacity; A.Go((this, "chev"), 250, E.InOut, t => chev.Opacity = o0 * (1 - t)); }
    /// <summary>SetBarOver: the hatch sweeps from the limit to the charge over 900 ms.</summary>
    public void Hatch(double lim, bool now = false)
    {
        limit = lim; double a = X(lim), b = X(charge);
        if (b <= a + 0.5) { over.Visibility = Visibility.Hidden; A.Stop((this, "over")); return; }
        over.Visibility = Visibility.Visible;
        void Show(double x) => over.Clip = new RectangleGeometry(new Rect(a, 0, Math.Max(0, x - a), High));
        if (now) Show(b); else A.Go((this, "over"), 900, E.InOut, t => Show(a + (b - a) * t));
    }
    public void Colour(Color c, bool lav, string glyph, int battery, bool now = false)
    {
        lavender = lav; colour = c; batPct = battery;
        for (int i = 0; i < 2; i++) { icon[i].Visibility = battery < 0 ? Visibility.Visible : Visibility.Hidden; bat[i].Visibility = battery < 0 ? Visibility.Hidden : Visibility.Visible; if (glyph != "") icon[i].Text = glyph; }
        Color c0 = fill.Color;
        if (now) { A.Stop((this, "colour")); fill.Color = c; Tint(); } else A.Go((this, "colour"), 350, E.InOut, t => { fill.Color = M.Lerp(c0, c, t); Tint(); });
    }
    public void Pulse(bool on) { foreach (var x in words) M.Pulse(x, on); }

    // ---- the words: SetAnimText and StepBarDetails ----
    IEnumerable<TextBlock> Piece(int k) { for (int i = 0; i < 2; i++) yield return k == 0 ? title[i] : seg[i, k - 1]; }
    double[] Lay()
    {
        double room = w - 46 - 14, x = 0, size = 12, all = cur.Skip(1).Where(s => s != "").Select((s, i) => Ui.Wide(seg[0, i], s, 12)).Sum() + 18 * Math.Max(0, cur.Skip(1).Count(s => s != "") - 1);
        if (all > room) size = Math.Max(9, 12 * room / all);
        var at = new double[3];
        for (int i = 0; i < 2; i++) Ui.Fit(title[i], cur[0], 14, room);
        for (int j = 0; j < 3; j++)
        {
            bool seen = cur[j + 1] != "", dotted = j > 0 && seen;
            for (int i = 0; i < 2; i++)
            {
                if (j > 0) { dot[i, j - 1].Visibility = dotted ? Visibility.Visible : Visibility.Hidden; dot[i, j - 1].FontSize = size; Canvas.SetLeft(dot[i, j - 1], x + 7 * size / 12); }
                seg[i, j].Text = cur[j + 1]; seg[i, j].FontSize = size;
            }
            if (dotted) x += 14 * size / 12 + Ui.Wide(dot[0, 0], "·", size);
            at[j] = x;
            for (int i = 0; i < 2; i++) Canvas.SetLeft(seg[i, j], x);
            if (seen) x += Ui.Wide(seg[0, j], cur[j + 1], size);
        }
        return at;
    }
    static TranslateTransform Tr(TextBlock t) => (TranslateTransform)t.RenderTransform;
    public void Say(bool now, string name, string a, string b = "", string c = "")
    {
        want = new[] { name, a, b, c };
        if (now) { A.Stop((this, "words")); busy = false; cur = want; Lay(); for (int k = 0; k < 4; k++) foreach (var t in Piece(k)) { t.Opacity = 1; Tr(t).X = Tr(t).Y = 0; } return; }
        if (!busy && !want.SequenceEqual(cur)) Change();
    }
    void Change()
    {
        busy = true;
        var ch = Enumerable.Range(0, 4).Select(k => want[k] != cur[k]).ToArray();
        var from = new double[3]; for (int j = 0; j < 3; j++) from[j] = Canvas.GetLeft(seg[0, j]);
        A.Go((this, "words"), 150, E.InOut, t => { for (int k = 0; k < 4; k++) if (ch[k]) foreach (var x in Piece(k)) { x.Opacity = 1 - t; Tr(x).Y = -6 * t; } }, 0, () =>
        {
            cur = want; var at = Lay();
            // new text comes in from below; the rest glides to its new place
            void In(double t, double g) { for (int k = 0; k < 4; k++) foreach (var x in Piece(k)) if (ch[k]) { x.Opacity = t; Tr(x).Y = 6 * (1 - t); } else if (k > 0) Tr(x).X = (from[k - 1] - at[k - 1]) * (1 - g); }
            In(0, 0);
            A.Go((this, "words"), 260, E.Line, t => In(E.InOut(Math.Min(1, t * 260 / 170)), E.InOut(t)), 0, () => { busy = false; if (!want.SequenceEqual(cur)) Change(); });
        });
    }
}

/// <summary>Windows' pointer, for what the demo clicks.</summary>
class Pointer : Canvas
{
    double x, y;
    public Pointer()
    {
        IsHitTestVisible = false; Opacity = 0;
        Children.Add(new Path { Data = Geometry.Parse("M0,0 L0,16.6 L3.9,12.9 L6.6,19.2 L9.2,18.1 L6.5,11.9 L11.8,11.9 Z"), Fill = Brushes.White, Stroke = Brushes.Black, StrokeThickness = 1, StrokeLineJoin = PenLineJoin.Round });
    }
    public void To(Point p, double ms = 700)
    {
        bool gone = Opacity < 0.05; double x0 = gone ? p.X + 34 : x, y0 = gone ? p.Y + 60 : y;
        if (gone) Opacity = 0;
        A.Go((this, "at"), ms, E.InOut, t => { x = x0 + (p.X - x0) * t; y = y0 + (p.Y - y0) * t; Ui.At(this, x, y); });
        double o0 = Opacity; A.Go((this, "seen"), 200, E.InOut, t => Opacity = o0 + (1 - o0) * t);
    }
    public void Hide() { double o0 = Opacity; A.Go((this, "seen"), 200, E.InOut, t => Opacity = o0 * (1 - t)); }
}

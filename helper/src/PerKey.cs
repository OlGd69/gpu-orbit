namespace GpuOrbit;

/// <summary>
/// Enhanced animations for a keyboard with a colour per key: the same pulses as elsewhere, but they
/// travel. Every key runs one and the same curve, later the further it is from where the wave starts:
///   seq      left to right in amber, two pulses, then the new mode's colour washes over the deck      apply  left to right
///   once     a ring outwards from the middle      fade  up from the space bar      cancel  back, right to left
/// Key numbers are G-Helper's packetMap (Aura.cs). It keeps the colours somebody gave single keys (its Custom mode).
/// </summary>
static class PerKey
{
    public const int Count = 178, Keys = 167;             // 0..166 go in packets of 16, the rest (logo, light bar) in one more
    public const int Custom = 28;                         // G-Helper's mode with a colour per key
    public const int FrameMs = 33;                        // a frame is up to 12 packets

    /// <summary>Where each LED is: x and y in 0..1 over the deck. null: no such LED known, stays dark.</summary>
    public static readonly (double x, double y)?[] At = Layout();

    static (double, double)?[] Layout()
    {
        var at = new (double, double)?[Count];
        const double w = 19.4, h = 8;
        void Row(double y, params (double x, int first, int n)[] runs)
        {
            foreach (var (x, first, n) in runs) for (int i = 0; i < n; i++) at[first + i] = (Math.Min(1, (x + i) / w), y / h);
        }
        void One(double x, double y, int id) => at[id] = (x / w, y / h);
        Row(0, (1.5, 2, 5));                                                               // volume, mic, fan, Armoury
        Row(1, (0, 21, 1), (1.7, 23, 4), (6, 28, 4), (10.3, 33, 4), (14.4, 37, 5));        // Esc, F1-F12, Del..Home
        Row(2, (0, 42, 14), (13.7, 56, 1), (14.4, 57, 1), (15.4, 58, 5));                  // `1..=, Backspace (three), numpad
        Row(3, (0.2, 63, 1), (1.5, 64, 13), (15.4, 79, 5));                                // Tab, Q..\
        Row(4, (0.3, 84, 1), (1.75, 85, 12), (13, 97, 1), (13.7, 98, 1), (14.4, 99, 1), (15.4, 100, 5));      // Caps, A..#, Enter
        Row(5, (0.4, 105, 1), (1.3, 106, 11), (12.5, 117, 1), (13.2, 118, 1), (13.9, 119, 1), (14.9, 139, 1), (15.4, 121, 5));
        Row(6, (0, 126, 4), (6.5, 131, 1), (9.5, 135, 4), (15.4, 142, 1), (17, 144, 3));   // Ctrl..Alt, Space, AltGr..
        Row(6.5, (13.9, 159, 3));                                                          // arrows
        One(14.9, 5, 120); One(13.9, 6.5, 140); One(14.9, 6.5, 141); One(15.9, 6.5, 143);  // and where other models have them
        One(0, 8, 174); One(3.2, 8, 173); One(6.4, 8, 172); One(13, 8, 171); One(16.2, 8, 170); One(19.4, 8, 169);   // light bar
        One(19.4, 7, 0); One(9.7, 0, 167); One(0, 0, 176); One(19.4, 0, 177);              // keystone, logo, lid
        return at;
    }

    public enum What { Start, Colour, Rest }
    public readonly record struct Stop(double T, What Is, (double r, double g, double b) C = default);
    /// <summary>Places: the table above, or what a LampArray says of itself.</summary>
    public sealed record Wave(List<Stop> Stops, Func<double, double, double> Delay, (double x, double y)?[] Places)
    {
        public double End { get; } = Stops[^1].T + Places.Max(p => p is { } k ? Delay(k.x, k.y) : 0);
    }

    const double Half = 0.28, Dim = 0.32;

    /// <summary>null: this command has no animation.</summary>
    public static Wave? For(string cmd, (double r, double g, double b)? colour, (double r, double g, double b)? mode, (double x, double y)?[]? places = null)
    {
        places ??= At;
        var s = new List<Stop> { new(0, What.Start) };
        double t = 0;
        // a brighter edge runs ahead of the colour
        void Arrive((double r, double g, double b) c, double fade)
        {
            s.Add(new(t + fade * 0.45, What.Colour, Keyboard.Mix(c, (255, 255, 255), 0.45)));
            s.Add(new(t += fade, What.Colour, c));
        }
        void Pulse((double r, double g, double b) c, int n, double half = Half, double dim = Dim)
        {
            for (int i = 0; i < n; i++)
            {
                s.Add(new(t += half, What.Colour, (c.r * dim, c.g * dim, c.b * dim)));
                s.Add(new(t += half, What.Colour, c));
            }
        }
        void Hold(double d) => s.Add(s[^1] with { T = t += d });
        Wave Back(double d, Func<double, double, double> delay) { s.Add(new(t += d, What.Rest)); return new(s, delay, places); }

        if (cmd == "release") return Back(0.4, (x, _) => (1 - x) * 0.25);
        if (colour is not { } c) return null;
        switch (cmd)
        {
            case "seq":
                Arrive(c, 0.3); Pulse(c, 2);
                if (mode is { } m) { Arrive(m, 0.4); Hold(0.5); }
                return Back(0.35, (x, _) => x * 0.45);
            case "apply":
                Arrive(c, 0.4); Pulse(c, 2); Hold(0.2);
                return Back(0.4, (x, _) => x * 0.55);
            case "once":
                Arrive(c, 0.35); Pulse(c, 1, 0.42, 0.55);
                return Back(0.45, (x, y) => Math.Min(1, Math.Sqrt(Math.Pow((x - 0.42) * 1.7, 2) + Math.Pow((y - 0.5) * 0.8, 2))) * 0.45);
            case "fade":
                s.Add(new(t += 0.35, What.Colour, c)); Hold(0.7);
                return Back(0.35, (_, y) => (1 - y) * 0.45);
            case "cancel":
                Arrive(c, 0.3); Pulse(c, 1);
                return Back(0.35, (x, _) => (1 - x) * 0.45);
            default: return null;
        }
    }

    /// <summary>The whole deck at one moment.</summary>
    public static void Frame(Wave w, double t, (double r, double g, double b)[] start, (double r, double g, double b)[] rest, (double r, double g, double b)[] to)
    {
        for (int k = 0; k < w.Places.Length; k++)
        {
            if (w.Places[k] is not { } p) continue;
            double own = t - w.Delay(p.x, p.y);
            var s = w.Stops;
            if (own <= 0) { to[k] = start[k]; continue; }
            if (own >= s[^1].T) { to[k] = rest[k]; continue; }
            int i = 0;
            while (i < s.Count - 2 && s[i + 1].T <= own) i++;
            double u = (own - s[i].T) / Math.Max(1e-6, s[i + 1].T - s[i].T);
            to[k] = Keyboard.Mix(Of(s[i], k), Of(s[i + 1], k), Keyboard.Ease(Math.Clamp(u, 0, 1)));
        }
        (double, double, double) Of(Stop p, int k) => p.Is switch { What.Start => start[k], What.Rest => rest[k], _ => p.C };
    }
}

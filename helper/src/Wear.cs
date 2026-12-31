namespace GpuOrbit;

/// <summary>
/// How fast the battery loses capacity (port of rate_history in the Plasma widget's battery.py). With a charge limit the gauge
/// seldom sees a full charge and corrects itself in jumps, which aren't wear. So each run of readings between two jumps is rated by
/// itself, and the last rating stays until a newer run gives a steady one. The history is shared: both systems give the same word.
/// </summary>
static class Wear
{
    const double Jump = 2.0;                 // % of design within a week: the gauge has corrected itself
    public static double Steady = 5.0;       // % a year: how far one week's readings may move the pace for it to count

    /// <summary>% of design lost a year: the median of the slopes between readings two weeks or more apart. null: too little.</summary>
    static double? Pace(List<(double day, double v)> p)
    {
        var s = new List<double>();
        for (int i = 0; i < p.Count; i++)
            for (int j = i + 1; j < p.Count; j++)
                if (p[j].day - p[i].day >= 14) s.Add((p[j].v - p[i].v) / (p[j].day - p[i].day));
        return s.Count == 0 ? null : Math.Max(0, -365 * Median(s));
    }

    static double Median(List<double> s)
    {
        s.Sort();
        int m = s.Count / 2;
        return s.Count % 2 == 1 ? s[m] : (s[m - 1] + s[m]) / 2;
    }

    /// <summary>The pace of one run once it can be trusted: 60 days, 6 weeks with readings, and no single week decides it.</summary>
    static double? SteadyPace(List<(double day, double v)> p)
    {
        if (p.Count == 0 || p[^1].day - p[0].day < 60) return null;
        var w = p.GroupBy(x => (int)(x.day - p[0].day) / 7).OrderBy(g => g.Key)
                 .Select(g => (g.Average(x => x.day), Median(g.Select(x => x.v).ToList()))).ToList();
        if (w.Count < 6) return null;
        double lo = double.MaxValue, hi = double.MinValue;
        for (int i = 0; i < w.Count; i++)
        {
            if (Pace(w.Where((_, n) => n != i).ToList()) is not double y) return null;
            (lo, hi) = (Math.Min(lo, y), Math.Max(hi, y));
        }
        return hi - lo > Steady ? null : Pace(w);
    }

    // in % of design a year. "Poor", not "Worn": it rates the pace, not the battery's condition (the percent says that).
    // Up to 10 % a year is ordinary for a laptop battery
    static string Word(double perYear) => perYear <= 5 ? "Excellent" : perYear <= 10 ? "Good" : perYear <= 15 ? "Fair" : "Poor";

    /// <summary>(rating, loss in % of design, days that is about)</summary>
    public static (string rating, double loss, int days) Rate(IEnumerable<KeyValuePair<DateTime, int>> history, int designMwh, DateTime today)
    {
        if (designMwh <= 0) return ("Unknown", 0, 0);
        var runs = new List<List<(double day, double v)>> { new() };
        foreach (var kv in history.Where(kv => kv.Key >= today.AddDays(-365)).OrderBy(kv => kv.Key))
        {
            (double day, double v) p = ((kv.Key - DateTime.UnixEpoch).Days, kv.Value * 100.0 / designMwh);
            if (runs[^1].Count > 0 && p.day - runs[^1][^1].day <= 7 && Math.Abs(p.v - runs[^1][^1].v) >= Jump) runs.Add(new());
            runs[^1].Add(p);
        }
        for (int r = runs.Count - 1; r >= 0; r--)                    // the newest run that can be trusted, as far as it could be
            for (int n = runs[r].Count; n > 0; n -= 7)
                if (SteadyPace(runs[r].GetRange(0, n)) is double y)
                {
                    int span = (int)(runs[r][n - 1].day - runs[r][0].day);
                    return (Word(y), y * span / 365, span);
                }
        // none yet: the plain trend of the longest run, from 30 days on
        var run = runs.MaxBy(x => x.Count > 0 ? x[^1].day - x[0].day : 0)!;
        int days = run.Count > 0 ? (int)(run[^1].day - run[0].day) : 0;
        return run.Count >= 3 && days >= 30 && Pace(run) is double pace ? (Word(pace), pace * days / 365, days) : ("New", 0, days);
    }
}

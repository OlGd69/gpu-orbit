namespace GpuOrbit;

static class Log
{
    public static readonly string Dir = Sim.On ? Sim.Dir : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "gpu-orbit");
    static readonly string file = Path.Combine(Dir, "helper.log");
    static readonly object gate = new();
    public static bool Console;

    static readonly Queue<string> warnings = new();
    /// <summary>The last warnings and errors since the helper started.</summary>
    public static string[] Warnings(int n) { lock (gate) return warnings.TakeLast(n).ToArray(); }

    static void Write(string level, string msg)
    {
        string line = $"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff} {level} {msg}";
        lock (gate)
        {
            if (Console) System.Console.WriteLine(line);
            if (level != "INF") { warnings.Enqueue(line); if (warnings.Count > 50) warnings.Dequeue(); }
            try
            {
                Directory.CreateDirectory(Dir);
                var fi = new FileInfo(file);
                if (fi.Exists && fi.Length > 200_000) File.Move(file, file + ".old", true);
                File.AppendAllText(file, line + Environment.NewLine);
            }
            catch { }
        }
    }

    public static void Info(string m) => Write("INF", m);
    public static void Warn(string m) => Write("WRN", m);
    public static void Error(string m) => Write("ERR", m);
}

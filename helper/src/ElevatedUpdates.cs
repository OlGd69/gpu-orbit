using System.Collections.Concurrent;
using System.ComponentModel;
using System.Diagnostics;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;

namespace GpuOrbit;

/// <summary>One admin approval for a whole run of app updates. The helper starts a second copy of itself through
/// Windows' own prompt; that copy installs the apps named on its command line, reports each one over a pipe, and ends.
/// It takes no other input: the pipe only carries its reports, and it writes no files of its own.</summary>
static class ElevatedUpdates
{
    public const string Switch = "--install-updates";
    /// <summary>"The user cancelled": also used when the admin copy went away, so the app is offered again.</summary>
    public const int Declined = unchecked((int)0x800704C7);

    /// <summary>Asks once. Null if declined; else what installs one app of the list, in the order given.</summary>
    public static Func<string, Action<string>, Action, int>? Start(string[] ids)
    {
        string name = "gpu-orbit-updates-" + Guid.NewGuid().ToString("N");
        var server = new NamedPipeServerStream(name, PipeDirection.In, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous);
        try
        {
            var si = new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute = true, Verb = "runas", WindowStyle = ProcessWindowStyle.Hidden };
            foreach (var a in ids.Prepend(name).Prepend(Switch)) si.ArgumentList.Add(a);
            using var p = Process.Start(si);                     // returns once the prompt is answered
            using var late = new CancellationTokenSource(30_000);
            server.WaitForConnectionAsync(late.Token).GetAwaiter().GetResult();
        }
        catch (Win32Exception e) when (e.NativeErrorCode == 1223) { server.Dispose(); return null; }
        catch { server.Dispose(); throw; }

        var said = new BlockingCollection<string>();
        new Thread(() =>
        {
            try { using var r = new StreamReader(server, Encoding.UTF8); while (r.ReadLine() is string l) said.Add(l); }
            catch { }
            said.CompleteAdding();
        }) { IsBackground = true, Name = "elevated updates" }.Start();
        return (id, line, tick) => Follow(said, id, line, tick);
    }

    /// <summary>Reads the reports up to this app's result: "line [text]" and "done [id] [code]".</summary>
    public static int Follow(BlockingCollection<string> said, string id, Action<string> line, Action tick)
    {
        while (!said.IsCompleted)
        {
            if (said.TryTake(out var l, 500))
            {
                if (l.StartsWith("line ")) line(l[5..]);
                else if (l.StartsWith($"done {id} ") && int.TryParse(l[(id.Length + 6)..], out int code)) return code;
            }
            tick();
        }
        line("The admin part stopped before this app was finished.");
        return Declined;
    }

    /// <summary>The admin copy: args are the pipe's name and the apps.</summary>
    public static int Work(string[] args)
    {
        if (args.Length < 2) return 2;
        // the pipe is told nothing about who we are (no impersonation)
        using var pipe = new NamedPipeClientStream(".", args[0], PipeDirection.Out, PipeOptions.None, TokenImpersonationLevel.Anonymous);
        pipe.Connect(10_000);
        using var w = new StreamWriter(pipe, new UTF8Encoding(false)) { AutoFlush = true };
        var gate = new object();
        void Say(string s) { lock (gate) w.WriteLine(s.ReplaceLineEndings(" ")); }
        string exe = WingetPath();
        foreach (string id in args.Skip(1))
        {
            int code;
            if (!Updates.Allowed(id)) { Say($"done {id.Replace(' ', '_')} {Declined}"); continue; }
            bool gone = false;
            void Tell(string l) { try { Say("line " + l); } catch (IOException) { gone = true; } }
            try { code = Updates.RunWinget(exe, Updates.UpgradeArgs(id), Tell, () => { }); }
            catch (Exception e) { Tell(e.Message); code = -1; }
            if (gone) return 1;                                  // the helper has gone: nobody is watching any more
            try { Say($"done {id} {code}"); } catch (IOException) { return 1; }
        }
        return 0;
    }

    /// <summary>winget inside its package folder, which only Windows can write to. The usual path is in the user's own
    /// profile, where any program could put something else in its place.</summary>
    static string WingetPath()
    {
        const string family = "Microsoft.DesktopAppInstaller_8wekyb3d8bbwe";
        uint count = 0, len = 0;
        GetPackagesByPackageFamily(family, ref count, null, ref len, null);
        if (count == 0) throw new Exception("winget isn't installed");
        var names = new IntPtr[count];
        var buf = new char[len];
        var pin = GCHandle.Alloc(buf, GCHandleType.Pinned);      // names point into it
        try
        {
            if (GetPackagesByPackageFamily(family, ref count, names, ref len, buf) != 0) throw new Exception("winget can't be found");
            foreach (var n in names)
            {
                uint size = 1024;
                var path = new StringBuilder((int)size);
                if (GetPackagePathByFullName(Marshal.PtrToStringUni(n)!, ref size, path) != 0) continue;
                string exe = Path.Combine(path.ToString(), "winget.exe");
                if (File.Exists(exe)) return exe;
            }
        }
        finally { pin.Free(); }
        throw new Exception("winget can't be found");
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    static extern int GetPackagesByPackageFamily(string family, ref uint count, [Out] IntPtr[]? names, ref uint length, [Out] char[]? buffer);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    static extern int GetPackagePathByFullName(string name, ref uint length, StringBuilder path);
}

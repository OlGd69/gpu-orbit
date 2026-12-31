using System.Collections;
using System.ComponentModel;
using System.Diagnostics;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32.SafeHandles;

namespace GpuOrbit;

/// <summary>
/// The buttons with "Run as admin": Windows asks once, as one is added, and not at every click.
/// What was approved is a copy of the script under Program Files, which programs of the user can't change; changing the original
/// changes nothing until it is approved again. A task (made with the first of them) runs those copies and nothing else. Any
/// program of the user can press such a button, but not choose what it does.
/// The task runs as Windows itself and starts the script as the user with admin rights, with an environment made here: started as
/// the user directly it would take over the user's own variables, and with those any program could get itself loaded into it.
/// </summary>
static unsafe class AdminScripts
{
    public const string Switch = "--keep-script", TaskSwitch = "--run-script-task", TaskName = "GPU Orbit Scripts", PipeName = "gpu-orbit-scripts";
    public static string Safe = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "GPU Orbit");
    static string Home => Path.Combine(Safe, "scripts");       // one folder for each user, named by their SID
    static string Runner => Path.Combine(Safe, "RunScript.exe");
    public static Func<bool> StartTask = () => Share.Start(TaskName) || WidgetUpdate.Schtasks("/run", TaskName);
    static string Me => WindowsIdentity.GetCurrent().User!.Value;
    static string Sha(byte[] b) => Convert.ToHexString(SHA256.HashData(b));
    static string? Copy(string sid, string id) => Scripts.WithAdmin.Select(x => Path.Combine(Home, sid, id + x)).FirstOrDefault(File.Exists);

    // ---------------- the helper's side ----------------

    /// <summary>This very content is the approved one.</summary>
    public static bool Has(Scripts.Button b, byte[] content)
    {
        try { return File.Exists(Runner) && Copy(Me, b.Id) is { } f && Path.GetExtension(f).Equals(Path.GetExtension(b.Path), StringComparison.OrdinalIgnoreCase) && File.ReadAllBytes(f).AsSpan().SequenceEqual(content); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
    }

    /// <summary>Asks Windows. "": it is there now.</summary>
    public static string Protect(Scripts.Button b, byte[] content)
    {
        using (var me = WindowsIdentity.GetCurrent())
            if (Elevation(me.Token) == 1 && !new WindowsPrincipal(me).IsInRole(WindowsBuiltInRole.Administrator)) return "Needs an administrator account";
        var si = new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute = true, Verb = "runas", WindowStyle = ProcessWindowStyle.Hidden };
        foreach (string a in new[] { Switch, b.Id, Sha(content), Me, b.Path }) si.ArgumentList.Add(a);
        try { using var p = Process.Start(si); p?.WaitForExit(30_000); }
        catch (Win32Exception e) when (e.NativeErrorCode == 1223) { return "Not approved"; }
        return Has(b, content) ? "" : "Couldn\u2019t add it";
    }

    public static void Forget(string id)
    {
        if (Copy(Me, id) == null) return;
        try { int code = Ask("drop " + id).Wait(_ => { }); if (code != 0) Log.Warn($"scripts: the approved copy of {id} is still there ({code})"); }
        catch (Exception e) { Log.Warn("scripts: " + e.Message); }
    }

    public static Scripts.Run Start(string id) => Ask("run " + id);

    static readonly object asking = new();
    static Scripts.Run Ask(string what)
    {
        lock (asking)                                                  // one at a time, so that each task finds its own
        {
            var pipe = new NamedPipeServerStream(PipeName, PipeDirection.InOut, NamedPipeServerStream.MaxAllowedServerInstances, PipeTransmissionMode.Byte, PipeOptions.Asynchronous);
            try
            {
                if (!StartTask()) throw new Exception("Windows didn't start the task for admin scripts");
                using var late = new CancellationTokenSource(20_000);
                pipe.WaitForConnectionAsync(late.Token).GetAwaiter().GetResult();
                pipe.Write(Encoding.ASCII.GetBytes(what + "\n"));
            }
            catch (OperationCanceledException) { pipe.Dispose(); throw new Exception("the task for admin scripts didn't answer"); }
            catch { pipe.Dispose(); throw; }
            return new(line =>
            {
                using (pipe)
                {
                    var r = new StreamReader(pipe, new UTF8Encoding(false));
                    while (r.ReadLine() is string l)
                        if (l.StartsWith("line ")) line(l[5..]);
                        else if (l.StartsWith("done ") && int.TryParse(l[5..], out int code)) return code;
                }
                line("The admin part stopped.");
                return -1;
            }, () => pipe.Write("stop\n"u8));
        }
    }

    // ---------------- with Windows' approval ----------------

    /// <summary>args: the button, the SHA-256 of what was shown, the user's SID, the file.</summary>
    public static int Keep(string[] a)
    {
        if (a.Length != 4 || !Regex.IsMatch(a[0], "^[0-9a-f]{8}$") || !Regex.IsMatch(a[2], @"^S-1-[\d-]{3,180}$")) return 2;
        string ext = Path.GetExtension(a[3]).ToLowerInvariant();
        if (!Scripts.WithAdmin.Contains(ext) || new FileInfo(a[3]).Length > Scripts.TooBig) return 2;
        byte[] b = File.ReadAllBytes(a[3]);                            // read once: what is checked is what is written
        if (!Sha(b).Equals(a[1], StringComparison.OrdinalIgnoreCase)) return 3;
        Place(a[2], a[0], ext, b);
        PutRunner();
        Register();
        return 0;
    }

    public static void Place(string sid, string id, string ext, byte[] b)
    {
        string dir = Path.Combine(Home, sid), to = Path.Combine(dir, id + ext), tmp = to + ".tmp";
        Directory.CreateDirectory(dir);
        File.WriteAllBytes(tmp, b);
        File.Move(tmp, to, true);
        foreach (string x in Scripts.WithAdmin) if (x != ext) File.Delete(Path.Combine(dir, id + x));
    }

    static void PutRunner()
    {
        byte[] own = File.ReadAllBytes(Environment.ProcessPath!);
        if (File.Exists(Runner) && File.ReadAllBytes(Runner).AsSpan().SequenceEqual(own)) return;
        foreach (string old in Directory.GetFiles(Safe, "RunScript.*.old")) try { File.Delete(old); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        string tmp = Runner + ".tmp";
        File.WriteAllBytes(tmp, own);
        if (File.Exists(Runner)) File.Move(Runner, Path.Combine(Safe, $"RunScript.{Environment.TickCount64}.old"));     // a script may be running from it
        File.Move(tmp, Runner);
    }

    static void Register()
    {
        string xml = $@"<?xml version=""1.0"" encoding=""UTF-16""?>
<Task version=""1.2"" xmlns=""http://schemas.microsoft.com/windows/2004/02/mit/task"">
  <RegistrationInfo><Description>Runs the scripts approved for the GPU Orbit menu with admin rights, when their buttons are clicked.</Description></RegistrationInfo>
  <Principals><Principal id=""Author""><UserId>S-1-5-18</UserId><RunLevel>HighestAvailable</RunLevel></Principal></Principals>
  <Settings><MultipleInstancesPolicy>Parallel</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><ExecutionTimeLimit>PT0S</ExecutionTimeLimit></Settings>
  <Actions Context=""Author""><Exec><Command>{System.Security.SecurityElement.Escape(Runner)}</Command><Arguments>{TaskSwitch}</Arguments></Exec></Actions>
</Task>";
        dynamic s = Activator.CreateInstance(Type.GetTypeFromProgID("Schedule.Service")!)!;
        s.Connect();
        dynamic f = s.GetFolder("\\");
        f.RegisterTask(TaskName, xml, 6, "SYSTEM", null, 5);
        // administrators and Windows: everything; whoever has a script here: see it and start it
        string users = string.Concat(Directory.GetDirectories(Home).Select(Path.GetFileName).Where(x => Regex.IsMatch(x!, @"^S-1-[\d-]+$")).Select(x => $"(A;;GRGX;;;{x})"));
        f.GetTask(TaskName).SetSecurityDescriptor($"D:P(A;;FA;;;BA)(A;;FA;;;SY){users}", 0);
    }

    // ---------------- the task, as Windows itself ----------------

    /// <summary>The user at the other end of the pipe. Replaced in tests.</summary>
    public static Func<SafePipeHandle, SafeAccessTokenHandle> UserAt = pipe =>
    {
        if (!GetNamedPipeServerSessionId(pipe, out uint session) || !WTSQueryUserToken(session, out var t)) throw new Win32Exception();
        return t;
    };

    /// <summary>Whoever may start us says only which button. Which user it is comes from Windows, and what runs from that user's folder here.</summary>
    public static int WorkFromTask()
    {
        using var pipe = new NamedPipeClientStream(".", PipeName, PipeDirection.InOut, PipeOptions.Asynchronous, TokenImpersonationLevel.Anonymous);
        pipe.Connect(10_000);
        var r = new StreamReader(pipe, new UTF8Encoding(false));
        var w = new StreamWriter(pipe, new UTF8Encoding(false)) { AutoFlush = true };
        void Say(string s) { try { lock (w) w.WriteLine(s); } catch (Exception e) when (e is IOException or ObjectDisposedException) { } }
        int code = -1;
        try
        {
            using var user = UserAt(pipe.SafePipeHandle);
            string sid; using (var who = new WindowsIdentity(user.DangerousGetHandle())) sid = who.User!.Value;
            var m = Regex.Match(r.ReadLine() ?? "", "^(run|drop) ([0-9a-f]{8})$");
            if (!m.Success) throw new Exception("no such button");
            string file = Copy(sid, m.Groups[2].Value) ?? throw new Exception("This script isn't approved. Save its button again.");
            if (m.Groups[1].Value == "drop") { File.Delete(file); code = 0; }
            else
            {
                using var token = Rights(user);
                using var p = Launch(token, file, l => Say("line " + l), out var output);
                new Thread(() =>
                {
                    try { if (r.ReadLine() == "stop") p.Kill(true); }
                    catch (Exception e) when (e is IOException or ObjectDisposedException or InvalidOperationException or Win32Exception) { }
                }) { IsBackground = true }.Start();
                p.WaitForExit();
                output.Join(300);                                      // not longer: a program the script started keeps it open
                code = p.ExitCode;
            }
        }
        catch (Exception e) { Say("line " + e.Message.ReplaceLineEndings(" ")); }
        Say("done " + code);
        try { pipe.WaitForPipeDrain(); } catch (Exception e) when (e is IOException or ObjectDisposedException) { }
        return 0;
    }

    /// <summary>1: an ordinary account or no User Account Control, 2: elevated, 3: an administrator's everyday half.</summary>
    static int Elevation(IntPtr token) { int kind = 0; GetTokenInformation(token, 18, &kind, 4, out _); return kind; }

    public static Func<SafeAccessTokenHandle, SafeAccessTokenHandle> Rights = WithRights;
    /// <summary>The user's admin half.</summary>
    static SafeAccessTokenHandle WithRights(SafeAccessTokenHandle user)
    {
        IntPtr t = user.DangerousGetHandle(), linked = 0;
        if (Elevation(t) == 3 && !GetTokenInformation(t, 19, &linked, IntPtr.Size, out _)) throw new Win32Exception();
        try
        {
            if (!DuplicateTokenEx(linked != 0 ? linked : t, 0x02000000, 0, 1, 1, out var own)) throw new Win32Exception();      // MAXIMUM_ALLOWED, primary
            return own;
        }
        finally { if (linked != 0) CloseHandle(linked); }
    }

    /// <summary>The computer's own variables and what says who the user is; none that the user, or a program of theirs, has set.</summary>
    public static SortedDictionary<string, string> Environs(SafeAccessTokenHandle token)
    {
        var e = new SortedDictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        using (var k = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Control\Session Manager\Environment"))
            foreach (string n in k!.GetValueNames()) e[n] = k.GetValue(n)?.ToString() ?? "";
        foreach (DictionaryEntry v in Environment.GetEnvironmentVariables())        // what Windows works out as it starts
            if (((string)v.Key).ToUpperInvariant() is "SYSTEMROOT" or "SYSTEMDRIVE" or "PROGRAMDATA" or "ALLUSERSPROFILE" or "PUBLIC" or "PROGRAMFILES" or "PROGRAMFILES(X86)" or "PROGRAMW6432"
                or "COMMONPROGRAMFILES" or "COMMONPROGRAMFILES(X86)" or "COMMONPROGRAMW6432" or "COMPUTERNAME") e[(string)v.Key] = (string)v.Value!;
        var buf = new StringBuilder(520);
        int size = buf.Capacity;
        if (!GetUserProfileDirectoryW(token, buf, ref size)) throw new Win32Exception();
        string home = buf.ToString(), local = Path.Combine(home, @"AppData\Local"), root = Path.GetPathRoot(home)!;
        string name; using (var who = new WindowsIdentity(token.DangerousGetHandle())) name = who.Name;
        e["USERPROFILE"] = home; e["APPDATA"] = Path.Combine(home, @"AppData\Roaming"); e["LOCALAPPDATA"] = local; e["TEMP"] = e["TMP"] = Path.Combine(local, "Temp");
        e["HOMEDRIVE"] = root.TrimEnd('\\'); e["HOMEPATH"] = home[(root.Length - 1)..];
        e["USERNAME"] = name[(name.IndexOf('\\') + 1)..]; if (name.Contains('\\')) e["USERDOMAIN"] = name[..name.IndexOf('\\')];
        return e;
    }

    public static Process Launch(SafeAccessTokenHandle token, string file, Action<string> line, out Thread output)
    {
        var (exe, args) = Scripts.With(file);
        var env = new StringBuilder();
        foreach (var (k, v) in Environs(token)) env.Append(k).Append('=').Append(v).Append('\0');
        env.Append('\0');
        var from = new AnonymousPipeServerStream(PipeDirection.In, HandleInheritability.Inheritable);
        using var nul = File.OpenHandle("NUL", FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
        SetHandleInformation(nul, 1, 1);
        IntPtr wh = from.ClientSafePipeHandle.DangerousGetHandle();
        fixed (char* desk = @"winsta0\default", block = env.ToString(), cmd = $"\"{exe}\" {args}\0".ToCharArray())
        {
            // only these handles, whatever else could be passed on
            IntPtr* pass = stackalloc IntPtr[2] { wh, nul.DangerousGetHandle() };
            nint size = 0;
            InitializeProcThreadAttributeList(0, 1, 0, ref size);
            IntPtr attrs = Marshal.AllocHGlobal(size);
            try
            {
                if (!InitializeProcThreadAttributeList(attrs, 1, 0, ref size) || !UpdateProcThreadAttribute(attrs, 0, 0x20002, pass, 2 * IntPtr.Size, 0, 0)) throw new Win32Exception();
                var si = new STARTUPINFOEX { cb = sizeof(STARTUPINFOEX), desktop = desk, flags = 0x100, input = pass[1], output = wh, error = wh, attributes = attrs };
                if (!CreateProcessAsUserW(token, exe, cmd, 0, 0, true, 0x08000000 | 0x400 | 0x80000, block, Path.GetDirectoryName(file)!, &si, out var pi)) throw new Win32Exception();
                from.DisposeLocalCopyOfClientHandle();
                var p = Process.GetProcessById(pi.pid);
                _ = p.SafeHandle;                                      // ours before the other is closed, so the exit code can be had
                CloseHandle(pi.thread);
                CloseHandle(pi.process);
                output = new Thread(() =>
                {
                    try { using var r = new StreamReader(from, Scripts.Oem); while (r.ReadLine() is string l) line(l); }
                    catch (Exception e) when (e is IOException or ObjectDisposedException) { }
                }) { IsBackground = true };
                output.Start();
                return p;
            }
            finally { DeleteProcThreadAttributeList(attrs); Marshal.FreeHGlobal(attrs); }
        }
    }

    // ---------------- Windows ----------------

    [StructLayout(LayoutKind.Sequential)]
    struct STARTUPINFOEX
    {
        public int cb; public char* reserved, desktop, title; public int x, y, w, h, cx, cy, fill, flags; public short show, reserved2;
        public IntPtr reserved3, input, output, error, attributes;
    }
    [StructLayout(LayoutKind.Sequential)] struct PROCESS_INFORMATION { public IntPtr process, thread; public int pid, tid; }
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetNamedPipeServerSessionId(SafePipeHandle pipe, out uint session);
    [DllImport("wtsapi32.dll", SetLastError = true)] static extern bool WTSQueryUserToken(uint session, out SafeAccessTokenHandle token);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool GetTokenInformation(IntPtr token, int what, void* info, int size, out int got);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool DuplicateTokenEx(IntPtr token, uint access, IntPtr attributes, int level, int type, out SafeAccessTokenHandle copy);
    [DllImport("userenv.dll", SetLastError = true, CharSet = CharSet.Unicode)] static extern bool GetUserProfileDirectoryW(SafeAccessTokenHandle token, StringBuilder dir, ref int size);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool SetHandleInformation(SafeFileHandle h, uint mask, uint flags);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool InitializeProcThreadAttributeList(IntPtr list, int count, int flags, ref nint size);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool UpdateProcThreadAttribute(IntPtr list, uint flags, nint attribute, void* value, nint size, IntPtr before, IntPtr got);
    [DllImport("kernel32.dll")] static extern void DeleteProcThreadAttributeList(IntPtr list);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool CreateProcessAsUserW(SafeAccessTokenHandle token, string exe, char* cmd, IntPtr pa, IntPtr ta, bool inherit, uint flags, char* env, string dir, STARTUPINFOEX* si, out PROCESS_INFORMATION pi);
}

using System.IO.Pipes;
using System.Text;
using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>\\.\pipe\gpu-orbit. Clients (the taskbar widget, orbit.ps1 watch / send) receive JSON lines:
/// {"t":"state",...} on change, {"t":"job",...} for each animation, {"t":"snap"} on connect,
/// {"t":"reply","cmd":...,"msg":...} for commands. They send text lines (see Program.Command).</summary>
sealed class PipeServer
{
    public static readonly string Name = "gpu-orbit" + Sim.Apart;
    readonly Func<string, string> onCommand;
    readonly Func<IEnumerable<JsonObject>> onConnect;
    readonly List<Client> clients = new();
    readonly object gate = new();

    sealed class Client
    {
        public required NamedPipeServerStream Pipe;
        public readonly SemaphoreSlim WriteLock = new(1, 1);
        public int Id;
        public bool Widget;                                   // it said hello
    }
    int nextId;

    public PipeServer(Func<string, string> onCommand, Func<IEnumerable<JsonObject>> onConnect)
    {
        this.onCommand = onCommand; this.onConnect = onConnect;
    }

    /// <summary>A client went away (its menu can't still be open).</summary>
    public Action? Dropped;

    /// <summary>The taskbar widget itself is connected, not just orbit.ps1 or the setup.</summary>
    public bool WidgetThere { get { lock (gate) return clients.Any(c => c.Widget); } }

    public int ClientCount { get { lock (gate) return clients.Count; } }

    public void Start(CancellationToken ct) => _ = Task.Run(() => AcceptLoop(ct), ct);

    async Task AcceptLoop(CancellationToken ct)
    {
        while (!ct.IsCancellationRequested)
        {
            NamedPipeServerStream pipe;
            try
            {
                pipe = new NamedPipeServerStream(Name, PipeDirection.InOut, NamedPipeServerStream.MaxAllowedServerInstances,
                    PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly,
                    inBufferSize: 16384, outBufferSize: 65536);   // non-zero: writes don't wait for the reader
                await pipe.WaitForConnectionAsync(ct);
            }
            catch (OperationCanceledException) { return; }
            catch (Exception e) { Log.Error("pipe: " + e.Message); await Task.Delay(1000, ct); continue; }

            var c = new Client { Pipe = pipe, Id = Interlocked.Increment(ref nextId) };
            lock (gate) clients.Add(c);
            Log.Info($"pipe: client {c.Id} connected ({ClientCount} total)");
            _ = Task.Run(() => ReadLoop(c, ct), ct);
            foreach (var m in onConnect()) await Send(c, m);
        }
    }

    async Task ReadLoop(Client c, CancellationToken ct)
    {
        try
        {
            using var r = new StreamReader(c.Pipe, new UTF8Encoding(false), false, 1024, leaveOpen: true);
            while (!ct.IsCancellationRequested)
            {
                string? line = await r.ReadLineAsync(ct);
                if (line == null) break;
                line = line.Trim();
                if (line.Length == 0) continue;
                if (line != "ping") Log.Info($"pipe: client {c.Id}: {line}");
                if (line.StartsWith("hello ")) c.Widget = true;
                string msg;
                try { msg = onCommand(line); }
                catch (Exception e) { msg = "error: " + e.Message; Log.Error($"command '{line}': {e}"); }
                await Send(c, new JsonObject { ["t"] = "reply", ["cmd"] = line, ["msg"] = msg });
            }
        }
        catch (Exception e) when (e is IOException or ObjectDisposedException or OperationCanceledException) { }
        Drop(c);
    }

    void Drop(Client c)
    {
        bool removed;
        lock (gate) removed = clients.Remove(c);
        if (!removed) return;
        try { c.Pipe.Dispose(); } catch { }
        Log.Info($"pipe: client {c.Id} disconnected");
        Dropped?.Invoke();
    }

    async Task Send(Client c, JsonObject m)
    {
        byte[] data = Encoding.UTF8.GetBytes(m.ToJsonString() + "\n");
        await c.WriteLock.WaitAsync();
        try
        {
            using var cts = new CancellationTokenSource(2000);     // a stuck client never blocks the helper
            await c.Pipe.WriteAsync(data, cts.Token);
            await c.Pipe.FlushAsync(cts.Token);
        }
        catch { Drop(c); }
        finally { c.WriteLock.Release(); }
    }

    public void Broadcast(JsonObject m)
    {
        Client[] list;
        lock (gate) list = clients.ToArray();
        foreach (var c in list) _ = Send(c, (JsonObject)m.DeepClone());
    }
}

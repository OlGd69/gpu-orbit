using System.Text.Json;
using System.Text.Json.Nodes;

namespace GpuOrbit;

/// <summary>
/// Orbit on both systems of a dual boot. Our setup leaves dual-boot-windows.json next to our log ("state": "installed", and "wants": Orbit
/// is to go on Linux too); Share passes it on, and brings what Linux says about itself. While Orbit is wanted there and isn't
/// installed, the menu offers the restart. The settings' "Dual boot" row says how it stands and opens the setup's page; once Orbit is on
/// both, it is the switch for sharing.
/// </summary>
static class DualBoot
{
    public static string Dir = Log.Dir;                              // replaced in tests
    static volatile bool wanted;
    static volatile JsonObject? note;
    static string said = "";
    /// <summary>For Share: our note's part.</summary>
    public static (string state, bool wants, string orbit) Ours => note is { } n ? (Text(n, "state"), Is(n, "wants"), Text(n, "orbit")) : ("installed", false, "");

    /// <summary>At the start, when the setup is done, and when Linux's part has come.</summary>
    public static void Look()
    {
        JsonObject? us = note = Read(), them = Share.Known;
        wanted = us != null && Is(us, "wants") && Text(us, "state") == "installed" && (them == null || Text(them, "state") != "installed");
        string now = us == null ? "" : $"dual boot: Windows {Text(us, "state")}, Linux {(them == null ? "no note" : Text(them, "state"))}{(wanted ? ", to be installed there" : "")}";
        if (now != said) Log.Info(now);
        said = now;
    }

    /// <summary>Is there something to restart for?</summary>
    public static bool Wanted => wanted && !Sim.On;

    /// <summary>Whether the charge limit and battery history go to Linux and come from there: as chosen in the setup. Without its note
    /// (from before the setup, or put in by orbit.ps1) as it was.</summary>
    public static bool Sharing(Store? s) => note is { } n ? Is(n, "wants") : s?.LinuxSync == true;

    /// <summary>Switched off, but the way to Linux is there: it still hears that Orbit is here, and nothing else.</summary>
    public static bool Quiet => note is { } n && Text(n, "state") == "installed" && !Is(n, "wants") && Share.There;

    /// <summary>The settings' switch, once Orbit is on both. False: the setup has to do it (its task isn't there), or the note can't be written.</summary>
    public static bool Want(bool on)
    {
        if (Sim.On || !Share.There || Read() is not { } n || Text(n, "state") != "installed") return false;
        n["wants"] = on;
        string to = Path.Combine(Dir, "dual-boot-windows.json");
        try { File.WriteAllText(to + ".tmp", n.ToJsonString() + "\n"); File.Move(to + ".tmp", to, true); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Log.Warn("dual boot: " + e.Message); return false; }
        Log.Info("dual boot: sharing with Linux " + (on ? "on" : "off"));
        Look();
        return true;
    }

    public static Func<bool> LinuxHere = OrbitShared.LinuxDisk.There;        // replaced in tests
    static bool? here;
    /// <summary>For the settings. On both: connected | off | away (Linux has switched it off). Else next (not on Linux yet) | begun (there,
    /// not here) | no, "" when this PC has no Linux.</summary>
    public static string Row
    {
        get
        {
            if (Sim.On) return "";
            string them = Share.Known is { } k ? Text(k, "state") : "";
            if (note is { } n)
            {
                if (Quiet && (them != "" ? them : Text(n, "linux")) == "installed") return "off";
                if (Is(n, "wants") && Text(n, "state") == "installed") return them != "installed" ? "next" : Is(Share.Known!, "wants") ? "connected" : "away";
                if (them == "") them = Text(n, "linux");                     // what the setup saw there
            }
            return them != "" ? "begun" : (here ??= LinuxHere()) ? "no" : "";
        }
    }

    static JsonObject? Read()
    {
        try { return JsonNode.Parse(File.ReadAllText(Path.Combine(Dir, "dual-boot-windows.json"))) as JsonObject; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { return null; }
    }
    static string Text(JsonObject j, string name) => j[name] is JsonValue v && v.TryGetValue(out string? s) ? s : "";
    static bool Is(JsonObject j, string name) => j[name] is JsonValue v && v.TryGetValue(out bool b) && b;
}

/// <summary>What kind of build this is (-p:OrbitChannel, see Channels in orbit.ps1): "" for everyone, "beta", or "dev", built from the source
/// tree. It decides where new versions come from: GitHub's latest release, its pre-releases too, or `orbit.ps1 widget`.</summary>
static class Channel
{
    public static readonly string Kind = typeof(Channel).Assembly.GetCustomAttributes(typeof(System.Reflection.AssemblyMetadataAttribute), false)
        .OfType<System.Reflection.AssemblyMetadataAttribute>().FirstOrDefault(a => a.Key == "OrbitChannel")?.Value is string k ? k == "release" ? "" : k : "dev";
    public static bool Dev => Kind == "dev";
    public static bool Beta => Kind == "beta";
    public static string Name => Dev ? "Orbit Dev" : Beta ? "Orbit Beta" : "Orbit";
}

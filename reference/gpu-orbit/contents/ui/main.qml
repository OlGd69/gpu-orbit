// GPU Orbit — GPU mode + power profile indicator for ASUS hybrid laptops.
// Reads G-Helper config + sysfs (dGPU power from runtime_status; supergfxctl only as a fallback for mode) and
// /sys/firmware/acpi/platform_profile (Silent/Balanced/Turbo) once a second.

import QtQuick
import QtQuick.Layouts
import QtQuick.Shapes
import QtQuick.Window
import Qt5Compat.GraphicalEffects
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.plasma5support as P5Support
import org.kde.kirigami as Kirigami
import org.kde.taskmanager as TaskManager
import "Lang.js" as Lang
import "Smart.js" as Smart

PlasmoidItem {
    id: root

    preferredRepresentation: fullRepresentation
    switchWidth: 0
    switchHeight: 0
    Plasmoid.backgroundHints: PlasmaCore.Types.NoBackground

    // ---------- live state ----------
    property string mode: "hybrid"      // running mode: eco | hybrid | ultimate
    property string pending: ""         // mode queued for reboot/logout, "" if none
    property bool dgpuAwake: false
    property int profile: 1             // 0 silent, 1 balanced, 2 turbo
    property bool ready: false
    readonly property string uiFont: Plasmoid.configuration.font || "Google Sans Flex"     // label + menu (the settings card's Font)
    readonly property int uiWeight: Plasmoid.configuration.fontWeight || 500
    // ---------- language (Lang.js): chosen in the setup or the settings card, kept by the helper ----------
    property string langPick: ""             // "" the same as the system
    readonly property int lang: { const n = Lang.of(langPick); return n >= 0 ? n : Math.max(0, Lang.of(Qt.locale().uiLanguages[0] || Qt.locale().name)) }
    function tr(s) { return Lang.tr(s, lang) }
    function pct(v) { return Lang.pct(v, lang) }
    // what the helper knows about this laptop and the choices it keeps (laptop.py): the settings card's Features and Services
    property var device: ({})
    function deviceIn(d) {
        device = d
        if (d.prefs && d.prefs.language !== undefined && d.prefs.language !== langPick) langPick = d.prefs.language
        lookIn(d.look)
    }
    // The widget's own settings on every desktop (desks.py): each says its own to the helper, and takes over the shared
    // one while that is on (device.look). A change made here goes out before anything else comes in.
    readonly property string lookNow: {
        const c = Plasmoid.configuration
        return lookText({ menuLayout: c.menuLayout, font: c.font, fontWeight: c.fontWeight, addedFonts: c.addedFonts,
                          keyboardSync: kbSync, dgpuKeyboard: c.dgpuKeyboard, scheme: c.scheme })
    }
    property string lookSent: ""         // what the helper knows of this one ("" until its first record)
    property double lookAt: 0
    onLookNowChanged: lookT.restart()
    Timer { id: lookT; interval: 400; onTriggered: if (root.lookSent !== "" && root.lookSent !== root.lookNow) root.lookOut() }
    function lookText(v) {
        return JSON.stringify([v.menuLayout || "", v.font, v.fontWeight, Array.from(v.addedFonts || []), !!v.keyboardSync, !!v.dgpuKeyboard, v.scheme || ""])
    }
    function lookOut() {
        const t = lookNow, v = JSON.parse(t), x = new XMLHttpRequest()
        lookAt = Date.now()
        x.onreadystatechange = () => { if (x.readyState === XMLHttpRequest.DONE && x.status === 200 && root) root.lookSent = t }
        x.open("GET", hubUrl + "/look?v=" + encodeURIComponent(JSON.stringify(
            { menuLayout: v[0], font: v[1], fontWeight: v[2], addedFonts: v[3], keyboardSync: v[4], dgpuKeyboard: v[5], scheme: v[6] })))
        x.send()
    }
    function lookIn(theirs) {
        if (lookSent !== "" && lookSent !== lookNow || !theirs && lookSent === "") { if (Date.now() - lookAt > 3000) lookOut(); return }
        if (!theirs || Date.now() - lookAt < 3000) return
        const t = lookText(theirs), c = Plasmoid.configuration
        if (t !== lookNow) {
            console.warn("GPU Orbit: the look shared by the desktops")
            const had = c.addedFonts || []
            for (const f of (theirs.addedFonts || [])) if (had.indexOf(f) < 0) loadFont(f)
            c.addedFonts = theirs.addedFonts
            c.font = theirs.font; c.fontWeight = theirs.fontWeight
            c.dgpuKeyboard = theirs.dgpuKeyboard
            c.scheme = theirs.scheme || ""
            if (kbSync !== theirs.keyboardSync) setKeyboardSync(theirs.keyboardSync)
            c.menuLayout = theirs.menuLayout
        }
        lookSent = lookNow
        if (lookNow !== t) lookSent = t         // a setting it can't hold: said back by the timer, not in a loop
    }
    // GNOME's top bar: where the button is ("start", "clock", "tray", "end"); orbit-panel tells the extension
    readonly property string topBarPlace: Plasmoid.configuration.topBarPlace || "tray"
    function setTopBarPlace(v) { Plasmoid.configuration.topBarPlace = v }
    readonly property var langCodes: Lang.codes
    readonly property var langNames: Lang.names
    // the settings card's Font: kept in this widget's own config
    function setFont(family, weight) {
        if (family) Plasmoid.configuration.font = family
        if (weight >= 100) Plasmoid.configuration.fontWeight = weight
    }
    // The colour scheme: what is on, chosen or the user's own without a colour takes one colour, with dark text in the same hue.
    // It is used as it is; one too dark for that text is made lighter, just enough. "" the system's accent colour.
    // The modes, profiles, bars and warnings keep their own colours.
    property string schemeTry: ""         // while one is being picked
    readonly property string schemePick: schemeTry || Plasmoid.configuration.scheme || ""
    readonly property var scheme: tonal(schemePick || (device && device.accent) || "")
    readonly property var schemes: ["#d0bcff", "#8ab4ff", "#5fdcec", "#7ee08c", "#c6ee3a", "#ffcf4d", "#ff9a5c", "#ff8fc4"]
    function setScheme(v) { Plasmoid.configuration.scheme = v }
    function tonal(seed) {
        if (!seed || seed === "#d0bcff") return { on: "#d0bcff", ink: "#381e72" }
        const lin = v => v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4)
        const enc = v => v <= 0.0031308 ? v * 12.92 : 1.055 * Math.pow(v, 1 / 2.4) - 0.055
        const q = Qt.color(seed), r = lin(q.r), g = lin(q.g), b = lin(q.b)
        const l = Math.cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b), m = Math.cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b),
              s = Math.cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b)
        const a2 = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s, b2 = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s
        const strength = Math.hypot(a2, b2), hue = Math.atan2(b2, a2)
        const tone = (L, most) => {
            for (let c = Math.min(most, strength); ; c -= 0.004) {        // as strong as the screen can show it
                const k = Math.max(0, c), x = k * Math.cos(hue), y = k * Math.sin(hue)
                const p = Math.pow(L + 0.3963377774 * x + 0.2158037573 * y, 3), t = Math.pow(L - 0.1055613458 * x - 0.0638541728 * y, 3), u = Math.pow(L - 0.0894841775 * x - 1.2914855480 * y, 3)
                const v = [4.0767416621 * p - 3.3077115913 * t + 0.2309699292 * u, -1.2684380046 * p + 2.6097574011 * t - 0.3413193965 * u, -0.0041960863 * p - 0.7034186147 * t + 1.7076147010 * u]
                if (k === 0 || v.every(n => n >= -0.0005 && n <= 1.0005)) { const w = v.map(n => enc(Math.max(0, Math.min(1, n)))); return Qt.rgba(w[0], w[1], w[2], 1).toString() }
            }
        }
        const light = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s
        return { on: light >= 0.7 ? q.toString() : tone(0.7, strength), ink: tone(0.26, 0.1) }
    }
    // a font file picked in the settings card: the helper checks it and puts it in ~/.local/share/fonts
    function importFont(url, done) {
        const x = new XMLHttpRequest()
        x.onreadystatechange = function () {
            if (x.readyState !== XMLHttpRequest.DONE) return
            let j = null
            try { j = JSON.parse(x.responseText) } catch (e) { j = { error: "Couldn\u2019t use that font" } }
            if (j.file) {                     // Plasma's font list doesn't refresh by itself: load it into this process
                loadFont(j.file)
                const v = (Plasmoid.configuration.addedFonts || []).filter(f => f !== j.file)
                Plasmoid.configuration.addedFonts = v.concat([j.file])
            }
            if (j.family) setFont(j.family, j.weight || -1)
            done(j.error || "")
        }
        x.open("GET", hubUrl + "/font?file=" + encodeURIComponent(url))
        x.send()
    }
    function loadFont(file) {
        Qt.createQmlObject('import QtQuick; FontLoader { source: "file://' + file.replace(/"/g, '') + '" }', root, "addedFont")
    }
    function panelEditMode() {
        launcher.connectSource("gdbus call --session -d org.kde.plasmashell -o /PlasmaShell -m org.freedesktop.DBus.Properties.Set org.kde.PlasmaShell editMode '<true>' # " + Date.now())
    }
    // Orbit Setup with its arguments ("--page dual", "--remove"): the package's, or the repository's in a dev copy.
    // Started as its own systemd user unit, not as the widget's child: Remove takes the widget off the panel, and
    // that would end the widget's children with it.
    function openSetup(args) {
        launcher.connectSource("sh -c 'if command -v orbit-setup >/dev/null; then s=orbit-setup; else s=\"python3 -I $HOME/dev/ASUSOrbit/linux/setup/orbit_setup.py\"; fi; "
            + "systemd-run --user --collect --quiet --unit=orbit-setup-$$ $s " + args + " || setsid -f $s " + args + "' # " + Date.now())
    }
    function startHelper() { launcher.connectSource("systemctl --user start gpu-orbit-helper.service # " + Date.now()) }
    // the settings card's Dual boot switch; the helper's next record shows the result
    function setDual(on) {
        const x = new XMLHttpRequest()
        x.open("GET", hubUrl + "/dual?wants=" + (on ? "1" : "0"))
        x.onreadystatechange = () => { if (x.readyState === 4) dual = Object.assign({}, dual, { wants: on }) }
        x.send()
    }
    function hubSet(key, value) {
        const x = new XMLHttpRequest()
        x.open("GET", hubUrl + "/set?" + encodeURIComponent(key) + "=" + encodeURIComponent(value))
        x.send()
    }
    property string muxFixTried: ""       // the disagreement we already tried to fix (gh|queued|booted)
    property bool muxFixing: false
    P5Support.DataSource {
        id: muxExec
        engine: "executable"
        connectedSources: []
        onNewData: (source, data) => {
            disconnectSource(source)
            root.muxFixing = false
            console.warn("GPU Orbit: MUX fix -> " + (data["stdout"] || "").trim())
        }
    }
    // G-Helper writes the MUX about 2 s before its config says so: a disagreement counts only once it has lasted, or a
    // fresh Ultimate would be taken straight back
    property string muxSeen: ""
    property real muxSeenAt: 0
    Timer { id: muxWaitT; interval: 3000; onTriggered: root.muxFixing = false }
    property bool ecoBlocked: false     // G-Helper's pick conflicts with the MUX the firmware will boot

    // ---------- palette ----------
    readonly property color cEco: "#f2f4f7"
    readonly property color cHybrid: "#f5d361"
    readonly property color cUltimate: "#c9b3ff"
    readonly property color cSilent: "#b5dc5a"
    readonly property color cBalanced: "#5fdcec"
    readonly property color cTurbo: "#ff5c60"
    readonly property color cBurnt: "#d18a2c"
    readonly property color cRed: "#ff453a"           // "<X> failed" warning (same as Windows)
    readonly property color cDrain: "#f09a48"         // power bar while discharging

    // Keyboard LEDs need punchier colours than the screen palette
    function ledMode(m) { return m === "eco" ? "ffffff" : m === "ultimate" ? "8a4dff" : "ffc400" }
    function ledProfile(p) { return p === 0 ? "9cff2e" : p === 2 ? "ff1a1a" : "00e5ff" }
    readonly property string ledBurnt: "ff7a00"
    function codePath(f) { return Qt.resolvedUrl("../code/" + f).toString().replace("file://", "") }
    function kbd(args) {
        if (!kbSync || !leads || !device || device.lights === undefined) return
        if (device && device.lights === false) return      // one fixed colour or set by firmware: nothing to animate
        // GPU_ORBIT_T0: when the panel animation started, so the keyboard runs on the same clock
        launcher.connectSource("GPU_ORBIT_T0=" + Date.now() + " setsid -f python3 '" + codePath("kbd.py") + "' " + args + " >/dev/null 2>&1")
    }
    function openHelper() { launcher.connectSource("sh '" + codePath("open-helper.sh") + "'") }
    // Reboot from the menu's Pending actions bar, after its own tick / cross confirmation: Plasma ends the
    // session the normal way (apps get to close, like its Restart button) and reboots
    function reboot() {
        console.warn("GPU Orbit: reboot requested from the menu (pending " + pending + ")")
        launcher.connectSource("qdbus-qt6 org.kde.Shutdown /Shutdown logoutAndReboot # " + Date.now())
    }
    // ---------- Eco when the dGPU driver is in use (G-Helper's logout / reboot flow) ----------
    // G-Helper schedules Eco for the next boot (its boot script applies it before anything holds the
    // driver). It refuses for the rest of a boot once MUX=0 was written in it, even after our MUX write-back
    // put it back to 1: then eco.py unlatch clears that one key, restarts G-Helper and re-sends Eco.
    // Once scheduled, the menu offers Log out (gpu-orbit-eco-logout.service applies
    // it after the session ends) or Reboot.
    property bool ecoRefused: false
    property bool ecoFixable: false
    property bool ecoFixRunning: false
    property bool ecoFixTried: false
    property bool ecoFixFailed: false
    property bool muxLatch: false                // Ultimate was picked in this boot (G-Helper's own note of it)
    property string ecoLogoutWhy: "unit"         // "ok", or why a logout can't apply Eco (state.sh)
    readonly property bool ecoLogoutReady: ecoLogoutWhy === "ok"
    readonly property string ecoLogoutWhyText: ({ unit: "not installed", script: "script missing",
        helper: "G-Helper's gpu-helper missing", ultimate: "booted in Ultimate",
        block: "G-Helper's Eco block missing" })[ecoLogoutWhy] || ecoLogoutWhy
    property string ecoLastFail: ""
    property real ecoLeftAt: 0                   // when the widget last saw Eco end (live Eco -> Hybrid)
    property string nextCand: "-"                // an Eco queue/cancel waiting to hold (handle())
    property real nextCandAt: 0
    property bool nextCandSilent: false              // the last logout attempt's failure, this boot
    // the logout unit's result ("<epoch> ok" / "<epoch> fail <reason>"), played once: a failure gets the red
    // "Eco failed" and its cross, like a failed switch; success shows as Eco arriving
    function ecoResultSeen(r) {
        if (!r || r === Plasmoid.configuration.ecoResultSeen) return
        const first = Plasmoid.configuration.ecoResultSeen === "" && !ready
        Plasmoid.configuration.ecoResultSeen = r
        const m = r.match(/^\d+ (ok|fail)\s*(.*)$/)
        if (!m) return
        console.warn("GPU Orbit: eco logout result: " + r)
        if (m[1] === "fail") {
            ecoLastFail = m[2]
            if (!first || Date.now() / 1000 - parseInt(r) < 600)
                play({ kind: "failed", text: "Eco failed", kbd: "once ff1a1a" })
        } else ecoLastFail = ""
    }
    P5Support.DataSource {
        id: ecoExec
        engine: "executable"
        connectedSources: []
        onNewData: (source, data) => {
            disconnectSource(source)
            let j = null
            try { j = JSON.parse(data["stdout"]) } catch (e) { j = { ok: false, why: "no answer" } }
            console.warn("GPU Orbit: eco " + (source.indexOf(" logout") >= 0 ? "logout" : "unlatch") + " -> " + JSON.stringify(j))
            if (source.indexOf("' eco ") >= 0) {
                root.ecoFixRunning = false
                if (!j.ok && root.reqGpu === "eco") root.reqGpuAt = 0            // "Eco failed", now
            } else if (source.indexOf(" unlatch") >= 0) {
                root.ecoFixRunning = false
                root.ecoFixFailed = !j.ok
            } else if (!j.ok) root.play({ kind: "failed", text: "Eco logout failed", kbd: "once ff1a1a" })
        }
    }
    function runEcoFix(manual) {
        if (ecoFixRunning) return
        ecoFixRunning = true; ecoFixTried = true; ecoFixFailed = false
        ecoExec.connectSource("python3 '" + codePath("eco.py") + "' unlatch # " + Date.now())
    }
    function ecoLogout() { ecoExec.connectSource("python3 '" + codePath("eco.py") + "' logout # " + Date.now()) }
    function ecoSeen(refused, fixable) {
        ecoRefused = refused; ecoFixable = fixable
        if (!refused) { ecoFixTried = false; ecoFixFailed = false; return }
        if (fixable && !ecoFixRunning && !ecoFixTried && ready) {
            console.warn("GPU Orbit: G-Helper refused Eco (MUX=0 latch, MUX goes back to 1): clearing its latch")
            runEcoFix(false)
        }
    }

    function openBauh() { launcher.connectSource("setsid -f bauh >/dev/null 2>&1 # " + Date.now()) }
    function openUpdateLog() { launcher.connectSource("setsid -f xdg-open \"$HOME/.cache/gpu-orbit/updates.log\" >/dev/null 2>&1 # " + Date.now()) }

    // ---------- software updates (updates.py; the menu's Updates tile) ----------
    // Counts every 30 min (and 1 min after login); while an update runs, its progress every second.
    // runUpdates() starts updates.py run as a transient user unit (outlives a plasmashell restart, ends
    // when done). System updates go through pkexec + the snapper-wrapped dnf, so polkit asks first: Gaze
    // looks for a face, then the password. The widget shows "Verifying" until polkit lets dnf in.
    property var updates: ({ system: 0, security: 0, flatpak: 0, apps: 0, held: [], erase: [], checked: 0, error: [] })
    property bool updChecking: false              // a check is running (the tile says so after a click)
    property bool updClickCheck: false            // that check came from a click: the tile shows "Checking"
    onUpdCheckingChanged: if (!updChecking) updClickCheck = false
    property var updProg: ({ phase: "idle" })
    property bool updRunning: false
    property bool updStarting: false              // asked to start, no progress file yet
    property bool updReboot: false                // the last update wants a reboot
    property string updLastPhase: "idle"
    readonly property bool updAuth: (updStarting || updRunning) && updProg.phase === "auth"
    property bool adminAuth: false                // the same for one of the user's own buttons (AddButton)
    function askingAdmin() { adminAuth = true; play({ kind: "authwait" }) }
    readonly property int updTotal: updates.system + updates.flatpak
    P5Support.DataSource {
        id: updExec
        engine: "executable"
        connectedSources: []
        onNewData: (source, data) => {
            disconnectSource(source)
            let j = null
            try { j = JSON.parse(data["stdout"]) } catch (e) {
                if (source.indexOf(" check") >= 0) { root.updChecking = false; root.updates = Object.assign({}, root.updates, { error: ["system"] }) }
                return
            }
            if (source.indexOf(" status") >= 0) root.updStatus(j)
            else if (source.indexOf(" outside") >= 0) root.updOutside(j)
            else if (j && j.checked !== undefined) {
                // a click's "Checking" stays up long enough to read (and pulse) even when dnf answers at once
                const left = 1600 - (Date.now() - root.updCheckAt)
                if (left > 0) { updCheckEnd.interval = left; updCheckEnd.restart() } else root.updChecking = false
                j.held = j.held || []; j.erase = j.erase || []
                root.updates = j
                console.warn("GPU Orbit: updates " + data["stdout"].trim())
                if (root.updOutDone) {
                    root.updOutDone = false
                    if (j.system < root.updOutFrom && !(j.error || []).length) root.play({ kind: "updated" })
                }
            }
        }
    }
    // force: refresh the repo metadata first (the tile's click); otherwise at most every 6 h
    property real updCheckAt: 0
    // ---------- the widget's own update (updates.py widget, offered by the helper) ----------
    property string widgetHave: ""
    property string widgetNew: ""                // a newer build in the repo clone, or ""
    property bool widgetUpdating: false
    function widgetIn(w) {
        widgetHave = w.have || ""
        widgetNew = w.new || ""
        const r = w.result
        widgetRelease = !!w.release
        if (!r || !r.result || r.result === "installing" || r.result === "downloading") return
        const key = r.t + " " + r.result
        if (key === Plasmoid.configuration.widgetResultSeen) return
        Plasmoid.configuration.widgetResultSeen = key
        widgetUpdating = false
        if (Date.now() / 1000 - r.t > 300) return          // an old result: nothing to play
        console.warn("GPU Orbit: widget update " + r.from + " -> " + r.to + ": " + r.result + " " + (r.why || ""))
        if (r.result === "ok") play({ kind: "updated" })
        else if (r.result !== "cancelled" && r.result !== "downloading")
            play({ kind: "failed", text: w.release ? "Orbit update failed" : "Widget update failed", kbd: "once ff1a1a" })
    }
    property bool widgetRelease: false           // the offer is a GitHub release (packaged builds), not the repo clone's
    function updateWidget() {
        if (!widgetNew || widgetUpdating) return
        widgetUpdating = true
        console.warn("GPU Orbit: widget update to " + widgetNew)
        launcher.connectSource("systemd-run --user --quiet --collect --unit=gpu-orbit-widget-" + Date.now()
            + " python3 '" + codePath(widgetRelease ? "releases.py" : "updates.py") + "' " + (widgetRelease ? "update" : "widget"))
    }
    property var updCheckProg: null              // {frac, step} while updates.py checks (via the helper)
    Timer { id: updCheckEnd; onTriggered: root.updChecking = false }
    function checkUpdates(force) {
        if (updRunning || updChecking) return
        updChecking = true
        updCheckAt = Date.now()
        updExec.connectSource("python3 '" + codePath("updates.py") + "' check" + (force ? " refresh" : "") + " # " + Date.now())
    }
    // Where the system's own updater installs (not dnf): once Orbit has opened it, the tile follows it (updates.py outside),
    // for two hours at most: "Updating" while it works, and a new count each time it has changed something
    property bool updOutBusy: false
    property bool updOutDone: false               // it has finished: the count under way says whether it installed anything
    property int updOutFrom: 0
    property real updOutStamp: -1
    property real updOutSince: 0
    function openUpdater() {
        launcher.connectSource("python3 '" + codePath("updates.py") + "' open # " + Date.now())
        updOutStamp = -1; updOutSince = Date.now(); updOutFrom = updates.system
    }
    Timer { interval: 2000; repeat: true; running: root.updOutSince > 0; triggeredOnStart: true
            onTriggered: updExec.connectSource("python3 '" + root.codePath("updates.py") + "' outside # " + Date.now()) }
    function updOutside(j) {
        if (updOutSince === 0) return
        if (updOutStamp < 0) updOutStamp = j.stamp
        if (j.busy) {
            if (!updOutBusy) { updOutBusy = true; play({ kind: "updating" }) }
            return
        }
        // quiet, and nothing changed for 6 s (it works in several goes)
        if (j.stamp !== updOutStamp && Date.now() / 1000 - j.stamp > 6 && !updChecking) {
            updOutStamp = j.stamp; updOutBusy = false; updOutDone = true
            if (j.reboot) updReboot = true
            checkUpdates()
        } else if (j.stamp === updOutStamp) updOutBusy = false
        if (Date.now() - updOutSince > 2 * 3600000) updOutSince = 0
    }
    function openUpdateDetails() { launcher.connectSource("setsid -f xdg-open \"$HOME/.cache/gpu-orbit/updates-check.txt\" >/dev/null 2>&1 # " + Date.now()) }
    // on their own only with "App updates" on (the settings card); a click on the tile still checks
    readonly property bool appUpdates: !device.prefs || device.prefs.appUpdates !== false
    Timer { interval: 60000; running: true; onTriggered: if (root.appUpdates) root.checkUpdates() }
    Timer { interval: 30 * 60000; running: true; repeat: true; onTriggered: if (root.appUpdates) root.checkUpdates() }
    Timer { id: updPoll; interval: 1000; repeat: true; running: root.updRunning || root.updStarting
            onTriggered: updExec.connectSource("python3 '" + root.codePath("updates.py") + "' status # " + Date.now()) }
    Timer { id: updStartT; interval: 120000; onTriggered: if (root.updStarting) { root.updStarting = false; root.updRunning = false } }
    // erase: you approved the removals a conflict needs (dnf --allowerasing)
    function runUpdates(erase) {
        if (updRunning || updStarting || updTotal === 0) return
        console.warn("GPU Orbit: updates started (system " + updates.system + ", flatpak " + updates.flatpak + ")")
        updStarting = true; updRunning = true; updReboot = false
        // Flatpaks alone need no sign-in: straight to updating, not "Verifying"
        const first = updates.system > 0 ? "auth" : "flatpak"
        updProg = { phase: first, frac: 0, done: 0, total: 0, system: updates.system, flatpak: updates.flatpak }
        updLastPhase = first
        updStartT.restart()
        launcher.connectSource("rm -f \"$XDG_RUNTIME_DIR/gpu-orbit/updates.json\"; systemd-run --user --quiet --collect "
            + "--unit=gpu-orbit-updates-" + Date.now() + " python3 '" + codePath("updates.py") + "' run" + (erase ? " erase" : ""))
        if (updates.system > 0) play({ kind: "authwait" })
        else play({ kind: "updating" })
    }
    // akmods' nested dnf waiting for ours (updates.py status "stuck"): a red item offers Unstick
    function unstickUpdate(st) {
        if (!st) return
        console.warn("GPU Orbit: unstick update: nested dnf " + st.pid + ", akmods for " + st.kver)
        launcher.connectSource("systemd-run --user --quiet --collect --unit=gpu-orbit-unstick-" + Date.now()
            + " python3 '" + codePath("updates.py") + "' unstick " + parseInt(st.pid) + " '" + st.kver + "'")
    }
    function updStatus(j) {
        if (!j || !j.phase) return
        const st = j.stuck || null
        flag("updstuck", !!st, { type: "update", text: "Update stuck: NVIDIA module install", ask: "Unstick?",
                                 run: () => root.unstickUpdate(root.updProg.stuck) })
        if (j.phase === "idle") return                 // not written yet
        if (!updRunning && !updStarting && j.phase !== "done" && j.phase !== "failed" && j.phase !== "cancelled" && j.phase !== "approval"
            && (Date.now() / 1000 - (j.t || 0) < 600 || j.stuck)) { updRunning = true; updLastPhase = j.phase }   // running across a restart
        if (!updRunning && !updStarting) { if (j.phase === "done" && j.reboot) updReboot = true; return }
        updStarting = false; updStartT.stop()
        updProg = j
        const was = updLastPhase
        updLastPhase = j.phase
        if (was === j.phase) return
        console.warn("GPU Orbit: updates " + was + " -> " + j.phase)
        if (was === "auth" && (j.phase === "system" || j.phase === "flatpak")) play({ kind: "updating" })
        if (j.phase === "done" || j.phase === "failed" || j.phase === "cancelled" || j.phase === "approval") {
            updRunning = false
            if (j.phase === "done") { updReboot = !!j.reboot; play(j.nothing ? { kind: "charger", text: "No updates yet" } : { kind: "updated" }) }
            else if (j.phase === "cancelled") play({ kind: "cancel" })
            else if (j.phase === "approval") play({ kind: "charger", text: "Update needs approval" })
            else play({ kind: "failed", text: (j.error === "flatpak" ? "Flatpak" : "System") + " updates failed", kbd: "once ff1a1a" })
            checkUpdates()
        }
    }
    Timer { interval: 3000; running: true; onTriggered: updExec.connectSource("python3 '" + root.codePath("updates.py") + "' status # boot") }

    function openPowerSettings() { launcher.connectSource("bash '" + codePath("open-power.sh") + "' # " + Date.now()) }

    // ---------- copies on other screens ----------
    // Which copies are on show is the settings card's Position (panels.py puts them there):
    //   ""      Manual: every one, wherever it was put
    //   smart   one of them (Smart.js): the primary screen's, or the next screen's while a full-screen app covers it
    //   top ... all   those in the panels at that edge, or all
    // In Plasma's edit mode every copy shows, so it can be moved or removed.
    // The helper names the one that leads (helper.py, copy): only it drives the keyboard. Without the helper: the home copy.
    readonly property string copyId: Plasmoid.id > 0 ? String(Plasmoid.id).padStart(8, "0") : "x" + Math.random().toString(36).slice(2, 12)
    readonly property string edge: ({ 3: "top", 4: "bottom", 5: "left", 6: "right" })[Plasmoid.location] || ""
    readonly property int myScreen: Plasmoid.containment ? Plasmoid.containment.screen : 0
    property var copies: null            // {lead, n} from the helper
    readonly property bool leads: hubOk && copies && copies.lead ? copies.lead === copyId : homeCopy
    readonly property int copyCount: hubOk && copies ? copies.n : 1
    // Position's choices are about Plasma's panels: elsewhere (orbit-panel, no applet id) the one copy just shows
    readonly property bool inPlasma: Plasmoid.id > 0
    readonly property string panelsMode: inPlasma && hubOk && device && device.prefs && device.prefs.panels !== "manual" ? device.prefs.panels || "" : ""
    readonly property bool smart: panelsMode.split("-")[0] === "smart"
    // Smart's primary screen: the one picked in the settings card while it is connected, else Plasma's own (screen 0)
    property string screenName: ""
    readonly property string primary: {
        const p = inPlasma && hubOk && device && device.prefs ? device.prefs.screen || "" : ""
        return p !== "" && Array.from(Qt.application.screens).some(s => s.name === p) ? p : ""
    }
    onPrimaryChanged: checkFullscreen()
    readonly property bool panelsEditing: !!(Plasmoid.containment && Plasmoid.containment.corona && Plasmoid.containment.corona.editMode)
    onPanelsModeChanged: checkFullscreen()
    // A copy put in or taken out by hand (Plasma's edit mode, or its menu): the choice follows what is there now
    onPanelsEditingChanged: { checkFullscreen(); if (!panelsEditing) settleT.restart() }
    readonly property string copiesKey: JSON.stringify((copies && copies.all) || [])
    onCopiesKeyChanged: { checkFullscreen(); settleT.restart() }
    Timer {
        id: settleT; interval: 2500
        onTriggered: if (root.inPlasma && root.leads && !root.panelsEditing && root.panelsPick === "")
            panelExec.connectSource("python3 '" + root.codePath("panels.py") + "' settle # " + Date.now())
    }
    // Smart on: one copy on show. Off: all of them, where they are
    function setSmart(on) { pickPanels(on ? "smart" : panelInfo.now || "manual") }
    // the panels there are, for the settings card: read when it opens Position, and again after a change
    property var panelInfo: ({})          // {edges, n}
    property string panelsPick: ""        // chosen, not applied yet: steps in a row become one change
    P5Support.DataSource {
        id: panelExec
        engine: "executable"
        connectedSources: []
        onNewData: (source, data) => {
            disconnectSource(source)
            let j = {}
            try { j = JSON.parse(data["stdout"]) } catch (e) { j = { error: "no answer" } }
            if (j.error) console.warn("GPU Orbit: panels: " + j.error); else root.panelInfo = j
            if (j.mode !== undefined && root.panelsPick === "") root.hubSet("panels", j.mode)
            if (source.indexOf(" place ") > 0 && !placeT.running) root.placePick = ""
            if (source.indexOf(" apply ") > 0) { root.panelsPick = ""; root.panelsLeave = !!j.kept }
        }
    }
    // the choice leaves out this very copy: it goes once its menu has closed and it has folded away
    property bool panelsLeave: false
    readonly property bool menuUp: !!(menuRef && menuRef.open)
    onMenuUpChanged: if (!menuUp && panelsLeave) { checkFullscreen(); leaveT.restart() }
    Timer {
        id: leaveT; interval: 900
        onTriggered: if (root.panelsLeave && !root.menuUp) {
            root.panelsLeave = false
            launcher.connectSource("setsid -f python3 '" + root.codePath("panels.py") + "' tidy >/dev/null 2>&1 # " + Date.now())
        }
    }
    Timer { interval: 12000; running: root.homeCopy && Plasmoid.id > 0; onTriggered: if (root.leads && !root.menuUp) panelExec.connectSource("python3 '" + root.codePath("panels.py") + "' tidy # " + Date.now()) }
    function readPanels() { if (inPlasma) panelExec.connectSource("python3 '" + codePath("panels.py") + "' list # " + Date.now()) }
    // the place in the panel: Smart's one Orbit has the same on every screen (where the panel has it), else this copy's own
    readonly property var spot: (panelInfo.spots || {})[String(Plasmoid.id)] || ({ places: [], now: "" })
    property string placePick: ""
    function pickPlace(k) { placePick = k; placeT.restart() }
    Timer {
        id: placeT; interval: 900
        onTriggered: panelExec.connectSource("python3 '" + root.codePath("panels.py") + "' place " + root.placePick + " " + (root.smart ? "all" : Plasmoid.id) + " # " + Date.now())
    }
    function pickPanels(m) { panelsPick = m; panelsT.restart() }
    Timer {
        id: panelsT; interval: 1100
        onTriggered: {
            root.hubSet("panels", root.panelsPick)
            panelExec.connectSource("python3 '" + root.codePath("panels.py") + "' apply " + root.panelsPick + " " + (Plasmoid.id > 0 ? Plasmoid.id : 0) + " # " + Date.now())
        }
    }
    readonly property bool homeCopy: !Plasmoid.containment || Plasmoid.containment.screen <= 0
    property bool shown: homeCopy                 // this copy is the one on show
    // folded away: hidden for Plasma too, or the panel keeps its spacing and a strip to click there
    property bool folded: false
    onShownChanged: if (shown) folded = false
    Plasmoid.status: folded ? PlasmaCore.Types.HiddenStatus : PlasmaCore.Types.ActiveStatus
    property var coveredNow: []          // the screens a full-screen window covers
    property double goAt: 0              // no longer the one picked: when this copy goes (see Smart.stay)
    property string smartKey: ""         // what Smart was told to do, as last looked at
    TaskManager.VirtualDesktopInfo { id: desktops }
    TaskManager.TasksModel {
        id: tasks
        filterByVirtualDesktop: true
        virtualDesktop: desktops.currentDesktop
        filterByScreen: false
        filterByActivity: false
        groupMode: TaskManager.TasksModel.GroupDisabled
    }
    function checkFullscreen() {
        if (menuUp && shown) return          // not from under its own menu
        const m = panelsMode, all = (copies && copies.all) || []
        if (panelsEditing || !smart) {
            // an edge without a copy (its panel has gone) leaves them all on show
            shown = panelsEditing || m === "" || m === "all" || edge === m || !all.some(c => c[2] === m)
            return
        }
        const T = TaskManager.AbstractTasksModel, windows = []
        for (let i = 0; i < tasks.count; i++) {
            const x = tasks.index(i, 0)
            windows.push({ active: !!tasks.data(x, T.IsActive), full: !!tasks.data(x, T.IsFullScreen), min: !!tasks.data(x, T.IsMinimized), geo: tasks.data(x, T.ScreenGeometry) })
        }
        const screens = Array.from(Qt.application.screens).map(s => ({ name: s.name, x: s.virtualX, y: s.virtualY, width: s.width, height: s.height }))
        const cov = Smart.covered(windows, screens, coveredNow)
        if (JSON.stringify(cov) !== JSON.stringify(coveredNow)) coveredNow = cov
        const key = [m, primary, copiesKey].join("|"), asked = key !== smartKey
        smartKey = key
        const id = Smart.pick(all, screens.map(s => s.name), primary, m.slice(6), coveredNow), want = id === "" ? homeCopy : id === copyId
        const now = Smart.stay(shown, want, cov.indexOf(screenName) >= 0, asked, goAt, Date.now())
        goAt = now[1]
        if (now[0] === shown) return
        shown = now[0]
        console.warn("GPU Orbit: " + (shown ? "showing" : "stepping aside") + " (Smart, covered: " + (coveredNow.join(" ") || "none") + ")")
    }
    property real screenX: 0
    property real screenY: 0
    property real screenW: 0
    property real screenH: 0
    Timer { interval: root.smart ? 250 : 1000; running: true; repeat: true; onTriggered: root.checkFullscreen() }

    // ---------- problems (batches 27-30) ----------
    // Something that should work and doesn't, once it has lasted 15 s: G-Helper not running, the GPU
    // mode / G-Helper's settings / the power profile unreadable, or a reading failing. The menu's actions
    // bar lists them (worst first) with a fix for each; the serious ones also put a red warning glyph in
    // the widget's slot and a line in its tooltip.
    property var failing: ({})            // key -> {since, type, text, ask, run}
    property var problems: []
    property string warnProblem: ""
    readonly property var problemOrder: ({ cooling: -1, ghelper: 0, gpumode: 1, update: 2, settings: 3, stat: 4, shared: 5 })
    function flag(key, on, info) {
        const f = failing
        if (on && !f[key]) { const z = Object.assign({}, f); z[key] = Object.assign({ since: Date.now() }, info); failing = z }
        else if (!on && f[key]) { const z = Object.assign({}, f); delete z[key]; failing = z }
        else return
        updateProblems()
    }
    function updateProblems() {
        const now = Date.now(), a = []
        for (const k in failing) {
            const p = failing[k]
            if (now - p.since >= 15000) a.push(Object.assign({ key: k, error: true, icon: "warn" }, p))
        }
        a.sort((x, y) => problemOrder[x.type] - problemOrder[y.type] || x.since - y.since)
        const sig = l => l.map(x => x.key + "=" + x.text).join("|")
        if (sig(a) !== sig(problems)) {
            problems = a
            if (a.length) console.warn("GPU Orbit: problems [" + sig(a) + "]")
        }
        const w = a.find(x => x.type !== "stat")
        warnProblem = w ? w.text : ""
    }
    Timer { interval: 1000; running: true; repeat: true; onTriggered: root.updateProblems() }
    function hasProblem(key) { return problems.some(p => p.key === key) }
    function statFailed(n) { return hasProblem("stat:" + n) }
    readonly property bool gpuUnknown: hasProblem("gpumode")
    readonly property bool profileUnknown: hasProblem("profile")
    readonly property var statText: ({ battery: "Can't read the battery", health: "Can't read battery health",
                                       speed: "Can't read the charging speed", charger: "Can't read the charger type",
                                       draw: "Can't read the power draw", dgpu: "Can't read the dGPU's power state" })
    function statFlag(n, on) {
        flag("stat:" + n, on, { type: "stat", text: statText[n], ask: "Try again?", run: () => root.retryReadings() })
    }
    function retryReadings() {
        // forget the failures and read everything afresh; anything still failing starts its 15 s again
        const z = Object.assign({}, failing)
        for (const k in z) if (z[k].type === "stat") delete z[k]
        failing = z
        updateProblems()
        if (hubOk) { hubRefresh("all"); return }
        batExec.connectSource("python3 '" + codePath("battery.py") + "' # " + Date.now())
        exec.connectSource(cmd + " # " + Date.now())
    }

    // ---------- battery (battery.py every 2 s) ----------
    property var battery: ({ present: false })
    property int lastLimit: -1
    property bool limitBusy: false        // limit.py running
    property bool limitGrace: false       // the menu's request counts as "applying" for 2.5 s
    property int limitReq: -1
    property bool limitReqOnce: false
    readonly property bool limitApplying: limitBusy || limitGrace
    Timer { id: limitGraceT; interval: 2500; onTriggered: root.limitGrace = false }
    P5Support.DataSource {
        id: batExec
        engine: "executable"
        connectedSources: []
        onNewData: (source, data) => {
            disconnectSource(source)
            let b = null
            try { b = JSON.parse(data["stdout"]) } catch (e) { b = null }
            root.batteryIn(b)
        }
    }
    function batteryIn(b) {
        if (!b) { for (const n of ["battery", "health", "speed", "draw"]) statFlag(n, true); return }
        setBattery(b)
    }
    Timer { interval: 2000; running: !root.hubOk; repeat: true; triggeredOnStart: true
            onTriggered: batExec.connectSource("python3 '" + root.codePath("battery.py") + "'") }
    // ---------- FN-Lock (Fn+Esc or the menu tile, via fnesc.py) ----------
    // "Fn Lk" in white with a padlock in the glyph slot: closed when it locks, open when it unlocks.
    // Other ways of toggling (G-Helper's own Super+F2) show up through its menu tick within ~5 s.
    property string fnLockToken: ""
    property int fnLockOn: -1             // -1 unknown
    function fnLockSeen(tok) {
        if (!tok || tok === fnLockToken) return
        const first = fnLockToken === ""
        fnLockToken = tok
        // the first one since login: an old one at start is only noted, one just pressed plays
        const fresh = first && Math.abs(Date.now() - Number(tok.split(" ")[1] || 0)) < 5000
        fnLockSet(tok.split(" ")[0] === "on" ? 1 : 0, (!first || fresh) && ready, fresh)
    }
    function fnLockSet(on, animate, sure) {
        if (on === fnLockOn) return
        const was = fnLockOn
        fnLockOn = on
        if (animate && (was >= 0 || sure)) play({ kind: "fnlock", on: on === 1 })
    }
    // Slow USB-C charger: once per plug-in, when the rating has held for ~6 s (3 readings), the widget
    // scrolls "Slow charging" (Slow / Weak) or "Not charging" (draining while plugged in) in amber.
    // Unplugging resets it. The menu's Power pill has the details (watts, rating).
    property string chgSeen: ""
    property int chgCount: 0
    property string chgAnnounced: ""
    function checkCharger(b) {
        if (!b.present || b.source !== "usbc") { chgSeen = ""; chgCount = 0; chgAnnounced = ""; return }
        const r = b.chargerRating || ""
        const bad = r === "Slow" || r === "Weak" || r === "Not charging"
        if (!bad) { chgSeen = ""; chgCount = 0; return }
        if (r !== chgSeen) { chgSeen = r; chgCount = 0 }
        chgCount++
        if (chgCount < 3 || !ready) return
        const msg = r === "Not charging" ? "Not charging" : "Slow charging"
        if (chgAnnounced === msg) return              // Slow <-> Weak is the same message
        chgAnnounced = msg
        play({ kind: "charger", text: msg })
    }
    function setBattery(b) {
        battery = b
        const fail = b.fail || []
        for (const n of ["battery", "health", "speed", "charger", "draw"])
            statFlag(n, b.present !== false ? fail.indexOf(n) >= 0 : (n === "draw" && fail.indexOf(n) >= 0))
        checkCharger(b)
        // a limit that changed without our request (asusd putting it back after "once", or G-Helper):
        // play it like one of ours, once it's in force
        if (b.present && ready && lastLimit >= 0 && b.limit !== lastLimit && !limitApplying && limitReq < 0)
            play({ kind: "limit", to: b.limit, once: false, kbd: "once 9cff2e" })
        if (b.present && !limitApplying) lastLimit = b.limit
    }
    // Charge limit: asusctl sets it; "Permanently" also writes only
    // charge_limit in G-Helper's config.json; "once" is asusd's one-shot full charge. See limit.py.
    function requestLimit(n, once) {
        if (limitBusy) return
        if (!once && battery.present && n === battery.limit) return      // already in force: nothing to do
        limitReq = n; limitReqOnce = once
        limitBusy = true; limitGrace = true; limitGraceT.restart()
        limitExec.connectSource("python3 '" + codePath("limit.py") + "' " + n + (once ? " once" : "") + " # " + Date.now())
        play({ kind: "limitwait" })
    }
    P5Support.DataSource {
        id: limitExec
        engine: "executable"
        connectedSources: []
        onNewData: (source, data) => { disconnectSource(source); root.limitResult((data["stdout"] || "").trim()) }
    }
    function limitResult(out) {
        console.warn("GPU Orbit: charge limit -> " + out)
        const ok = out.indexOf("ok ") === 0
        if (ok) {
            lastLimit = limitReq
            play({ kind: "limit", to: limitReq, once: limitReqOnce, kbd: "once 9cff2e" })
        } else play({ kind: "failed", text: "Limit failed", kbd: "cancel ff1a1a" })
        limitReq = -1
        limitBusy = false
    }

    // ---------- pop-up menu (OrbitMenu.qml) ----------
    property var ghItems: []                       // G-Helper tray entries, from ghmenu.py list
    // on by itself only where the animations have been tried on such a keyboard (laptop.py lights_untried); else once it's switched on
    readonly property bool kbSync: Plasmoid.configuration.keyboardSync
                                   && (Plasmoid.configuration.keyboardAsked || !device || !device.lightsUntried)
    readonly property bool dgpuKbd: Plasmoid.configuration.dgpuKeyboard
    readonly property int panelLocation: Plasmoid.location
    // the menu's layout (edit mode): JSON {shown: [keys], spare: [keys]}
    readonly property string menuLayout: Plasmoid.configuration.menuLayout
    function setMenuLayout(v) { if (v !== Plasmoid.configuration.menuLayout) Plasmoid.configuration.menuLayout = v }
    function setKeyboardSync(on) {
        Plasmoid.configuration.keyboardAsked = true
        Plasmoid.configuration.keyboardSync = on
        if (!on) launcher.connectSource("setsid -f python3 '" + codePath("kbd.py") + "' release >/dev/null 2>&1")
    }
    function setDgpuKeyboard(on) { Plasmoid.configuration.dgpuKeyboard = on }
    function openConfig() { const a = Plasmoid.internalAction("configure"); if (a) a.trigger() }
    // keep G-Helper's login autostart tray-less (systemd drop-in; idempotent)
    // and the fonts imported in the settings card, which Plasma's font list doesn't know until it restarts
    Component.onCompleted: {
        launcher.connectSource("sh '" + codePath("install-autostart.sh") + "'")
        for (const f of (Plasmoid.configuration.addedFonts || [])) loadFont(f)
    }

    // ---------- right-click menu ----------
    // G-Helper's own tray menu entries (read live over D-Bus by ghmenu.py), then GPU Orbit's options.
    PlasmaCore.Action {
        id: actKbSync
        text: root.tr("Sync keyboard lighting")
        icon.name: "input-keyboard"
        checkable: true
        checked: root.kbSync
        onTriggered: root.setKeyboardSync(!root.kbSync)
    }
    PlasmaCore.Action {
        id: actDgpuKbd
        text: root.tr("Flash keyboard when dGPU wakes/sleeps")
        icon.name: "preferences-desktop-keyboard"
        checkable: true
        enabled: root.kbSync      // greyed out when keyboard sync is off
        checked: Plasmoid.configuration.dgpuKeyboard
        onTriggered: Plasmoid.configuration.dgpuKeyboard = !Plasmoid.configuration.dgpuKeyboard
    }
    PlasmaCore.Action { id: actOpen; text: root.tr("Open G-Helper"); icon.name: "window-new"; onTriggered: root.openHelper() }
    PlasmaCore.Action { id: actSepGh; isSeparator: true }
    readonly property var baseActions: [actKbSync, actDgpuKbd]

    Component {
        id: ghActionComp
        PlasmaCore.Action {
            property int ghId: -1
            property string ghLabel: ""
            onTriggered: root.ghClick(ghId, ghLabel)
        }
    }
    property var ghActions: []
    property string ghShape: "-"         // labels/separators layout of the last build ("-" = never built)

    // which G-Helper entry reflects the current state (its tray labels don't mark it)
    function ghChecked(label) {
        const target = pending || mode
        if (label === "Silent") return profile === 0
        if (label === "Balanced") return profile === 1
        if (label === "Turbo") return profile === 2
        if (label.indexOf("GPU: Eco") === 0) return target === "eco"
        if (label.indexOf("GPU: Standard") === 0) return target === "hybrid"
        if (label.indexOf("GPU: Ultimate") === 0) return target === "ultimate"
        return null
    }
    function ghIcon(label) {
        if (label === "Settings") return "configure"
        if (label === "On-screen keyboard") return "input-keyboard-virtual"
        if (label.indexOf("dGPU:") === 0) return "video-display"
        return ""
    }
    function ghBind(a, it) {
        a.ghId = it.id
        a.ghLabel = it.label
        a.text = it.label
        a.enabled = it.enabled
        a.icon.name = ghIcon(it.label)
        const state = it.checked !== null ? it.checked : ghChecked(it.label)
        a.checkable = state !== null
        // binding, so profile/mode changes tick the right entry without a rebuild
        if (it.checked === null && state !== null) a.checked = Qt.binding(() => root.ghChecked(a.ghLabel) === true)
        else a.checked = state === true
    }
    function ghUpdate(out) {
        let items
        try { items = JSON.parse(out).items } catch (e) { return }
        if (JSON.stringify(items) !== JSON.stringify(ghItems)) ghItems = items
        // dGPU status changes label every few seconds: update in place unless the layout changed,
        // so an open menu isn't torn down under the cursor.
        const shape = items.map(i => i.sep ? "|" : i.label.replace(/^dGPU:.*/, "dGPU")).join("\n")
        if (shape === ghShape && items.length === ghActions.length) {
            for (let i = 0; i < items.length; i++) if (!items[i].sep) ghBind(ghActions[i], items[i])
            return
        }
        for (const a of ghActions) a.destroy()
        const made = []
        for (const it of items) {
            const a = ghActionComp.createObject(root, { isSeparator: it.sep })
            if (!it.sep) ghBind(a, it)
            made.push(a)
        }
        ghActions = made
        ghShape = shape
        const fl = items.filter(i => i.label === "FN-Lock" && i.checked !== null)
        if (fl.length === 1) fnLockSet(fl[0].checked ? 1 : 0, ready)
        console.warn("GPU Orbit: menu rebuilt, " + items.filter(i => !i.sep).map(i => i.label).join(" / "))
        Plasmoid.contextualActions = (made.length ? made.concat([actSepGh]) : [actOpen, actSepGh]).concat(baseActions)
    }
    function ghClick(id, label) {
        if (label === "FN-Lock") {        // through fnesc.py, so the toggle also records its state (padlock)
            launcher.connectSource("python3 -I '" + codePath("fnesc.py") + "' toggle # " + Date.now())
            ghRefresh.restart()
            return
        }
        launcher.connectSource("python3 '" + codePath("ghmenu.py") + "' click " + id + " '" + label.replace(/'/g, "'\\''") + "'")
        ghRefresh.restart()
    }
    function ghPoll() {
        if (hubOk) hubRefresh("menu")
        else ghMenu.connectSource("python3 '" + codePath("ghmenu.py") + "' list")
    }

    P5Support.DataSource {
        id: ghMenu
        engine: "executable"
        connectedSources: []
        onNewData: (source, data) => { disconnectSource(source); root.ghUpdate(data["stdout"]) }
    }
    Timer { interval: 5000; running: !root.hubOk; repeat: true; triggeredOnStart: true; onTriggered: root.ghPoll() }
    Timer { id: ghRefresh; interval: 800; onTriggered: root.ghPoll() }
    Connections {
        target: Plasmoid
        function onContextualActionsAboutToShow() { root.ghPoll() }
    }

    P5Support.DataSource {
        id: launcher
        engine: "executable"
        connectedSources: []
        onNewData: (source, data) => disconnectSource(source)
    }

    // Animations are queued: each event becomes a job {kind, ..., kbd} that plays (panel + keyboard)
    // after the one before it finishes, so nothing cuts anything off.
    //   live   (to)     live Eco -> Hybrid switch: "Switching" + spin
    //   dgpu   (on)     Hybrid dGPU wake/sleep: quiet text, no pulses
    //   queue  (to)     mode queued for reboot (Standard -> Eco: marquee; anything else: name + double pulse)
    //   cancel          queued mode withdrawn
    //   apply  (to)     arrived in the queued mode
    //   switchwait      a live switch was requested: "Switching" + spin now, pulsing until it lands
    //   limitwait       a charge limit is being applied: "Switching" (no spin), pulsing until it's in force
    //   limit (to, once) the limit is in force: "80 %" in lime (or a "Charge to 100 % once" marquee) + battery mark
    //   failed (text)   a change requested from the menu didn't land: red "<X> failed" marquee
    //                   (text on the widget stays one size: anything longer than the label scrolls)
    //   blocked  (to)   two changes in one boot that G-Helper can't reconcile: it couldn't undo a MUX
    //                   write (Ultimate then Standard/Eco, or the reverse): "Reboot; <what boots> queued"
    signal anim(var job)
    signal snapLabel()                  // drop the queue and show the current state
    // What the label says for the moment ("Fn Lk", "Switching"...), for a bar that draws its own label (GNOME's button); "" = the mode
    property var barSay: ({ text: "", color: "", mark: "" })
    function saySoon(text, color, mark) {
        const plain = tr(text).replace(/<[^>]*>/g, "")
        if (barSay.text !== plain || barSay.mark !== (mark || "")) barSay = { text: plain, color: String(color), mark: mark || "" }
    }
    function play(job) { job.fin = restName(); job.finColor = restColor(); anim(job) }
    // a laptop without a dGPU (laptop.py): the widget names the power profile instead of a GPU mode, in its colour
    readonly property bool noDgpu: !!device && device.dgpu === 0
    // dual boot begun here and Windows hasn't installed Orbit yet (the helper's shared.dual): the amber line
    property var dual: ({})
    readonly property bool dualReboot: !!dual.wants && dual.state === "installed" && dual.windows !== null
                                       && dual.windows !== undefined && dual.windows !== "installed"
    // a fan or temperature reading lost (cooling.py): cpufan | gpufan | fans | cputemp | all. The label says so instead of the mode
    property string cooling: ""
    readonly property string coolingWhat: cooling === "" ? "" : ({ cpufan: "CPU fan", gpufan: "GPU fan", fans: "Fan", cputemp: "CPU temperature" })[cooling] || "Fan and temperature"
    function coolingSeen(what) {
        if (what === cooling) return
        cooling = what
        flag("cooling", false)
        if (what !== "")       // it has lasted already when the helper says it
            flag("cooling", true, { since: Date.now() - 15000, type: "cooling", text: coolingWhat + " fault: perform EC reset immediately", ask: "Show how?",
                                    run: () => Qt.openUrlExternally("https://www.asus.com/support/faq/1050239/") })
        if (!ready) return
        if (what !== "") play({ kind: "cooling", kbd: "once ff1a1a" })
        else anim({ kind: "rest" })
    }
    function restName() { return cooling !== "" ? (cooling === "cputemp" ? "Temp fault" : "Fan fault") : noDgpu ? profileName(profile) : modeName(mode) }
    function restColor() { return cooling !== "" ? cRed : noDgpu ? profileColor(profile) : modeColor(mode) }
    // for a bar that draws its own label: the profile and its colour where there is no graphics card, else ""
    readonly property string barRest: noDgpu || cooling !== "" ? tr(restName()) : ""
    readonly property string barRestColor: noDgpu || cooling !== "" ? String(restColor()) : ""
    onNoDgpuChanged: { snapLabel(); if (noDgpu && lastRaw) handle(lastRaw) }

    // ---- changes requested from the pop-up menu ----
    // The menu shows the target at once ("Switching…") until the hardware gets there; if it doesn't
    // within the timeout, the widget plays "<X> failed" in red and the keyboard gets one red pulse.
    property string reqGpu: ""            // target mode, "" when none
    property real reqGpuAt: 0
    property int reqGpuTimeout: 15000
    property int reqProfile: -1           // target profile, -1 when none
    property int reqProfileFrom: 1
    property real reqProfileAt: 0
    property real reqProfileHold: 0
    function requestGpu(target, entry) {
        if (!entry) return
        reqGpu = target
        reqGpuAt = Date.now()
        // Eco -> Standard is the one live switch here (PCI rescan, retried for up to ~30 s); everything
        // else just has to show up in G-Helper's config as queued/cancelled
        const live = mode === "eco" && target === "hybrid"
        reqGpuTimeout = live ? 45000 : 15000
        // Ultimate was picked earlier in this boot: G-Helper would refuse Eco with an error. eco.py clears that first, then asks once
        if (target === "eco" && mode === "hybrid" && muxLatch && !(device && device.sim)) {
            reqGpuTimeout = 60000
            ecoFixRunning = true
            ecoExec.connectSource("python3 '" + codePath("eco.py") + "' eco # " + Date.now())
        } else ghClick(entry.id, entry.label)
        if (live) play({ kind: "switchwait" })
    }
    function requestProfile(target, entry) {
        if (!entry) return
        // back to the one that still runs, with another already asked for: that one may show first, so it isn't there yet
        reqProfileHold = reqProfile >= 0 && target === profile ? Date.now() + 2000 : 0
        reqProfileFrom = profile
        reqProfile = target
        reqProfileAt = Date.now()
        ghClick(entry.id, entry.label)
    }
    function checkRequests() {
        if (reqProfile >= 0 && profile === reqProfile && Date.now() >= reqProfileHold) reqProfile = -1
        if (reqGpu && ((mode === reqGpu && !pending) || pending === reqGpu)) reqGpu = ""
    }
    Timer {
        interval: 500; repeat: true
        running: root.reqGpu !== "" || root.reqProfile >= 0
        onTriggered: {
            const now = Date.now()
            if (root.reqProfile >= 0 && now - root.reqProfileAt > 12000) {
                const t = root.reqProfile
                root.reqProfile = -1
                root.play({ kind: "failed", text: root.profileName(t) + " failed", kbd: "cancel ff1a1a" })
            }
            if (root.reqGpu && now - root.reqGpuAt > root.reqGpuTimeout) {
                const t = root.reqGpu
                root.reqGpu = ""
                root.play({ kind: "failed", text: root.modeName(t) + " failed", kbd: "cancel ff1a1a" })
            }
        }
    }

    function modeName(m) { return m === "eco" ? "Eco" : m === "ultimate" ? "Ultimate" : "Hybrid" }
    function modeIndex(m) { return m === "eco" ? 0 : m === "ultimate" ? 2 : 1 }
    function modeColor(m) { return m === "eco" ? cEco : m === "ultimate" ? cUltimate : cHybrid }
    function profileName(p) { return p === 0 ? "Silent" : p === 2 ? "Turbo" : "Balanced" }
    function profileColor(p) { return p === 0 ? cSilent : p === 2 ? cTurbo : cBalanced }
    function mix(a, b, t) { return Qt.rgba(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1) }
    function alpha(c, a) { return Qt.rgba(c.r, c.g, c.b, a) }

    function mapMode(s) {
        s = (s || "").trim().toLowerCase()
        if (s === "integrated") return "eco"
        if (s === "hybrid") return "hybrid"
        if (s === "asusmuxdgpu" || s === "ultimate" || s === "dedicated") return "ultimate"
        return ""
    }
    function mapProfile(s) {
        s = (s || "").trim().toLowerCase()
        if (s === "quiet" || s === "low-power" || s === "cool") return 0
        if (s === "performance") return 2
        return 1
    }

    property string lastRaw: ""
    property int lastKb: -1
    function crossesMux(a, b) { return (a === "ultimate") !== (b === "ultimate") }

    function mapGh(s) {               // G-Helper's names
        s = (s || "").trim().toLowerCase()
        if (s === "eco") return "eco"
        if (s === "ultimate") return "ultimate"
        if (s === "standard" || s === "optimized" || s === "hybrid") return "hybrid"
        return ""
    }

    // Eco -> Standard: ask root (polkit-allowed unit) for a PCI rescan. Retries every 6 s, at most 5
    // times, because G-Helper may still be deleting its udev block (the unit refuses until it's gone).
    property real rescanLast: 0
    property int rescanTries: 0
    function requestRescan() {
        const now = Date.now()
        if (rescanTries >= 5 || now - rescanLast < 6000) return
        rescanLast = now
        rescanTries++
        console.warn("GPU Orbit: dGPU missing after Eco -> Standard, PCI rescan (try " + rescanTries + ")")
        launcher.connectSource("systemctl start --no-block gpu-orbit-pci-rescan.service # " + rescanTries)
    }

    function handle(out) {
        const raw = (out || "").replace(/\n/g, "")
        const p = raw.split("|")
        if (p.length < 12) return
        if (raw !== lastRaw) { console.warn("GPU Orbit: state [" + raw + "]"); lastRaw = raw }

        const gfx = mapMode(p[0])
        const awake = p[1].trim().toLowerCase() === "active"
        const act = p[2].toLowerCase()
        const needs = act.indexOf("reboot") >= 0 || act.indexOf("logout") >= 0
        const pm = mapMode(p[3])
        const np = mapProfile(p[4])
        const muxCur = p[5].trim()                 // booted MUX: 0 = Ultimate, 1 = Optimus
        const conf = mapMode(p[6])
        const dgpuOff = p[7].trim() === "1"
        const pendFlag = p[8].trim() === "1"
        const gh = mapGh(p[9])
        const sched = (p.length > 12 ? p[12] : "").trim().toLowerCase()      // G-Helper's next-boot trigger
        const schedEco = sched === "eco" || sched === "1"
        const latch = p[10].trim() === "1"                                    // MUX=0 written this boot
        muxLatch = latch
        const muxNext = (p.length > 13 ? p[13] : "").trim()                  // MUX the firmware will boot with
        const nvGone = p.length > 14 && p[14].trim() === "0"                  // NVIDIA dGPU not on the PCI bus
        const canRescan = p.length > 15 && p[15].trim() === "1"               // gpu-orbit-pci-rescan.service installed
        if (p.length > 16) fnLockSeen(p[16].trim())
        if (p.length > 18) {
            flag("ghelper", p[17].trim() === "0" && !ecoFixRunning, { type: "ghelper", text: "G-Helper isn't running", ask: "Start it?",
                                                    run: () => root.openHelper() })
            flag("settings", p[17].trim() === "1" && p[18].trim() === "0",
                 { type: "settings", text: "Can't read G-Helper's settings", ask: "Open G-Helper?", run: () => root.openHelper() })
        }
        flag("profile", p[4].trim() === "", { type: "settings", text: "Can't read the power profile",
                                                         ask: "Open G-Helper?", run: () => root.openHelper() })
        statFlag("dgpu", p[1].trim() === "" && !noDgpu)
        ecoLogoutWhy = p.length > 19 ? p[19].trim() : "unit"
        if (p.length > 20) ecoResultSeen(p[20].trim())
        coolingSeen(p.length > 22 ? p[22].trim() : "")
        const haveFw = muxCur === "0" || muxCur === "1"

        const kb = parseInt(p[11]) || 0
        if (ready && lastKb === 0 && kb > 0) kbd("wake")
        lastKb = kb
        if (ready && np !== profile) kbd("once " + ledProfile(np))
        if (ready && np !== profile && noDgpu) anim({ kind: "profname", to: np })
        profile = np

        // ---- what is running right now ----
        // MUX current_value only changes at boot. Eco: dgpu_disable=1, or (G-Helper's way on this
        // machine) the dGPU removed from the PCI bus with dgpu_disable left at 0.
        let live = haveFw ? (muxCur === "0" ? "ultimate" : ((dgpuOff || nvGone) ? "eco" : "hybrid")) : gfx
        if (!nvGone) rescanTries = 0                       // card is back (or never left): re-arm
        flag("gpumode", !live && !noDgpu, { type: "gpumode", text: "Can't read the GPU mode", ask: "Open G-Helper?", run: () => root.openHelper() })
        if (!live) {
            if (noDgpu && !ready) { ready = true; snapLabel(); kbd("release") }      // no graphics card, so no mode to wait for
            return
        }

        const now = Date.now()
        if (ready && mode === "eco" && live === "hybrid") ecoLeftAt = now

        // ---- what the next boot will be ----
        let next = ""
        let blocked = false
        if (gh) {
            // G-Helper writes its target mode to its config; a MUX crossing needs a reboot.
            // Eco needs one too in practice: with anything on the NVIDIA driver G-Helper can only
            // schedule it for boot (pending-gpu-mode) or "Switch now", which logs you out.
            // G-Helper can't take back a MUX write in the same boot (it reads the booted value and skips
            // the write), so the firmware boots whatever MUX was last written, whatever its config says.
            //   booted Hybrid/Eco, Ultimate picked (MUX=0), then Standard/Eco -> still Ultimate
            //   booted Ultimate, Standard/Eco picked (MUX=1), then Ultimate  -> still Hybrid/Eco
            if (live !== "ultimate" && muxNext === "0") {
                next = "ultimate"
                blocked = gh !== "ultimate"
            } else if (live === "ultimate" && muxNext === "1") {
                next = (gh === "eco" || schedEco) ? "eco" : "hybrid"
                blocked = gh === "ultimate"
            }
            // Eco -> Standard where Eco removed the dGPU from the bus (dgpu_disable still 0):
            // G-Helper sees "already in target state", drops its block and doesn't rescan, so the
            // card only comes back at the next boot.
            // With our rescan unit installed we bring the card back now (then it's a live switch,
            // "Switching"); without it, it's a plain reboot flow.
            else if (live === "eco" && !dgpuOff && gh === "hybrid") {
                if (canRescan) requestRescan()
                else next = "hybrid"
            }
            else if (crossesMux(live, gh)) next = gh
            // Eco is "queued" when G-Helper's config says Eco and it scheduled it or there's no MUX latch
            // this boot (with the latch it refuses Eco: Eco + MUX=0 would be a black screen). The
            // schedule file alone isn't enough: it can outlive a switch back to Standard.
            // (not in the 10 s after leaving Eco: G-Helper brings the card back ~3 s before its config says
            // Standard, and that gap read as "Eco queued", then "Cancelled")
            else if (live !== "eco" && gh === "eco" && (schedEco || !latch) && now - ecoLeftAt > 10000) next = "eco"
            ecoSeen(live !== "eco" && gh === "eco" && latch && !schedEco, muxNext === "1")
        } else {
            // supergfxd-only setups
            if (needs && pm && pm !== live) next = pm
            else if (gfx && crossesMux(live, gfx)) next = gfx
            else if (pendFlag && conf && crossesMux(live, conf)) next = conf
        }

        // G-Helper changes the hardware and its config a few seconds apart, so an Eco queue (or its cancel)
        // must hold for 4 s before it plays, unless G-Helper has scheduled Eco (that's certain). One seen on
        // a copy's first reading is taken on silently once it holds.
        const before = ready ? pending : ""
        if (next === "eco" && p.length > 21 && p[21].trim() === "quiet") {
            // Windows' Hybrid is newer than this Eco, or may be (gpusync.py): not announced, so not cancelled either.
            // If it stays after all, it is taken on silently, like one from a first reading
            if (!ready) { nextCand = next; nextCandAt = now; nextCandSilent = true }
            next = before
        } else if (!blocked && next !== before && (next === "eco" || before === "eco") && !(next === "eco" && schedEco)) {
            if (nextCand !== next) { nextCand = next; nextCandAt = now; nextCandSilent = !ready }
            if (now - nextCandAt < 4000) next = before
        } else if (next === before) nextCand = "-"

        if (!ready) {
            mode = live
            dgpuAwake = awake
            pending = next
            ecoBlocked = blocked
            ready = true
            const lp = Plasmoid.configuration.lastPending
            if (lp && lp === mode && !pending) {          // we just rebooted into the queued mode
                Plasmoid.configuration.lastPending = ""
                snapLabel()
                play({ kind: "apply", to: mode, kbd: "apply " + ledMode(mode) })
            } else {
                Plasmoid.configuration.lastPending = pending
                snapLabel()
                kbd("release")
            }
            return
        }

        // G-Helper skipped a MUX write it meant to make: make it ourselves (guarded in
        // muxfix.sh), once each time they come to disagree, and only after 5 s of it. Success: the next poll sees the MUX G-Helper wanted, and the
        // usual flow plays ("Cancelled", or the queued mode). Failure: "Reboot; <mode> queued" as before.
        if (!blocked) { muxFixTried = ""; muxSeen = "" }
        if (blocked && gh) {
            const key = gh + "|" + muxNext + "|" + muxCur
            if (muxSeen !== key) { muxSeen = key; muxSeenAt = now }
            if (muxFixTried !== key && now - muxSeenAt < 5000) return
            if (muxFixTried !== key) {
                muxFixTried = key
                muxFixing = true
                if (leads) {                     // one copy writes; the others give it 3 s, then follow the state
                    const target = gh === "ultimate" ? 0 : 1
                    muxExec.connectSource("sh '" + codePath("muxfix.sh") + "' " + target + " # " + Date.now())
                } else muxWaitT.restart()
                return
            }
            if (muxFixing) return
        }

        // Eco vs a queued Ultimate: say what will actually happen at reboot
        if (blocked !== ecoBlocked) {
            ecoBlocked = blocked
            if (blocked) {
                pending = next
                Plasmoid.configuration.lastPending = next
                reqGpu = ""             // G-Helper took the request but can't undo the MUX write: this is the answer, not "failed"
                play({ kind: "blocked", to: next, kbd: "seq " + ledMode(next) + " restore" })
            }
        }

        if (next !== pending && nextCandSilent && next === nextCand) {
            nextCandSilent = false
            pending = next
            Plasmoid.configuration.lastPending = next
        }
        if (next !== pending) {
            const was = pending
            pending = next
            Plasmoid.configuration.lastPending = next
            // every queued change, Eco included: name + double pulse + reboot glyph. The menu's actions bar
            // offers the reboot. (Eco used to get a marquee "Reboot or Open App" and a second, open-app glyph
            // for G-Helper's Switch now; its logout doesn't free the card while lactd holds the driver.)
            if (next) play({ kind: "queue", to: next, marquee: false,
                             kbd: "seq " + ledMode(next) + " restore" })
            else if (was === live) {                       // the queued mode arrived without a reboot
                Plasmoid.configuration.lastPending = ""
                mode = live
                dgpuAwake = awake
                play({ kind: "apply", to: live, kbd: "apply " + ledMode(live) })
                checkRequests()
                return
            } else play({ kind: "cancel", kbd: "cancel " + ledBurnt })
        }

        // live Eco <-> Hybrid switch (Eco -> Hybrid switches on the fly; Hybrid -> Eco is queued above)
        if (live !== mode && !crossesMux(mode, live)) {
            mode = live
            dgpuAwake = awake
            play({ kind: "live", to: live, kbd: "seq " + ledBurnt + " restore" })
            checkRequests()
            return
        }

        checkRequests()
        if (awake !== dgpuAwake) {
            dgpuAwake = awake
            if (mode === "hybrid")
                play({ kind: "dgpu", on: awake, kbd: Plasmoid.configuration.dgpuKeyboard ? "fade " + ledBurnt : "" })
        }
    }

    // ---------- readings: from the helper service (code/helper.py, gpu-orbit-helper.service) ----------
    // One long-poll to 127.0.0.1: the helper answers as soon as a reading changes. Without the helper
    // (not started yet, restarting) the widget runs the same readings itself as processes, as before.
    readonly property string cmd: "python3 -I '" + codePath("helper.py") + "' state"
    readonly property string hubUrl: "http://127.0.0.1:47239"
    property bool hubOk: false
    property int hubSeq: -1
    property string hubState: ""
    property bool hubHasState: false
    property var testSeen: undefined
    signal orrery()
    property var menuRef: null           // the menu, for the helper's /test
    function hubPoll() {
        const x = new XMLHttpRequest()
        x.timeout = 35000
        x.onreadystatechange = function () {
            if (x.readyState !== XMLHttpRequest.DONE) return
            if (!root) return                   // this copy of the widget has gone (its panel removed) while it waited
            let d = null
            if (x.status === 200) { try { d = JSON.parse(x.responseText) } catch (e) { d = null } }
            if (!d) {
                if (root.hubOk) console.warn("GPU Orbit: helper not answering, reading directly")
                root.hubOk = false; root.hubSeq = -1
                hubRetry.restart()
                return
            }
            if (!root.hubOk) console.warn("GPU Orbit: readings from the helper")
            root.hubOk = true
            const first = root.hubSeq < 0
            root.hubSeq = d.seq
            if (typeof d.state === "string" && (first || d.state !== root.hubState)) {
                root.hubState = d.state; root.hubHasState = true; root.handle(d.state)
            }
            if (d.battery !== undefined) root.batteryIn(d.battery)
            if (d.menu) root.ghUpdate(JSON.stringify(d.menu))
            root.updCheckProg = d.check || null
            if (d.widget) root.widgetIn(d.widget)
            if (d.device) root.deviceIn(d.device)
            if (JSON.stringify(d.scripts || null) !== JSON.stringify(root.scripts)) root.scripts = d.scripts || null
            if (d.copies && JSON.stringify(d.copies) !== JSON.stringify(root.copies)) root.copies = d.copies
            // the helper's /test: open or close the menu, on the dev channel only (where it opens is tested without a click)
            // (never allowed to stop the readings: an error here would end this loop)
            if (d.test && d.test.menu !== root.testSeen) {
                root.testSeen = d.test.menu
                try {
                    if (!first && root.device && root.device.channel === "dev" && root.menuRef) {
                        const w = d.test.what || "menu"
                        console.warn("GPU Orbit: test: " + w)
                        if (w === "settings") root.menuRef.setSettings(!root.menuRef.setOn)
                        else if (w === "edit") root.menuRef.setEditing(!root.menuRef.editing)
                        else if (w === "orrery") root.orrery()
                        else root.menuRef.toggle()
                    }
                } catch (e) { console.warn("GPU Orbit: test: " + e) }
            }
            // a limit change that hasn't reached Windows for 10 min (the Windows disk not mounted read-write)
            const sh = d.shared || {}
            if (sh.dual && JSON.stringify(sh.dual) !== JSON.stringify(root.dual)) root.dual = sh.dual
            root.flag("shared", !!sh.unsent && sh.unsentSince > 0 && Date.now() / 1000 - sh.unsentSince > 600,
                      { type: "shared", error: false, text: "Limit not shared with Windows: its disk isn't writable",
                        ask: "Try again?", run: () => root.hubRefresh("all") })
            Qt.callLater(root.hubPoll)
        }
        x.open("GET", hubUrl + "/poll?since=" + hubSeq + "&id=" + copyId + "&screen=" + myScreen + "&edge=" + edge + "&on=" + encodeURIComponent(screenName))
        x.send()
    }
    // the user's own buttons (scripts.py): what there is, and what the menu asks of the helper
    property var scripts: null
    function scriptAsk(q, done) {
        const x = new XMLHttpRequest()
        x.onreadystatechange = function () {
            if (x.readyState !== XMLHttpRequest.DONE || !root) return
            let a = null
            try { a = JSON.parse(x.responseText) } catch (e) { a = { error: "Couldn\u2019t add it" } }
            if (done) done(a)
        }
        x.open("POST", hubUrl + "/script")
        x.setRequestHeader("X-GPU-Orbit", "widget")
        x.setRequestHeader("Content-Type", "application/json")
        x.send(JSON.stringify(q))
    }
    function hubRefresh(what) {
        const x = new XMLHttpRequest()
        x.open("GET", hubUrl + "/refresh?what=" + what)
        x.send()
    }
    Timer { id: hubRetry; interval: 2000; onTriggered: root.hubPoll() }
    Timer { interval: 300; running: true; onTriggered: root.hubPoll() }

    P5Support.DataSource {
        id: exec
        engine: "executable"
        connectedSources: []
        onNewData: (source, data) => {
            disconnectSource(source)
            root.handle(data["stdout"])
        }
    }
    Timer {
        interval: 500
        running: true
        repeat: true
        triggeredOnStart: true
        // handle() runs every tick either way (its timing logic counts ticks); a process only without the helper
        onTriggered: if (root.hubOk) { if (root.hubHasState) root.handle(root.hubState) } else exec.connectSource(root.cmd)
    }

    toolTipMainText: noDgpu ? tr("Profile: " + profileName(profile)) : tr("GPU: " + modeName(mode))
    toolTipSubText: ((warnProblem ? warnProblem + "\n" : "") + "Profile: " + profileName(profile)
        + (mode === "hybrid" ? "\ndGPU: " + (dgpuAwake ? "awake" : "asleep") : "")
        + (pending ? "\n" + modeName(pending) + " after reboot" : "")).split("\n").map(tr).join("\n")

    fullRepresentation: Item {
        id: c

        readonly property bool vertical: Plasmoid.formFactor === PlasmaCore.Types.Vertical
        // the same widget on every edge: on a left or right panel it is drawn lying down and turned a quarter clockwise as
        // one (ring on top, the text reading downwards, as on Windows), at most 48 thick in the middle of a wider panel.
        // The thickness comes from the panel alone: nothing the widget sets feeds back into it.
        readonly property real unitW: 135
        readonly property real rawThick: vertical ? Math.min(width, 48) : height
        readonly property real thick: (isFinite(rawThick) && rawThick >= 16) ? rawThick : Kirigami.Units.iconSizes.medium + 12
        readonly property real inset: Math.round(thick * 0.04)
        readonly property real k: Math.max(0.3, (thick - 2 * inset) / 38)
        readonly property real dpr: Screen.devicePixelRatio > 0 ? Screen.devicePixelRatio : 1
        readonly property real ds: Kirigami.Units.longDuration > 0 ? 1 : 0   // honours Plasma's animation-speed setting

        // on show or not (copies on other screens): the width grows into the panel / shrinks out of it
        property real appear: 1               // (not bound to shown: that put it at the end at once, with nothing left to animate)
        readonly property real appearE: c.smooth(appear)
        function smooth(u) { return u <= 0 ? 0 : u >= 1 ? 1 : u * u * (3 - 2 * u) }
        property real appearSign: -1          // arriving drops into place from above; leaving moves down
        Connections {
            target: root
            function onShownChanged() {
                appearAnim.stop()
                c.appearSign = root.shown ? -1 : 1
                appearAnim.to = root.shown ? 1 : 0
                appearAnim.duration = (root.shown ? 800 : 600) * c.ds
                appearAnim.start()
                if (root.shown) c.startFill()
            }
        }
        NumberAnimation { id: appearAnim; target: c; property: "appear"; easing.type: Easing.InOutSine
                          onFinished: root.folded = !root.shown }
        readonly property real fullW: unitW * k + 2 * inset
        implicitWidth: fullW * appearE
        implicitHeight: thick
        Layout.fillHeight: !vertical
        Layout.fillWidth: vertical
        Layout.minimumWidth: vertical ? -1 : fullW * appearE
        Layout.preferredWidth: Layout.minimumWidth
        Layout.minimumHeight: vertical ? fullW * appearE : -1
        Layout.preferredHeight: Layout.minimumHeight

        // ---- animated values ----
        // Start-up fill: whenever the widget appears (start, a panel rebuild, arriving on another screen)
        // the ring fills from empty to its level, 1.6 s InOutSine, its colour running up the ramp; the
        // power bar fills from empty over the same 1.6 s.
        property bool starting: true
        property real startLv: -1
        property real lv: starting ? startLv : root.profile
        Behavior on lv { enabled: !c.starting; NumberAnimation { duration: 1300 * c.ds; easing.type: Easing.InOutSine } }
        NumberAnimation { id: startLvAnim; target: c; property: "startLv"; from: -1; duration: 1600 * c.ds; easing.type: Easing.InOutSine
                          onFinished: c.starting = false }
        function startFill() {
            if (!root.ready) return
            starting = true
            startLvAnim.stop()
            startLv = -1
            startLvAnim.to = root.profile
            startLvAnim.start()
            pwrStartPending = true
            updatePower()
        }
        Connections { target: root; function onReadyChanged() { if (root.ready) c.startFill() } }
        readonly property color ringBase: lv <= 1 ? root.mix(root.cSilent, root.cBalanced, Math.max(0, lv))
                                                  : root.mix(root.cBalanced, root.cTurbo, Math.min(1, lv - 1))
        readonly property color ringColor: root.mix(ringBase, root.profileColor(breathTo), 0.45 * breathK)

        // While a requested profile hasn't landed the ring "breathes" toward it (1.12 s cycle, in step with
        // the menu): segments it will add glow faintly under the track, segments it will drop dim, and the
        // colour leans toward the target. Fades in over 250 ms, out over 300 ms while the fill animates.
        property int breathFrom: 1
        property int breathTo: 1
        property real breathAmt: 0
        Behavior on breathAmt { NumberAnimation { duration: (c.breathAmt < 0.5 ? 250 : 300) * c.ds; easing.type: Easing.InOutSine } }
        property real breathT: 0
        NumberAnimation on breathT { from: 0; to: 1; duration: 1120; loops: Animation.Infinite; running: c.breathAmt > 0 && c.ds > 0 }
        readonly property real breath: 0.5 - 0.5 * Math.cos(2 * Math.PI * breathT)
        readonly property real breathK: breath * breathAmt
        function segAdded(i) { return i > breathFrom && i <= breathTo }
        function segDropped(i) { return i <= breathFrom && i > breathTo }
        function glowAlpha(i) { return segAdded(i) ? (0.18 + 0.5 * breath) * breathAmt : 0 }
        Connections {
            target: root
            function onReqProfileChanged() {
                if (root.reqProfile >= 0) { c.breathFrom = root.reqProfileFrom; c.breathTo = root.reqProfile; c.breathAmt = 1 }
                else c.breathAmt = 0
            }
        }
        // A round-capped arc can't get shorter than its own cap, so "sweep * fill" stops at a dot and
        // then pops. Instead the whole visible length (arc + both half caps) scales with the fill; once
        // that's shorter than the cap, the stroke itself narrows to nothing toward the segment start.
        readonly property var segStarts: [-84, 36, 156]
        readonly property real capDeg: 2.8 / 13 * 180 / Math.PI          // stroke width as an angle (~12.3 deg)
        function segVis(i) { return Math.max(0, Math.min(1, lv + 1 - i)) * (108 + capDeg) }
        function segSweep(i) { const v = segVis(i); return v >= capDeg ? v - capDeg : 0.1 }
        // the orrery (five clicks on the settings card's build line, as on Windows): over 12 s the segments draw in to three
        // bodies on paths of their own, the inner ones faster, round a small sun, and end where they began
        property real orb: 0
        NumberAnimation { id: orbAnim; target: c; property: "orb"; from: 0; to: 1; duration: 12000; onFinished: c.orb = 0 }
        Connections { target: root; function onOrrery() { if (c.ds > 0) orbAnim.restart() } }
        function ios(t) { return -(Math.cos(Math.PI * t) - 1) / 2 }
        readonly property real orbNear: orb > 0 ? ios(Math.max(0, Math.min(1, Math.min(orb, 1 - orb) / 0.12))) : 0
        readonly property real orbGo: ios(orb)
        readonly property var orbPath: [7.4, 10.2, 13]
        readonly property var orbTurns: [9, 5, 3]
        readonly property var orbSize: [2.2, 3.2, 2.8]
        function orbR(i) { return 13 + (orbPath[i] - 13) * orbNear }
        function orbStart(i) { return segStart(i) + 360 * orbTurns[i] * orbGo }
        function orbSweep(i) { return orb > 0 ? Math.max(0.1, segSweep(i) * (1 - orbNear)) : segSweep(i) }
        function orbWidth(i) { return segWidth(i) + (orbSize[i] - segWidth(i)) * orbNear }
        function orbColor(i) {
            const body = [root.cSilent, root.cBalanced, root.cTurbo][i]
            return orb > 0 ? root.alpha(root.mix(ringColor, body, orbNear), Math.max(segAlpha(i), orbNear)) : root.alpha(ringColor, segAlpha(i))
        }
        function segStart(i) { const v = segVis(i); return v >= capDeg ? segStarts[i] : segStarts[i] - capDeg / 2 + v / 2 - 0.05 }
        function segWidth(i) { const v = segVis(i); return v >= capDeg ? 2.8 : Math.max(0, v * Math.PI / 180 * 13) }
        function segAlpha(i) {
            const v = segVis(i)
            const a = v <= 0.01 ? 0 : Math.min(1, v / capDeg)
            return segDropped(i) ? a * (1 - 0.65 * breathK) : a
        }

        property real gi: root.modeIndex(root.mode)
        Behavior on gi { NumberAnimation { duration: 1200 * c.ds; easing.type: Easing.InOutCubic } }
        readonly property color coreColor: gi <= 1 ? root.mix(root.cEco, root.cHybrid, Math.max(0, gi))
                                                   : root.mix(root.cHybrid, root.cUltimate, Math.min(1, gi - 1))

        property real hollow: root.noDgpu || root.mode === "eco" || (root.mode === "hybrid" && !root.dgpuAwake) ? 1 : 0     // no dGPU running
        Behavior on hollow { NumberAnimation { duration: 600 * c.ds; easing.type: Easing.InOutQuad } }

        // the reboot glyph, and the red warning glyph that takes its place while a serious problem lasts
        // (one leaves fully before the other comes in)
        readonly property bool glyphOn: root.pending !== "" && !c.holdGlyphs && !c.failShow && root.warnProblem === "" && warnOp < 0.02
        readonly property bool warnOn: root.warnProblem !== "" && !c.holdGlyphs && !c.failShow && glyphOp < 0.02
        property real warnOp: warnOn ? 1 : 0
        Behavior on warnOp { NumberAnimation { duration: 350 * c.ds; easing.type: Easing.InOutQuad } }
        // Slot marks: the red failure cross after "<X> failed", or a lime battery filled to a new charge
        // limit. One thing in the slot at a time: the reboot glyph steps out while a mark shows, and the
        // mark's clock holds before its slide until that glyph has gone. Timeline (ms from the start):
        // wait, slide (the cross InOutQuad, the battery an ease-in-out-back), fade in until its pulses,
        // two pulses (1 -> 0.4 -> 1, 280 ms per half), hold 2.2 s, 350 ms out.
        property bool failShow: false
        property real failOp: 0
        property real failIn: 0          // slide only (pulses don't move it)
        property int markKind: 0         // 0 cross, 1 battery, 2 padlock (markLevel 1 locked, 0 open), 3 not charging
        property real markLevel: 80
        property real markWait: 200
        property real markSlide: 350
        property real markPulse: 550
        property real markT0: 0
        property var mqAfter: null       // runs as the final text comes back after a marquee
        property real markFade: 1        // a marquee clears a mark still in the slot (300 ms) before it scrolls
        function startMark(kind, level, wait, slide, pulse) {
            markKind = kind; markLevel = level; markWait = wait; markSlide = slide
            markPulse = pulse >= 0 ? pulse : wait + slide
            markT0 = Date.now()
            failShow = true
        }
        function inOutQuad(u) { return u < 0.5 ? 2 * u * u : 1 - Math.pow(-2 * u + 2, 2) / 2 }
        function inOutSine(u) { return -(Math.cos(Math.PI * u) - 1) / 2 }
        function tickMark() {
            const now = Date.now()
            let t = c.ds > 0 ? now - markT0 : 1e9
            if (c.ds > 0 && t <= markWait && (glyphOp > 0.02 || warnOp > 0.02)) { markT0 = now - Math.min(t, Math.max(0, markWait - 1)); t = now - markT0 }
            const bat = markKind >= 1             // battery and padlock: back-ease slide
            const w0 = markWait, s1 = w0 + markSlide, p0 = Math.max(markPulse, w0 + 1)
            const h0 = p0 + 4 * 280, o0 = Math.max(h0, s1) + 2200, end = o0 + 350
            if (t >= end) { failShow = false; failOp = 0; failIn = 0; return }
            let inp = 0, op = 0
            if (t >= s1) inp = 1
            else if (t >= w0) {
                const u = (t - w0) / markSlide
                if (bat) {
                    const k2 = 1.70158 * 1.525
                    inp = u < 0.5 ? (Math.pow(2 * u, 2) * ((k2 + 1) * 2 * u - k2)) / 2
                                  : (Math.pow(2 * u - 2, 2) * ((k2 + 1) * (u * 2 - 2) + k2) + 2) / 2
                } else inp = inOutQuad(u)
            }
            const fadeEnd = Math.min(p0, w0 + 350)
            if (t < w0) op = 0
            else if (t < fadeEnd) op = inOutQuad((t - w0) / Math.max(1, fadeEnd - w0))
            else if (t < p0) op = 1
            else if (t < h0) {
                const kk = Math.floor((t - p0) / 280)
                const u = inOutSine((t - p0 - kk * 280) / 280)
                const from = kk % 2 === 0 ? 1 : 0.4, to = kk % 2 === 0 ? 0.4 : 1
                op = from + (to - from) * u
            } else op = 1
            if (t >= o0) { const u = inOutQuad((t - o0) / 350); op *= 1 - u; inp *= 1 - u }
            failOp = op * markFade; failIn = inp * markFade
        }
        FrameAnimation { running: c.failShow; onTriggered: c.tickMark() }
        property real glyphOp: glyphOn ? 1 : 0
        Behavior on glyphOp { NumberAnimation { duration: 350 * c.ds; easing.type: Easing.InOutQuad } }
        // Glyphs slide in from the right as they fade in, and back out as they fade out (7 units at
        // opacity 0). The reboot glyph also turns once clockwise as it appears (not on the way out).
        // While fading out they keep their last colour/kind: pending has already cleared by then.
        property color glyphColor: "transparent"
        property real glyphRot: 0
        // glyph slot (123,19): drawn at r 5 in the 130 x 38 design, scaled up to use the slot's room
        // (Fedora's panel is short, so at 1:1 they read small). Strokes scale with them.
        readonly property real glyphScale: 1.28
        // the slot sits 5 units right of the drawings' 123 (centre 128), so the longest words clear it
        readonly property real slotDX: 5
        function latchGlyph() {
            if (!root.pending) return
            glyphColor = root.modeColor(root.pending)
        }
        onGlyphOnChanged: if (glyphOn) { latchGlyph(); glyphSpin.restart() }
        Connections { target: root; function onPendingChanged() { c.latchGlyph() } }
        NumberAnimation { id: glyphSpin; target: c; property: "glyphRot"; from: -360; to: 0; duration: 900 * c.ds; easing.type: Easing.InOutCubic }

        // ---- power bar: a thin line under the label and glyph slot ----
        //   charging     battery charge rate, lime
        //   discharging  discharge rate, soft orange
        //   on AC, battery idle: the processor package draw (RAPL), dim white
        // Length sqrt(W / 200) (the adapter's rating). While it shows, the label, marquee and glyphs rise
        // 2.6 units and the orbit drops 1.3 so the ring's lowest edge meets the bar's (450 ms InOutCubic).
        // Length glides 1.3 s InOutSine, colour 600 ms; the first showing starts at its length.
        readonly property real orbitDrop: 34.7 - (19 + 13 + 1.4)
        property bool pwrShow: false
        property real pwrLift: pwrShow ? 1 : 0
        Behavior on pwrLift { enabled: !c.starting; NumberAnimation { duration: 450 * c.ds; easing.type: Easing.InOutCubic } }
        property bool pwrGlide: true
        property real pwrFrac: 0
        Behavior on pwrFrac { enabled: c.pwrGlide; NumberAnimation { duration: 1300 * c.ds; easing.type: Easing.InOutSine } }
        property color pwrColor: root.cEco
        Behavior on pwrColor { enabled: c.pwrGlide; ColorAnimation { duration: 600 * c.ds; easing.type: Easing.InOutSine } }
        property bool pwrStartPending: false
        NumberAnimation { id: pwrStartAnim; target: c; property: "pwrFrac"; duration: 1600 * c.ds; easing.type: Easing.InOutSine }
        readonly property real lift: -2.6 * pwrLift
        function updatePower() {
            const b = root.battery
            let W = 0, col = root.cEco
            if (b.present && b.flow === "charging" && b.watts > 0.5) { W = b.watts; col = root.cSilent }
            else if (b.present && b.flow === "discharging" && b.watts < -0.5) { W = -b.watts; col = root.cDrain }
            else if ((b.ac || !b.present) && b.draw >= 1) { W = b.draw; col = root.alpha(root.cEco, 0.55) }
            const show = W > 0
            const frac = Math.sqrt(Math.min(W, 200) / 200)
            if (show && pwrStartPending) {                 // start-up: fill from empty with the ring
                pwrStartPending = false
                pwrGlide = false; pwrColor = col; pwrFrac = 0; pwrGlide = true
                pwrStartAnim.stop(); pwrStartAnim.to = frac; pwrStartAnim.start()
            } else if (show && pwrLift <= 0) {             // first showing: no glide
                pwrGlide = false; pwrFrac = frac; pwrColor = col; pwrGlide = true
            } else if (show && !pwrStartAnim.running) {
                pwrFrac = frac; pwrColor = col
            }
            if (!show) pwrStartPending = false
            pwrShow = show
        }
        Connections { target: root; function onBatteryChanged() { c.updatePower() } }

        property real spin: 0
        property real yOff: 0
        property bool burntBusy: false

        // marquee: text too long for the label scrolls across the label and the glyph slot
        property bool marqueeOn: false
        property real mqX: 0
        property int mqDur: 5000
        readonly property int mqLoops: 2
        readonly property real mqSpeed: 55          // design units per second, constant (every marquee reads at one pace)
        property bool mqHold: false                 // glyphs leave the slot while text scrolls across it
        readonly property real labelW: 78        // one glyph in the slot, always

        // sequence parameters
        property int pulseCount: 2
        readonly property int quietHold: 900       // ms the text stays up in a no-pulse sequence (kbd.py "fade" matches)
        property string midText: ""
        property color midColor: "white"
        property string finText: ""
        property color finColor: "white"

        // ---- animation queue ----
        property var jobs: []
        property bool busy: false
        property int waitingQueueJobs: 0          // "queue" jobs not started yet: their glyphs wait for them
        readonly property bool holdGlyphs: marqueeOn || mqHold || waitingQueueJobs > 0
        property bool switchWaiting: false        // "Switching" is up, waiting for a requested change
        property int waitKind: 0                  // 0 GPU switch, 1 charge limit, 2 updates (polkit asking)
        readonly property int maxJobs: 6

        function enqueue(job) {
            const q = jobs.slice()
            // dGPU flips while waiting: on then off (or off then on) is no change, so both go
            if (job.kind === "dgpu" && q.length && q[q.length - 1].kind === "dgpu") {
                const prev = q.pop()
                if (prev.on !== job.on) { jobs = q; return }
            }
            // FN-Lock pressed again before its job played: only the latest state is worth showing
            if (job.kind === "fnlock") {
                const i = q.findIndex(j => j.kind === "fnlock")
                if (i >= 0) q.splice(i, 1)
            }
            q.push(job)
            while (q.length > maxJobs) q.shift()             // never build a long backlog
            jobs = q
            waitingQueueJobs = q.filter(j => j.kind === "queue" || j.kind === "blocked").length
            pump()
        }
        function pump() {
            if (busy || !jobs.length) return
            const q = jobs.slice()
            const job = q.shift()
            jobs = q
            waitingQueueJobs = q.filter(j => j.kind === "queue" || j.kind === "blocked").length
            busy = true
            if (!switchWaiting) root.saySoon("", "")
            if (job.kbd) root.kbd(job.kbd)
            if (job.kind === "authwait") {
                // polkit asking (face, fingerprint or key, then the password): "Verifying" pulses until it lets dnf in
                if (!root.updAuth && !root.adminAuth) { busy = false; pump(); return }
                switchWaiting = true
                waitKind = 2
                burntBusy = true
                midText = "Verifying"; midColor = root.cEco
                root.saySoon(midText, midColor)
                seqWaitIn.start()
            } else if (job.kind === "updating" && switchWaiting && waitKind === 2) {
                switchWaiting = false
                runFull("Updating", root.cBalanced, job.fin, job.finColor, true, 1)
            } else if (job.kind === "updating") {
                runFull("Updating", root.cBalanced, job.fin, job.finColor, false, 1)
            } else if (job.kind === "updated") {
                runFull("Updated", root.cSilent, job.fin, job.finColor, false, 2)
            } else if (job.kind === "switchwait" || job.kind === "limitwait") {
                // requested change: "Switching" comes in now (with the orbit spin for a GPU switch), then
                // pulses until it lands (continueWait)
                const gpu = job.kind === "switchwait"
                if (gpu ? !root.reqGpu : !root.limitApplying) { busy = false; pump(); return }
                switchWaiting = true
                waitKind = gpu ? 0 : 1
                burntBusy = true
                midText = "Switching"; midColor = root.cBurnt
                root.saySoon(midText, midColor)
                seqWaitIn.start()
                if (gpu) spinAnim.restart()
            } else if (job.kind === "live" && switchWaiting) {
                // landed while "Switching" was up: one more pulse, then the new mode (no second spin)
                switchWaiting = false
                finText = root.modeName(job.to); finColor = root.modeColor(job.to)
                root.saySoon("", "")
                seqWaitLand.start()
            } else if (job.kind === "charger") {
                switchWaiting = false
                // "Not charging" leaves its own mark in the glyph slot: a battery struck through (amber)
                marquee(mqSpan(job.text, root.cBurnt), job.fin, job.finColor,
                        job.text === "Not charging" ? () => c.startMark(3, 0, 200, 460, 550) : null)
            } else if (job.kind === "fnlock") {
                startMark(2, job.on ? 1 : 0, 220, 460, 460)    // the padlock comes in as "Fn Lk" rises
                runFull("Fn Lk", root.cEco, job.fin, job.finColor, false, 1)
                root.saySoon("Fn Lk", root.cEco, job.on ? "lock" : "unlock")
            } else if (job.kind === "limit") {
                switchWaiting = false
                if (job.once) {
                    // scrolls across the glyph slot, so the battery waits for it (as the cross does)
                    marquee(mqSpan("Charge to 100 % once", root.cSilent), job.fin, job.finColor,
                            () => c.startMark(1, job.to, 0, 460, 460))
                } else {
                    startMark(1, job.to, 220, 460, 460)        // in as "80 %" rises, pulsing with it
                    runFull(job.to + " %", root.cSilent, job.fin, job.finColor, false, 2)
                }
            } else if (job.kind === "live") {
                runFull("Switching", root.cBurnt, root.modeName(job.to), root.modeColor(job.to), true)
                spinAnim.restart()
            } else if (job.kind === "dgpu") {
                runFull(job.on ? "dGPU on" : "dGPU off", root.cBurnt, "Hybrid", root.cHybrid, false, 0)   // quiet: no pulses
            } else if (job.kind === "queue" && !job.marquee) { // standard reboot flow: original sequence
                runFull(root.modeName(job.to), root.modeColor(job.to), job.fin, job.finColor, false)
            } else if (job.kind === "queue") {                 // Hybrid -> Eco: marquee
                marquee(mqFill("{0}; Reboot or Open App", root.modeName(job.to), root.modeColor(job.to), root.cBurnt),
                        job.fin, job.finColor)
            } else if (job.kind === "blocked") {               // G-Helper couldn't undo a MUX write: say what boots next
                marquee(mqFill("Reboot; {0} queued", root.modeName(job.to), root.modeColor(job.to), root.cBurnt),
                        job.fin, job.finColor)
            } else if (job.kind === "cancel") {
                runFull("Cancelled", root.cBurnt, job.fin, job.finColor, false, 1)
            } else if (job.kind === "failed") {             // too long for the label at full size: marquee
                switchWaiting = false
                marquee(mqSpan(job.text, root.cRed), job.fin, job.finColor, () => c.startMark(0, 0, 200, 350, 550))
            } else if (job.kind === "cooling") {            // scrolls past once; "Fan fault" and the triangle stay
                switchWaiting = false
                marquee(mqSpan(root.coolingWhat + " fault, reset EC", root.cRed), job.fin, job.finColor)
            } else if (job.kind === "rest") {
                finText = root.restName(); finColor = root.restColor()
                label.opacity = 0
                seqApply.start()
            } else if (job.kind === "profname") {         // no dGPU: the label is the profile's
                finText = root.profileName(job.to); finColor = root.profileColor(job.to)
                label.opacity = 0
                seqApply.start()
            } else if (job.kind === "apply") {
                finText = root.modeName(job.to); finColor = root.modeColor(job.to)
                label.opacity = 0
                seqApply.start()
            } else {
                busy = false; pump()
            }
        }
        // the closing text; a fault that began or ended since the job was made goes by what is true now
        function land() {
            const now = root.cooling !== "" || finText === "Fan fault" || finText === "Temp fault"
            label.en = now ? root.restName() : finText
            label.color = now ? root.restColor() : finColor
        }
        function done() { busy = false; root.saySoon("", ""); pump() }
        // "Switching" is up: finish when the change's own job is next, pulse while it's still on its way,
        // or go back to the running mode if the request was dropped
        function continueWait() {
            const next = jobs.length ? jobs[0].kind : ""
            if (next === "live" || next === "failed" || next === "limit" || (waitKind === 2 && (next === "updating" || next === "cancel"))) { busy = false; pump(); return }
            const still = waitKind === 2 ? root.updAuth || root.adminAuth : waitKind === 1 ? root.limitApplying : root.reqGpu !== ""
            if (still && c.ds > 0) { seqWaitPulse.start(); return }
            switchWaiting = false
            finText = root.restName(); finColor = root.restColor()
            root.saySoon("", "")
            seqWaitBack.start()
        }
        function mqSpan(t, col) { return "<font color='" + col + "'>" + root.tr(t) + "</font>" }
        // a template's own words in one colour, what fills {0} in another ("Reboot; {0} queued")
        function mqFill(key, fill, fillCol, col) {
            const t = root.tr(key), i = t.indexOf("{0}")
            return mqSpan(t.slice(0, i), col) + mqSpan(fill, fillCol) + mqSpan(t.slice(i + 3), col)
        }
        function marquee(html, fin, finCol, after) {
            burntBusy = false
            mqAfter = after || null
            mqHold = true                       // every glyph leaves the slot while the label goes out
            mqText.text = html
            root.saySoon(html, (html.match(/color='([^']*)'/) || ["", root.cBurnt])[1])
            mqDur = Math.round((mq.width + mqText.implicitWidth) / mqSpeed * 1000)
            finText = fin; finColor = finCol
            seqMarquee.start()
        }

        function stopAll() { seqFull.stop(); seqApply.stop(); seqMarquee.stop(); spinAnim.stop(); spin = 0; marqueeOn = false
                             seqWaitIn.stop(); seqWaitPulse.stop(); seqWaitBack.stop(); seqWaitLand.stop(); switchWaiting = false
                             failShow = false; failOp = 0; failIn = 0; mqHold = false; mqAfter = null }
        function snap() {
            jobs = []; waitingQueueJobs = 0; busy = false
            stopAll()
            root.saySoon("", "")
            label.en = root.restName()
            label.color = root.restColor()
            label.opacity = 1
            yOff = 0
            burntBusy = false
        }
        function runFull(mt, mc, ft, fc, burnt, pulses) {
            pulseCount = pulses === undefined ? 2 : pulses
            midText = mt; midColor = mc; finText = ft; finColor = fc
            burntBusy = burnt
            root.saySoon(mt, mc)
            seqFull.start()
        }

        Connections {
            target: root
            function onSnapLabel() { c.snap() }
            function onAnim(job) { c.enqueue(job) }
        }
        Component.onCompleted: {
            console.warn("GPU Orbit: created", width, height, "k=", k, "vertical=", vertical)
            latchGlyph()
            root.screenName = Qt.binding(() => Screen.name)
            root.screenX = Qt.binding(() => Screen.virtualX)
            root.screenY = Qt.binding(() => Screen.virtualY)
            root.screenW = Qt.binding(() => Screen.width)
            root.screenH = Qt.binding(() => Screen.height)
            if (!root.shown) { appear = 0; root.folded = true }
            if (root.ready) { snap(); startFill() }
        }

        // "Switching" while a requested change is on its way
        SequentialAnimation {
            id: seqWaitIn
            onFinished: c.continueWait()
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 0; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: -8; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
            }
            ScriptAction { script: { label.en = c.midText; label.color = c.midColor; c.yOff = 8 } }
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 1; duration: 240 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: 0; duration: 240 * c.ds; easing.type: Easing.InOutCubic }
            }
            NumberAnimation { target: label; property: "opacity"; to: 0.4; duration: 280 * c.ds; easing.type: Easing.InOutSine }
            NumberAnimation { target: label; property: "opacity"; to: 1; duration: 280 * c.ds; easing.type: Easing.InOutSine }
        }
        SequentialAnimation {
            id: seqWaitPulse
            onFinished: c.continueWait()
            NumberAnimation { target: label; property: "opacity"; to: 0.4; duration: 280 * c.ds; easing.type: Easing.InOutSine }
            NumberAnimation { target: label; property: "opacity"; to: 1; duration: 280 * c.ds; easing.type: Easing.InOutSine }
        }
        SequentialAnimation {
            id: seqWaitBack
            onFinished: c.done()
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 0; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: -8; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
            }
            ScriptAction { script: { c.land(); c.yOff = 8; c.burntBusy = false } }
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 1; duration: 260 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: 0; duration: 260 * c.ds; easing.type: Easing.InOutCubic }
            }
        }
        SequentialAnimation {
            id: seqWaitLand
            onFinished: c.done()
            NumberAnimation { target: label; property: "opacity"; to: 0.4; duration: 280 * c.ds; easing.type: Easing.InOutSine }
            NumberAnimation { target: label; property: "opacity"; to: 1; duration: 280 * c.ds; easing.type: Easing.InOutSine }
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 0; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: -8; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
            }
            ScriptAction { script: { c.land(); c.yOff = 8; c.burntBusy = false } }
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 1; duration: 260 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: 0; duration: 260 * c.ds; easing.type: Easing.InOutCubic }
            }
        }

        NumberAnimation { id: spinAnim; target: c; property: "spin"; from: 0; to: 360; duration: 1600 * c.ds; easing.type: Easing.InOutCubic }

        SequentialAnimation {
            id: seqMarquee
            onFinished: c.done()
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 0; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: -8; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "markFade"; to: 0; duration: (c.failShow ? 300 : 0) * c.ds; easing.type: Easing.InOutQuad }
            }
            ScriptAction { script: { if (c.failShow) { c.failShow = false; c.failOp = 0; c.failIn = 0 }; c.markFade = 1 } }
            PauseAnimation { duration: 160 * c.ds }          // nothing sits on the text as it starts
            ScriptAction { script: { c.mqX = mq.width; c.marqueeOn = true } }
            NumberAnimation { target: c; property: "mqX"; from: mq.width; to: -mqText.implicitWidth
                              duration: c.mqDur * c.ds; loops: c.mqLoops; easing.type: Easing.Linear }
            ScriptAction { script: { c.marqueeOn = false; c.land(); c.yOff = 8
                                     if (c.mqAfter) { const f = c.mqAfter; c.mqAfter = null; f() }
                                     c.mqHold = false } }
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 1; duration: 260 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: 0; duration: 260 * c.ds; easing.type: Easing.InOutCubic }
            }
        }

        SequentialAnimation {
            id: seqFull
            onFinished: c.done()
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 0; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: -8; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
            }
            ScriptAction { script: { label.en = c.midText; label.color = c.midColor; c.yOff = 8 } }
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 1; duration: 240 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: 0; duration: 240 * c.ds; easing.type: Easing.InOutCubic }
            }
            NumberAnimation { target: label; property: "opacity"; to: 0.4; duration: (c.pulseCount > 0 ? 280 : 0) * c.ds; easing.type: Easing.InOutSine }
            NumberAnimation { target: label; property: "opacity"; to: 1;   duration: (c.pulseCount > 0 ? 280 : 0) * c.ds; easing.type: Easing.InOutSine }
            PauseAnimation { duration: (c.pulseCount === 0 ? c.quietHold : 0) * c.ds }     // no pulses: just hold the text
            NumberAnimation { target: label; property: "opacity"; to: 0.4; duration: (c.pulseCount > 1 ? 280 : 0) * c.ds; easing.type: Easing.InOutSine }
            NumberAnimation { target: label; property: "opacity"; to: 1;   duration: (c.pulseCount > 1 ? 280 : 0) * c.ds; easing.type: Easing.InOutSine }
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 0; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: -8; duration: 220 * c.ds; easing.type: Easing.InOutCubic }
            }
            ScriptAction { script: { c.land(); c.yOff = 8; c.burntBusy = false } }
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 1; duration: 260 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: 0; duration: 260 * c.ds; easing.type: Easing.InOutCubic }
            }
        }

        SequentialAnimation {
            id: seqApply
            onFinished: c.done()
            ScriptAction { script: { c.land(); c.yOff = 8 } }
            ParallelAnimation {
                NumberAnimation { target: label; property: "opacity"; to: 1; duration: 260 * c.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: c; property: "yOff"; to: 0; duration: 260 * c.ds; easing.type: Easing.InOutCubic }
            }
            NumberAnimation { target: label; property: "opacity"; to: 0.4; duration: 280 * c.ds; easing.type: Easing.InOutSine }
            NumberAnimation { target: label; property: "opacity"; to: 1;   duration: 280 * c.ds; easing.type: Easing.InOutSine }
            NumberAnimation { target: label; property: "opacity"; to: 0.4; duration: 280 * c.ds; easing.type: Easing.InOutSine }
            NumberAnimation { target: label; property: "opacity"; to: 1;   duration: 280 * c.ds; easing.type: Easing.InOutSine }
        }

        MouseArea {
            enabled: root.shown
            id: hit
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            // as on Windows: left click = GPU Orbit's menu (again to close it), right click = G-Helper's
            // window. Plasma's own entries: the "Widget settings" tile, or panel edit mode.
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onClicked: mouse => {
                if (mouse.button === Qt.LeftButton) { root.ghPoll(); orbitMenu.toggle() }
                else { if (orbitMenu.visible) orbitMenu.close(); root.openHelper() }
            }
        }
        OrbitMenu { id: orbitMenu; anchorItem: hit; orbit: root; Component.onCompleted: root.menuRef = orbitMenu }

        // ---- drawing, in a 140x48 (or 48x48) design space scaled to the panel ----
        Item {
            id: stage
            // turned: the top left corner goes to the top right, so x is the right side of the lying-down drawing
            x: c.vertical ? (c.width + 38 * c.k) / 2 + c.appearSign * 8 * c.k * (1 - c.appearE) : c.inset
            y: c.vertical ? c.inset : c.inset + c.appearSign * 8 * c.k * (1 - c.appearE)
            rotation: c.vertical ? 90 : 0
            opacity: c.smooth(Math.max(0, Math.min(1, (c.appear - 0.25) / 0.75)))
            width: c.unitW
            height: 38
            scale: c.k
            transformOrigin: Item.TopLeft


            Item {
                id: orbit
                y: c.orbitDrop * c.pwrLift
                width: 38; height: 38
                transform: Rotation { origin.x: 19; origin.y: 19; angle: c.spin }

                Shape {
                    anchors.fill: parent
                    antialiasing: true
                    preferredRendererType: Shape.CurveRenderer

                    // breathing glow for segments a requested profile will add (under the track)
                    ShapePath { strokeColor: root.alpha(root.profileColor(c.breathTo), c.glowAlpha(0)); strokeWidth: 2.8; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        PathAngleArc { centerX: 19; centerY: 19; radiusX: 13; radiusY: 13; startAngle: -84; sweepAngle: 108 } }
                    ShapePath { strokeColor: root.alpha(root.profileColor(c.breathTo), c.glowAlpha(1)); strokeWidth: 2.8; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        PathAngleArc { centerX: 19; centerY: 19; radiusX: 13; radiusY: 13; startAngle: 36; sweepAngle: 108 } }
                    ShapePath { strokeColor: root.alpha(root.profileColor(c.breathTo), c.glowAlpha(2)); strokeWidth: 2.8; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        PathAngleArc { centerX: 19; centerY: 19; radiusX: 13; radiusY: 13; startAngle: 156; sweepAngle: 108 } }
                    ShapePath { strokeColor: Qt.rgba(1,1,1,0.09); strokeWidth: 2.8; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        PathAngleArc { centerX: 19; centerY: 19; radiusX: 13; radiusY: 13; startAngle: -84; sweepAngle: 108 } }
                    ShapePath { strokeColor: Qt.rgba(1,1,1,0.09); strokeWidth: 2.8; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        PathAngleArc { centerX: 19; centerY: 19; radiusX: 13; radiusY: 13; startAngle: 36; sweepAngle: 108 } }
                    ShapePath { strokeColor: Qt.rgba(1,1,1,0.09); strokeWidth: 2.8; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        PathAngleArc { centerX: 19; centerY: 19; radiusX: 13; radiusY: 13; startAngle: 156; sweepAngle: 108 } }

                    ShapePath { strokeColor: c.orbColor(0); strokeWidth: c.orbWidth(0); fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        PathAngleArc { centerX: 19; centerY: 19; radiusX: c.orbR(0); radiusY: c.orbR(0); startAngle: c.orbStart(0); sweepAngle: c.orbSweep(0) } }
                    ShapePath { strokeColor: c.orbColor(1); strokeWidth: c.orbWidth(1); fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        PathAngleArc { centerX: 19; centerY: 19; radiusX: c.orbR(1); radiusY: c.orbR(1); startAngle: c.orbStart(1); sweepAngle: c.orbSweep(1) } }
                    ShapePath { strokeColor: c.orbColor(2); strokeWidth: c.orbWidth(2); fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        PathAngleArc { centerX: 19; centerY: 19; radiusX: c.orbR(2); radiusY: c.orbR(2); startAngle: c.orbStart(2); sweepAngle: c.orbSweep(2) } }

                    // GPU core
                    ShapePath {
                                                strokeColor: root.mix(c.coreColor, root.cHybrid, c.orbNear)
                        strokeWidth: 1.5
                        fillColor: c.orbNear > 0 ? Qt.rgba(c.coreColor.r + (root.cHybrid.r - c.coreColor.r) * c.orbNear, c.coreColor.g + (root.cHybrid.g - c.coreColor.g) * c.orbNear,
                                                           c.coreColor.b + (root.cHybrid.b - c.coreColor.b) * c.orbNear, (1 - 0.85 * c.hollow) + 0.85 * c.hollow * c.orbNear)
                                                : root.alpha(c.coreColor, 1 - 0.85 * c.hollow)
                        PathAngleArc { centerX: 19; centerY: 19; startAngle: 0; sweepAngle: 360; moveToStart: true
                                       radiusX: (4.8 + 2.1 * c.gi) + (3.4 - (4.8 + 2.1 * c.gi)) * c.orbNear; radiusY: radiusX }
                    }
                }
            }


            Item {
                visible: true
                x: 38; y: c.lift
                width: c.labelW; height: 38
                clip: true
                Text {
                    id: label
                    anchors.centerIn: parent
                    width: parent.width - 6; height: parent.height
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter        // a long word is drawn smaller: in the middle, not at the top of its line
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 12
                    anchors.horizontalCenterOffset: 0
                    anchors.verticalCenterOffset: c.yOff + 0.5
                    property string en: "Hybrid"        // kept in English; drawn in the chosen language
                    text: root.tr(en)
                    color: root.cHybrid
                    font.family: root.uiFont
                    font.pixelSize: 19
                    font.weight: root.uiWeight
                    font.letterSpacing: 0.2
                    renderType: Text.QtRendering
                }
            }

            // reboot-flow marquee: scrolls across the label + glyph area, edges fade out
            Item {
                id: mq
                visible: c.marqueeOn
                x: 38; y: c.lift
                width: 92; height: 38
                layer.enabled: visible
                layer.textureSize: Qt.size(Math.ceil(width * c.k * c.dpr), Math.ceil(height * c.k * c.dpr))
                layer.effect: OpacityMask { maskSource: mqMask }
                Text {
                    id: mqText
                    x: c.mqX
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.verticalCenterOffset: 0.5
                    textFormat: Text.StyledText
                    color: root.cBurnt
                    font.family: root.uiFont
                    font.pixelSize: 19
                    font.weight: Font.Medium
                    font.letterSpacing: 0.2
                    renderType: Text.QtRendering
                }
            }
            Rectangle {
                id: mqMask
                visible: false
                width: mq.width; height: mq.height
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0;  color: "transparent" }
                    GradientStop { position: 0.16; color: "white" }
                    GradientStop { position: 0.84; color: "white" }
                    GradientStop { position: 1.0;  color: "transparent" }
                }
            }


            // reboot-pending glyph (drawn, so it stays crisp at any panel size)
            Shape {
                visible: true
                anchors.fill: parent
                opacity: c.glyphOp
                transform: [ Scale { origin.x: 123; origin.y: 19; xScale: c.glyphScale; yScale: c.glyphScale }, Rotation { origin.x: 123; origin.y: 19; angle: c.glyphRot }, Translate { x: 7 * (1 - c.glyphOp); y: c.lift }, Translate { x: c.slotDX } ]
                antialiasing: true
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeColor: c.glyphColor
                    strokeWidth: 1.6; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                    PathAngleArc { centerX: 123; centerY: 19; radiusX: 5; radiusY: 5; startAngle: -40; sweepAngle: 290 }
                }
                ShapePath {
                    strokeColor: c.glyphColor
                    strokeWidth: 1.6; fillColor: "transparent"; capStyle: ShapePath.RoundCap; joinStyle: ShapePath.RoundJoin
                    startX: 118.9; startY: 13.4
                    PathLine { x: 121.3; y: 14.3 }
                    PathLine { x: 120.1; y: 16.6 }
                }
            }

            // warning (red #ff453a): outlined triangle with an exclamation mark, while a serious problem lasts
            Shape {
                visible: c.warnOp > 0
                anchors.fill: parent
                opacity: c.warnOp
                transform: [ Scale { origin.x: 123; origin.y: 19; xScale: c.glyphScale; yScale: c.glyphScale }, Translate { x: 7 * (1 - c.warnOp); y: c.lift }, Translate { x: c.slotDX } ]
                antialiasing: true
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeColor: "#ff453a"; strokeWidth: 1.4; fillColor: "transparent"
                    capStyle: ShapePath.RoundCap; joinStyle: ShapePath.RoundJoin
                    startX: 123; startY: 13.6
                    PathLine { x: 128.6; y: 23.4 }
                    PathLine { x: 117.4; y: 23.4 }
                    PathLine { x: 123; y: 13.6 }
                    PathMove { x: 123; y: 17.2 }
                    PathLine { x: 123; y: 19.5 }
                }
                ShapePath {
                    strokeColor: "transparent"; fillColor: "#ff453a"
                    PathAngleArc { centerX: 123; centerY: 21.4; radiusX: 0.75; radiusY: 0.75; startAngle: 0; sweepAngle: 360 }
                }
            }

            // failure cross (red), same slot and slide as the reboot glyph
            Shape {
                visible: c.failOp > 0 && c.markKind === 0
                anchors.fill: parent
                opacity: c.failOp
                transform: [ Scale { origin.x: 123; origin.y: 19; xScale: c.glyphScale; yScale: c.glyphScale }, Translate { x: 7 * (1 - c.failIn); y: c.lift }, Translate { x: c.slotDX } ]
                antialiasing: true
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeColor: root.cRed; strokeWidth: 1.8; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                    startX: 119.6; startY: 15.6
                    PathLine { x: 126.4; y: 22.4 }
                }
                ShapePath {
                    strokeColor: root.cRed; strokeWidth: 1.8; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                    startX: 126.4; startY: 15.6
                    PathLine { x: 119.6; y: 22.4 }
                }
            }

            // battery mark (lime) after a charge-limit change: body, nub, level filled to the new limit
            Item {
                visible: c.failOp > 0 && c.markKind === 1
                anchors.fill: parent
                opacity: c.failOp
                transform: [ Scale { origin.x: 123; origin.y: 19; xScale: c.glyphScale; yScale: c.glyphScale }, Translate { x: 7 * (1 - c.failIn); y: c.lift }, Translate { x: c.slotDX } ]
                BatteryGlyph { x: 117.6; y: 19 - height / 2; width: 11.2; mode: "normal"; level: c.markLevel; color: root.cSilent; strokePx: 1.0 }
            }

            // padlock after an FN-Lock toggle (white): body, and a shackle that closes or swings open
            Item {
                visible: c.failOp > 0 && c.markKind === 2
                anchors.fill: parent
                opacity: c.failOp
                transform: [ Scale { origin.x: 123; origin.y: 19; xScale: c.glyphScale; yScale: c.glyphScale }, Translate { x: 7 * (1 - c.failIn); y: c.lift }, Translate { x: c.slotDX } ]
                Rectangle { x: 119.4; y: 18.2; width: 7.6; height: 5.6; radius: 1.3; color: root.cEco; antialiasing: true }
                Shape {
                    anchors.fill: parent
                    antialiasing: true
                    preferredRendererType: Shape.CurveRenderer
                    // shackle: an arch over the body; open = raised, right leg still in the body, left leg free
                    transform: Translate { y: c.markLevel >= 1 ? 0 : -1.3 }
                    ShapePath {
                        strokeColor: root.cEco; strokeWidth: 1.3; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        startX: 121.1; startY: c.markLevel >= 1 ? 18.4 : 16.9
                        PathLine { x: 121.1; y: 16.2 }
                        PathArc { x: 125.3; y: 16.2; radiusX: 2.1; radiusY: 2.1; direction: PathArc.Clockwise }
                        PathLine { x: 125.3; y: c.markLevel >= 1 ? 18.4 : 19.7 }
                    }
                }
                // keyhole (cut-out look in the card colour)
                Rectangle { x: 122.65; y: 19.9; width: 1.1; height: 2.1; radius: 0.55; color: "#1c1b1f"; opacity: 0.85; antialiasing: true }
            }

            // "Not charging" (amber): an empty battery struck through (the menu's Power icon draws the same shape)
            Item {
                visible: c.failOp > 0 && c.markKind === 3
                anchors.fill: parent
                opacity: c.failOp
                transform: [ Scale { origin.x: 123; origin.y: 19; xScale: c.glyphScale; yScale: c.glyphScale }, Translate { x: 7 * (1 - c.failIn); y: c.lift }, Translate { x: c.slotDX } ]
                BatteryGlyph { x: 117.6; y: 19 - height / 2; width: 11.2; mode: "off"; color: root.cBurnt; gapColor: "#1c1b1f"; strokePx: 1.0 }
            }

            // power bar
            Rectangle {
                visible: c.pwrLift > 0
                x: 38; y: 33.2; width: 95; height: 1.5; radius: 0.75
                color: Qt.rgba(1, 1, 1, 0.09)
                opacity: c.pwrLift
                antialiasing: true
            }
            Rectangle {
                visible: c.pwrLift > 0
                x: 38; y: 33.2; height: 1.5; radius: 0.75
                width: Math.max(1.5, 95 * c.pwrFrac)
                color: c.pwrColor
                opacity: c.pwrLift
                antialiasing: true
            }

            // (once the fallback on a vertical panel: an underline instead of text; the widget is turned there now)
            Rectangle {
                visible: false
                x: 11; y: 36; width: 16; height: 2; radius: 1
                color: c.burntBusy ? root.cBurnt : (root.pending ? root.modeColor(root.pending) : "transparent")
                opacity: c.burntBusy ? 1 : c.glyphOp
            }
        }
    }
}

// GPU Orbit pop-up menu: a card that grows out of the widget (port of the Windows menu).
//   row 1: GPU mode pill (target mode colour) with < >      row 2: power profile pill with < >
//   rows 3-4: battery Health (or the charge-limit slider) and Power bar pills (BarPill.qml)
//   then two-per-row tiles: GPU Orbit's own + every G-Helper Linux tray entry not in a pill.
// All G-Helper actions go through ghmenu.py (root.ghClick); this file only draws, animates and sends clicks.
// Sizes, colours, timings and easing follow gpu-orbit.wh.cpp.

import QtQuick
import QtQuick.Shapes
import QtQuick.Layouts
import org.kde.plasma.core as PlasmaCore
import org.kde.kirigami as Kirigami

PlasmaCore.Dialog {
    id: dlg

    property Item anchorItem          // the widget
    property var orbit                // main.qml root (state, ghItems, ghClick, ...)

    visualParent: anchorItem
    location: orbit ? orbit.panelLocation : PlasmaCore.Types.BottomEdge
    type: PlasmaCore.Dialog.PopupMenu
    backgroundHints: PlasmaCore.Dialog.NoBackground
    hideOnWindowDeactivate: false     // we animate the close ourselves on deactivation
    flags: Qt.WindowStaysOnTopHint
    visible: false

    // a panel at the top of the screen opens the card downward; at the bottom, upward (as on Windows)
    readonly property bool fromTop: location === PlasmaCore.Types.TopEdge
    // a panel on the left or right: the card stands beside it, level with the widget's foot, and slides out from it; the pad and
    // the settings card go on its far side (as on Windows). It is built as for a bottom panel: rows from the foot up.
    readonly property bool sideways: location === PlasmaCore.Types.LeftEdge || location === PlasmaCore.Types.RightEdge
    readonly property bool fromLeft: location === PlasmaCore.Types.LeftEdge
    // what Plasma places the card from: the widget, or on a side panel a stand-in as tall as the card ending at the widget's foot
    // (Plasma centres a side popup on its visual parent)
    property Item cardAnchor: Item {
        parent: dlg.anchorItem
        width: dlg.anchorItem ? dlg.anchorItem.width : 0
        height: dlg.stageH
        y: dlg.anchorItem ? dlg.anchorItem.height - dlg.stageH : 0
    }
    readonly property real ds: Kirigami.Units.longDuration > 0 ? 1 : 0
    readonly property real gap: 10
    property bool open: false         // shown and not closing
    property bool closing: false

    // ---- palette (Windows port) ----
    readonly property color cInk: "#1b1b1f"
    readonly property color cCard: Qt.rgba(0x1c / 255, 0x1b / 255, 0x1f / 255, 0.98)
    readonly property color cTileOff: "#2b2930"
    readonly property color cTileOn: "#d0bcff"
    readonly property color cTextOn: "#381e72"
    readonly property color cTextOff: "#e6e1e5"
    readonly property color cSubOff: "#cac4d0"
    readonly property string iconFont: "Material Symbols Rounded"
    readonly property string textFont: orbit ? orbit.uiFont : "Google Sans Flex"

    // nine languages (Lang.js): kept in English, said in the chosen one
    function tr(s) { return orbit ? orbit.tr(s) : s }
    function profileColor(p) { return p === 0 ? orbit.cSilent : p === 2 ? orbit.cTurbo : orbit.cBalanced }

    // ---------------------------------------------------------------- open / close
    // rows are up ~560 ms after opening; until then text changes are just set, not animated
    property bool settled: false
    property int keyPill: 0          // which pill the arrow keys drive (0 GPU, 1 profile)
    property bool keyNav: false      // show the selection ring once the keyboard is used
    function toggle() { if (open) close(); else show() }
    function show() {
        closeAnim.stop()
        closing = false
        syncTiles()
        loadLayout(); updateAvail()
        editing = false; padE = 0; moving = false; dragKey = ""; padDlg.visible = false
        setOn = false; setE = 0; setDlg.visible = false; settingsCard.reset()
        keyPill = 0; keyNav = false
        settled = false; settleT.restart()
        if (powerBar) { powerBar.tailShown = false; powerBar.tailE = 0 }
        lastSource = ""
        batSlider = false; batConfirm = false; batDragging = false; limPress = false
        barLimit = -1
        // Plasma places the popup from the panel's geometry when the visual parent is set: set it afresh,
        // so a screen added, removed or rearranged since the last open can't leave a stale position
        visualParent = null
        visualParent = sideways ? cardAnchor : anchorItem
        visible = true
        open = true
        Qt.callLater(place)
        requestActivate()
        content.forceActiveFocus()
        playOpen()
    }
    function close() {
        if (!visible || closing) return
        if (editing) { editing = false; saveLayout() }
        open = false
        openAnim.stop()
        // the pad and the settings card stay as they are and close with the card (see closeAnim)
        if (ds === 0) { sideAway(); visible = false; return }
        closing = true
        closeAnim.start()
    }
    // After Plasma has placed it: if the card isn't on the widget's own screen, next to the widget, put it
    // there ourselves (centred on the widget, clamped to the screen, the gap from the panel edge).
    function place() {
        if (!visible || !anchorItem || !orbit || orbit.screenW <= 0) return
        const sx = orbit.screenX, sy = orbit.screenY, sw = orbit.screenW, sh = orbit.screenH
        const a = anchorItem.mapToGlobal(0, 0)
        const ax = a.x + anchorItem.width / 2
        const onScreen = x >= sx - 1 && y >= sy - 1 && x + width <= sx + sw + 1 && y + height <= sy + sh + 1
        if (sideways) {             // beside the panel, its foot level with the widget's, inside the screen
            const wantX = Math.round(fromLeft ? a.x + anchorItem.width + gap : a.x - width - gap)
            const wantY = Math.round(Math.max(sy, Math.min(sy + sh - height, a.y + anchorItem.height - height)))
            if (onScreen && Math.abs(x - wantX) < 80 && Math.abs(y - wantY) < 80) return
            console.warn("GPU Orbit: menu was at " + x + "," + y + ": moved to " + wantX + "," + wantY + " (side panel)")
            x = wantX; y = wantY
            return
        }
        const nearX = Math.abs(x + width / 2 - ax) <= width / 2 + 2
        const nearY = fromTop ? Math.abs(y - (a.y + anchorItem.height)) < 80 : Math.abs(y + height - a.y) < 80
        if (onScreen && nearX && nearY) return
        const nx = Math.round(Math.max(sx, Math.min(sx + sw - width, ax - width / 2)))
        const ny = Math.round(fromTop ? Math.max(sy, a.y + anchorItem.height + gap)
                                      : Math.min(sy + sh - height, a.y - height - gap))
        console.warn("GPU Orbit: menu was at " + x + "," + y + " (screen " + sx + "," + sy + " " + sw + "x" + sh
                     + ", widget " + Math.round(a.x) + "," + Math.round(a.y) + "): moved to " + nx + "," + ny)
        x = nx; y = ny
    }
    // The pad and the settings card: beside the card, on its left unless there is no room there (as Windows' PlaceStage),
    // with their bottom edge on the card's (top edge under a top panel), as on Windows' one stage. Placed here rather
    // than by Plasma, which lines up neither edge when the heights differ.
    property bool sideRight: false
    // Plasma places them as it places the card, from the panel's edge, using a stand-in item beside the widget as their visual
    // parent: KWin then treats all three windows alike, so their edges on the panel's side meet (it moved the card 5 px
    // and not the side windows when these were placed by position). Each side window has the card's own margins.
    property Item sideAnchor: Item { parent: dlg.anchorItem; width: dlg.cardW + dlg.padGap; height: dlg.anchorItem ? dlg.anchorItem.height : 0 }
    function placeSides() {
        if (!visible || !anchorItem) return
        const sx = orbit && orbit.screenW > 0 ? orbit.screenX : -1e6
        const sw = orbit && orbit.screenW > 0 ? orbit.screenW : 2e6
        const left = x + cardX - (cardW + padGap)
        if (sideways) {
            sideRight = fromLeft
            const sxn = Math.round(sideRight ? x + cardX + cardW : left)
            const top = orbit && orbit.screenH > 0 ? orbit.screenY : -1e6
            const bottom = orbit && orbit.screenH > 0 ? orbit.screenY + orbit.screenH : 2e6
            for (const d of [padDlg, setDlg]) {
                if (d.visualParent) d.visualParent = null
                // bottoms level with the card's (the widget's foot); one too tall for the room above goes down as far as it must
                const h = d.mainItem.height
                const sy = Math.round(Math.max(top, Math.min(bottom - h, y + card.height - h)))
                if (d.x !== sxn) d.x = sxn
                if (d.y !== sy) d.y = sy
            }
            const a = anchorItem.mapToGlobal(0, 0)
            const line = "side panel: menu " + x + "," + y + " " + width + "x" + height + " | widget " + Math.round(a.x) + "," + Math.round(a.y)
                       + " " + anchorItem.width + "x" + anchorItem.height + " | stand-in y " + cardAnchor.y + " h" + cardAnchor.height
                       + " | settings " + setDlg.x + "," + setDlg.y + " h" + setDlg.height
            if (line !== sideLog) { sideLog = line; sideLogT.restart() }
            return
        }
        sideRight = left < sx && x + cardX + cardW + padGap + cardW <= sx + sw
        const nx = Math.round(sideRight ? x + cardX + cardW : left)
        const ax = Math.round(nx - anchorItem.mapToGlobal(0, 0).x)
        if (sideAnchor.x !== ax) {
            sideAnchor.x = ax
            for (const d of [padDlg, setDlg]) if (d.visible) { d.visualParent = null; d.visualParent = sideAnchor }
        }
        // where the widget thinks things are, to compare with KWin's own figures (one line per change)
        const line = "menu " + x + "," + y + " " + width + "x" + height + " margins " + (dlg.margins ? dlg.margins.top + "/" + dlg.margins.bottom : "-")
                   + " card y+" + cardY + " h" + cardH + " | pad " + padDlg.x + "," + padDlg.y + " h" + padDlg.height + (padDlg.visible ? "" : " (hidden)")
                   + " | settings " + setDlg.x + "," + setDlg.y + " h" + setDlg.height + (setDlg.visible ? "" : " (hidden)")
                   + " | anchor y " + (anchorItem ? Math.round(anchorItem.mapToGlobal(0, 0).y) + " h" + anchorItem.height : "-")
        if (line !== sideLog) { sideLog = line; sideLogT.restart() }
    }
    property string sideLog: ""
    property Timer sideLogT: Timer { interval: 700; onTriggered: console.warn("GPU Orbit: sides: " + dlg.sideLog) }
    onXChanged: Qt.callLater(placeSides)
    onYChanged: Qt.callLater(placeSides)
    onCardHChanged: Qt.callLater(placeSides)
    onPadHChanged: Qt.callLater(placeSides)
    property Timer sideCheck: Timer { interval: 60; onTriggered: dlg.placeSides() }      // once more, after the window maps
    signal rowsAppear()
    function playOpen() {
        card.opacity = 0
        cardShift.y = sideways ? 0 : fromTop ? -18 : 18
        cardShift.x = sideways ? (fromLeft ? -18 : 18) : 0
        cardScale.xScale = cardScale.yScale = 0.94
        openAnim.start()
        rowsAppear()
        refreshBattery()
        refreshUpdates()
        for (const b of [healthBar, powerBar, updBar]) {
            if (!b.parent.visible) continue
            b.sweepDelay = (40 + 45 * b.rowOrder + 60) * ds
            b.sweepMs = 480
            b.openSweep()
        }
    }
    onActiveChanged: if (!active && open) focusT.restart()      // light dismiss, still animated


    // ---------------------------------------------------------------- tiles model
    // Kept stable (updated in place) so colour changes animate and hover state survives the 5 s poll.

    function ghEntry(prefix) {
        const items = orbit ? orbit.ghItems : []
        for (const it of items) if (!it.sep && it.label.indexOf(prefix) === 0) return it
        return null
    }
    function isPillEntry(label) {
        return label === "Silent" || label === "Balanced" || label === "Turbo"
            || label.indexOf("GPU:") === 0 || label.indexOf("dGPU:") === 0
            || label === "Settings"      // opens the same main window as the G-Helper tile
    }
    function ghIconFor(label) {
        if (label === "Settings") return "tune"
        if (label === "FN-Lock") return "lock"
        if (label === "On-screen keyboard") return "keyboard_keys"
        return "toggle_on"
    }
    function ghSubFor(label) {
        if (label === "Settings") return "Extra settings"
        if (label === "On-screen keyboard") return "Show keyboard"
        return "Run"
    }
    function tileList() {
        const sync = orbit.kbSync, flash = orbit.dgpuKbd
        // keyboards that can't animate (one fixed colour, or set by firmware) have no sync; no dGPU, no flash
        const lights = !orbit.device || orbit.device.lights !== false
        const out = []
        if (lights) out.push({ key: "kb", icon: "keyboard", title: "Keyboard sync", sub: sync ? "On" : "Off", on: sync, en: true, ghId: -1, ghLabel: "" })
        if (lights && !orbit.noDgpu)
            out.push({ key: "flash", icon: "light_mode", title: "dGPU flash", sub: !sync ? "Needs keyboard sync" : flash ? "On" : "Off",
                       on: sync && flash, en: sync, ghId: -1, ghLabel: "" })
        out.push({ key: "open", icon: "open_in_new", title: "G-Helper", sub: "Open window", on: false, en: true, ghId: -1, ghLabel: "" })
        for (const it of (orbit.ghItems || [])) {
            if (it.sep || isPillEntry(it.label)) continue
            const toggle = it.checked !== null && it.checked !== undefined
            out.push({ key: "gh:" + it.label,
                       icon: it.label === "FN-Lock" ? (it.checked ? "lock" : "lock_open") : ghIconFor(it.label), title: it.label,
                       sub: toggle ? (it.checked ? "On" : "Off") : ghSubFor(it.label),
                       on: toggle && it.checked === true, en: it.enabled, ghId: it.id, ghLabel: it.label })
        }
        return out
    }
    function syncTiles() {
        if (!orbit) return
        const list = tileList()
        let same = list.length === tileModel.count
        for (let i = 0; same && i < list.length; i++) same = tileModel.get(i).key === list[i].key
        if (!same) {
            tileModel.clear()
            for (const t of list) tileModel.append(t)
            updateAvail()
            return
        }
        for (let i = 0; i < list.length; i++)
            for (const k of ["icon", "title", "sub", "on", "en", "ghId", "ghLabel"])
                if (tileModel.get(i)[k] !== list[i][k]) tileModel.setProperty(i, k, list[i][k])
    }
    function tileClicked(key, ghId, ghLabel) {
        if (key === "kb") orbit.setKeyboardSync(!orbit.kbSync)
        else if (key === "flash") orbit.setDgpuKeyboard(!orbit.dgpuKbd)
        else if (key === "open") { close(); orbit.openHelper() }
        else if (key.indexOf("gh:") === 0) {
            orbit.ghClick(ghId, ghLabel)
            if (ghLabel === "On-screen keyboard") close()
        }
        syncTiles()
    }

    // ---------------------------------------------------------------- pills
    readonly property var gpuOrder: ["eco", "hybrid", "ultimate"]
    readonly property var gpuPrefix: ({ eco: "GPU: Eco", hybrid: "GPU: Standard", ultimate: "GPU: Ultimate" })
    // shown: what was just requested, else what's queued, else what's running
    readonly property string gpuShown: orbit ? (orbit.reqGpu || orbit.pending || orbit.mode) : "hybrid"
    // One step from the shown mode. Arrows are disabled only at the ends of the row or when G-Helper has
    // the entry disabled, never because of the current GPU mode: what can't apply live goes through the
    // reboot flow (e.g. Ultimate -> Hybrid -> Eco queues for the next boot).
    function gpuTarget(dir) {
        const i = gpuOrder.indexOf(gpuShown) + dir
        return i < 0 || i >= gpuOrder.length ? "" : gpuOrder[i]
    }
    function gpuStep(dir) {   // the G-Helper entry for that step, or null
        const t = gpuTarget(dir)
        if (!t) return null
        const e = ghEntry(gpuPrefix[t])
        return e && e.enabled ? e : null
    }
    function gpuGo(dir) { const e = gpuStep(dir); if (e) orbit.requestGpu(gpuTarget(dir), e) }
    readonly property var profNames: ["Silent", "Balanced", "Turbo"]
    readonly property int profShown: orbit ? (orbit.reqProfile >= 0 ? orbit.reqProfile : orbit.profile) : 1
    function profGo(dir) {
        const e = profStep(dir)
        if (!e) return
        const t = profShown + dir
        profPill.stripesStart(profileColor(profShown), profileColor(t))
        orbit.requestProfile(t, e)
    }
    function profStep(dir) {
        const i = profShown + dir
        if (i < 0 || i > 2) return null
        const e = ghEntry(profNames[i])
        return e && e.enabled && e.label === profNames[i] ? e : null
    }

    // ---------------------------------------------------------------- layout (edit mode)
    // The card's items flow in two columns: pills and bars take a whole row, tiles half. The order, and
    // what's hidden in the spare pad, is saved in the widget's config (menuLayout, JSON {shown, spare}).
    // Items that come and go (G-Helper entries, no battery) keep their place for when they're back.
    property bool editing: false
    property real editE: editing ? 1 : 0
    Behavior on editE { NumberAnimation { duration: 260 * dlg.ds; easing.type: Easing.InOutCubic } }
    property real padE: 0                     // the spare pad (grows with editing, after the slide)
    property bool moving: false               // slots animate their moves (edit mode, and just after)
    property var layoutShown: []
    property var layoutSpare: []
    property var avail: ["gpu", "prof"]
    property string dragKey: ""
    property string lastHover: ""
    readonly property real em: 14             // room round the card for the edit circle
    readonly property real cardW: 344
    readonly property real padGap: 12
    readonly property real innerW: cardW - 24
    // 4 columns, one rule for every item: 4 cells show everything; 2 cells the title and at most two
    // details (each item says which go first); 1 cell (tiles only) just the icon
    readonly property real cellW: (innerW - 24) / 4
    property var sizes: ({})
    function wideKey(k) { return k === "gpu" || k === "prof" || k === "health" || k === "power" || k === "upd" }
    function spanOptions(k) { return wideKey(k) ? [2, 4] : [1, 2, 4] }
    function spanOf(k) {
        const o = spanOptions(k), n = sizes[k]
        return o.indexOf(n) >= 0 ? n : k === "upd" ? 2 : wideKey(k) ? 4 : 2     // Updates is natively 2x1
    }
    function spanW(n) { return n * cellW + (n - 1) * 8 }
    function setSpan(k, n) {
        if (spanOf(k) === n) return
        const z = Object.assign({}, sizes); z[k] = n; sizes = z
    }
    function keyH(k) { return k === "gpu" || k === "prof" ? 64 : 56 }
    function updateAvail() {
        const a = orbit && orbit.noDgpu ? ["prof"] : ["gpu", "prof"]      // only what this laptop has
        if (bat.present) a.push("health", "power")
        a.push("upd")
        for (let i = 0; i < tileModel.count; i++) a.push(tileModel.get(i).key)
        if (JSON.stringify(a) !== JSON.stringify(avail)) { avail = a; mergeLayout() }
    }
    function mergeLayout() {
        // new keys go in after the key before them in the natural order (or first)
        const s = layoutShown.slice(), sp = layoutSpare
        for (let i = 0; i < avail.length; i++) {
            const k = avail[i]
            if (s.indexOf(k) >= 0 || sp.indexOf(k) >= 0) continue
            let at = 0
            for (let j = i - 1; j >= 0; j--) { const q = s.indexOf(avail[j]); if (q >= 0) { at = q + 1; break } }
            s.splice(at, 0, k)
        }
        if (JSON.stringify(s) !== JSON.stringify(layoutShown)) layoutShown = s
    }
    function loadLayout() {
        let saved = {}
        try { saved = JSON.parse(orbit && orbit.menuLayout ? orbit.menuLayout : "{}") } catch (e) { saved = {} }
        layoutShown = Array.isArray(saved.shown) ? saved.shown : []
        layoutSpare = Array.isArray(saved.spare) ? saved.spare : []
        sizes = saved.size && typeof saved.size === "object" ? saved.size : ({})
        mergeLayout()
    }
    function saveLayout() {
        if (orbit) orbit.setMenuLayout(JSON.stringify({ shown: layoutShown, spare: layoutSpare, size: sizes }))
    }
    function flowList(keys) {
        const pos = {}
        let row = 0, c = 0, y = 0, rowH = 0
        for (const k of keys) {
            if (avail.indexOf(k) < 0) continue
            const n = spanOf(k), h = keyH(k)
            if (c + n > 4) { y += rowH + 8; row++; c = 0; rowH = 0 }
            pos[k] = { x: c * (cellW + 8), y: y, w: spanW(n), h: h, row: row }
            c += n; rowH = Math.max(rowH, h)
            if (c === 4) { y += rowH + 8; row++; c = 0; rowH = 0 }
        }
        if (c) { y += rowH + 8; row++ }
        return { pos: pos, rows: row, h: Math.max(0, y - 8) }
    }
    readonly property var geoShown: flowList(layoutShown)
    readonly property var geoSpare: flowList(layoutSpare)
    // the pad is its own popup window, which Plasma places on the card's left: the menu's window never
    // changes size, so the card stays exactly where it is
    readonly property real cardX: em
    readonly property real cardH: 12 + geoShown.h + actionsCol.height + 12
    readonly property real padH: Math.max(cardH, padTop + geoSpare.h + 12, 140)
    readonly property real padTop: 12 + 22                     // the pad's caption sits above its entries
    readonly property real stageH: em + cardH
    readonly property real cardY: fromTop ? em : stageH - cardH
    // where the card sits in its window (its stage is gap from the panel's side, em round the card): the side windows copy it
    readonly property real sideTop: fromTop ? gap + em : em
    readonly property real sideBottom: fromTop || sideways ? 0 : gap
    function slotGeo(k) {
        const p = geoShown.pos[k]
        return p ? { x: cardX + 12 + p.x, y: cardY + 12 + p.y, w: p.w, h: p.h, row: p.row, spare: false } : null
    }
    function entryGeo(k) {        // in the pad window's own coordinates
        const p = geoSpare.pos[k]
        return p ? { x: 12 + p.x, y: padTop + p.y, w: p.w, h: p.h } : null
    }
    // dragging, across both windows, by the pointer's screen position: the grabbing item keeps the
    // pointer even outside its window; each window draws the dragged item while it's over that window
    property real dragCX: 0          // pointer in the card stage's coordinates
    property real dragCY: 0
    property real dragPX: 0          // pointer in the pad's coordinates
    property real dragPY: 0
    property real dragOffX: 0        // where the item was picked up
    property real dragOffY: 0
    // the dragged item's style: "live" (as on the card) or "entry" (as in the pad). It changes only once
    // the item is fully inside the other window; dropping settles it by where it lands.
    property string dragStyle: "live"
    property url ghostUrl: ""          // a snapshot of the live item, for the pad to draw
    property string ghostKey: ""
    function slotFor(key) {
        for (const c of card.children) if (c.isSlot && c.key === key) return c
        return null
    }
    function grabGhost(key) {
        const sl = slotFor(key)
        if (sl) sl.grabToImage(r => { if (dragKey === key) { ghostUrl = r.url; ghostKey = key } })
    }
    function dragStart(key, gx, gy, offX, offY, style) {
        dragKey = key; lastHover = ""; dragOffX = offX; dragOffY = offY
        dragStyle = style; ghostKey = ""
        if (style === "live") grabGhost(key)
        dragMove(gx, gy)
    }
    function dragEnd() { dragKey = ""; lastHover = ""; saveLayout() }
    function dragMove(gx, gy) {
        const pc = card.mapFromGlobal(gx, gy), pp = padStage.mapFromGlobal(gx, gy)
        dragCX = pc.x; dragCY = pc.y; dragPX = pp.x; dragPY = pp.y
        const key = dragKey
        // style: switch only when the whole item is inside the other window
        const w = spanW(spanOf(key)), h = keyH(key)
        const ix = pp.x - dragOffX, iy = pp.y - dragOffY
        const fullPad = padDlg.visible && ix >= 0 && iy >= 0 && ix + w <= cardW && iy + h <= padH
        const cx = pc.x - dragOffX, cy = pc.y - dragOffY
        const fullCard = cx >= cardX && cy >= cardY && cx + w <= cardX + cardW && cy + h <= cardY + cardH
        if (fullPad && dragStyle === "live") dragStyle = "entry"
        else if (fullCard && dragStyle === "entry") { dragStyle = "live"; Qt.callLater(() => grabGhost(key)) }
        const toSpare = padDlg.visible && pp.x >= 0 && pp.x <= cardW && pp.y >= 0 && pp.y <= padH
        const toShown = pc.x >= cardX && pc.x <= cardX + cardW && pc.y >= cardY && pc.y <= cardY + cardH
        if (!toSpare && !toShown) { lastHover = ""; return }
        const shown = layoutShown.filter(k => k !== key), spare = layoutSpare.filter(k => k !== key)
        const list = toSpare ? spare : shown
        const own = toSpare ? layoutSpare : layoutShown
        const wasIn = own.indexOf(key) >= 0
        let hover = ""
        for (const k of list) {
            const g = toSpare ? entryGeo(k) : slotGeo(k)
            const px = toSpare ? pp.x : pc.x, py = toSpare ? pp.y : pc.y
            if (g && px >= g.x && px <= g.x + g.w && py >= g.y && py <= g.y + g.h) { hover = k; break }
        }
        if (hover === "") {
            lastHover = ""
            if (wasIn) return                              // over a gap in its own list: stay put
            list.push(key)                                 // into the other window's list, at the end
        } else {
            if (hover === lastHover) return                // already made room for this one
            lastHover = hover
            const from = own.indexOf(key), to = own.indexOf(hover)
            // take its place: after it when coming from before, before it otherwise
            list.splice(list.indexOf(hover) + (wasIn && from < to ? 1 : 0), 0, key)
        }
        layoutShown = shown; layoutSpare = spare
    }
    // the settings card (Settings.qml): in the pad's place, opened by the gear; each closes the other
    property bool setOn: false
    property real setE: 0
    function setSettings(on) {
        if (setOn === on) return
        if (on) { setEditing(false); if (batSlider) leaveSlider(); settingsCard.reset() }
        setOn = on
        setAnim.stop()
        if (on) { placeSides(); if (!sideways) { setDlg.visualParent = null; setDlg.visualParent = sideAnchor } setDlg.visible = true; sideCheck.restart(); setAnim.to = 1 } else setAnim.to = 0
        setAnim.start()
    }
    function setEditing(on) {
        if (editing === on) return
        if (on) setSettings(false)
        moving = true
        editing = on
        padAnim.stop()
        if (on) { placeSides(); if (!sideways) { padDlg.visualParent = null; padDlg.visualParent = sideAnchor } padDlg.visible = true; sideCheck.restart(); padAnim.to = 1 } else padAnim.to = 0
        padAnim.start()
        if (!on) { saveLayout(); movingT.restart() }
    }
    // light dismiss with two windows: close only when neither has focus
    function padWin() { return padDlg }        // (for tests)
    function cardItem() { return card }
    function sideAway() { setAnim.stop(); padAnim.stop(); padDlg.visible = false; padE = 0; setOn = false; setE = 0; setDlg.visible = false }
    function checkFocus() { if (open && !active && !padDlg.active && !setDlg.active) close() }

    // what each item is, for its entry in the pad
    function entryInfo(k) {
        const fixed = {
            gpu: ["memory", "GPU mode", "Eco, Hybrid or Ultimate"],
            prof: ["speed", "Power profile", "Silent, Balanced or Turbo"],
            health: ["favorite", "Battery health", "Wear, and the charge limit"],
            power: ["bolt", "Power", "Charger, charge rate and time left"],
            upd: ["system_update_alt", "Updates", "System and Flatpak updates; fills as they install"],
            kb: ["keyboard", "Keyboard sync", "Keyboard lights follow the widget"],
            flash: ["light_mode", "dGPU flash", "Flash the keys when the dGPU wakes or sleeps"],
            open: ["open_in_new", "G-Helper", "Open G-Helper's window"],
            conf: ["settings", "Widget settings", "Configure GPU Orbit"]
        }
        if (fixed[k]) return { icon: fixed[k][0], title: fixed[k][1], desc: fixed[k][2] }
        const label = k.indexOf("gh:") === 0 ? k.slice(3) : k
        const desc = label === "FN-Lock" ? "Fn keys without holding Fn (Fn+Esc)"
                   : label === "On-screen keyboard" ? "Show the on-screen keyboard"
                   : label === "Settings" ? "G-Helper's extra settings"
                   : "G-Helper tray entry"
        return { icon: ghIconFor(label), title: label, desc: desc }
    }

    // ---------------------------------------------------------------- pending actions
    // One bar at the bottom of the card for everything waiting on you, worst first: G-Helper not running,
    // GPU mode unreadable, settings unreadable, failed readings, then a queued reboot. The first shows in
    // full for 4 s, then the bar flips to the rest counted by type ("+ 2 statistic errors"), 2.6 s each,
    // and round again. Red for errors, amber for advice. A click asks about the item showing ("Start it?",
    // "Reboot now?"); the tick acts on it. No flipping while it asks or under the pointer; a new worst item
    // takes over at once, but never while the bar is asking. The menu always opens on the worst one.
    readonly property var actionKeys: ["main"]
    readonly property var actionItems: {
        const a = orbit ? orbit.problems.slice() : []
        // Eco without a MUX change is what G-Helper's DriverBlocking flow schedules: log out or reboot
        const ecoLocal = orbit && orbit.pending === "eco" && !orbit.crossesMux(orbit.mode, "eco")
        if (ecoLocal && !orbit.ecoLogoutReady)
            // why the logout route can't work right now; the reboot still does
            a.push({ key: "reboot", type: "reboot", error: false, icon: "warn",
                     text: "Logout can't apply Eco: " + orbit.ecoLogoutWhyText,
                     ask: "Reboot now?", run: () => { dlg.close(); orbit.reboot() } })
        else if (ecoLocal && orbit.ecoLastFail)
            a.push({ key: "reboot", type: "reboot", error: false, icon: "warn",
                     text: "Logout didn't apply Eco", ask: "Log out or reboot?",
                     choices: [{ glyph: "logout", run: () => { dlg.close(); orbit.ecoLogout() } },
                               { glyph: "reboot", run: () => { dlg.close(); orbit.reboot() } }],
                     run: () => { dlg.close(); orbit.reboot() } })
        else if (ecoLocal)
            a.push({ key: "reboot", type: "reboot", error: false, icon: "reboot",
                     text: "Eco needs a logout or reboot", ask: "Log out or reboot?",
                     choices: [{ glyph: "logout", run: () => { dlg.close(); orbit.ecoLogout() } },
                               { glyph: "reboot", run: () => { dlg.close(); orbit.reboot() } }],
                     run: () => { dlg.close(); orbit.reboot() } })
        else if (orbit && orbit.pending)
            a.push({ key: "reboot", type: "reboot", error: false, icon: "reboot",
                     text: "Reboot to switch to " + orbit.modeName(orbit.pending),
                     ask: "Reboot now?", run: () => { dlg.close(); orbit.reboot() } })
        else if (orbit && orbit.ecoRefused && !orbit.ecoFixRunning)
            a.push({ key: "ecofix", type: "reboot", error: false, icon: "reboot",
                     text: orbit.ecoFixable ? "G-Helper didn't schedule Eco" : "Eco only after a reboot into Hybrid",
                     ask: orbit.ecoFixable ? "Try again?" : "Reboot now?",
                     run: orbit.ecoFixable ? () => orbit.runEcoFix(true) : () => { dlg.close(); orbit.reboot() } })
        // dual boot set up here, Orbit not yet on Windows: a plain restart (the boot menu is yours to answer)
        else if (orbit && orbit.dualReboot)
            a.push({ key: "dual", type: "reboot", error: false, icon: "reboot", glyph: "windows",
                     text: "Reboot to install Orbit on", ask: "Reboot now?", run: () => { dlg.close(); orbit.reboot() } })
        if (orbit && orbit.updReboot)
            a.push({ key: "updreboot", type: "reboot", error: false, icon: "reboot",
                     text: "Reboot to finish updating", ask: "Reboot now?", run: () => { dlg.close(); orbit.reboot() } })
        const ue = orbit ? orbit.updates.erase || [] : [], uh = orbit ? orbit.updates.held || [] : []
        if (ue.length && !orbit.updRunning)
            a.push({ key: "erase", type: "approval", error: false, icon: "system_update_alt",
                     text: "Update removes " + ue[0] + (ue.length > 1 ? " + " + (ue.length - 1) + " more" : ""),
                     ask: "Allow?", run: () => orbit.runUpdates(true) })
        else if (uh.length && !orbit.updRunning)
            a.push({ key: "held", type: "approval", error: false, icon: "system_update_alt",
                     text: uh.length + (uh.length === 1 ? " update held back" : " updates held back"),
                     ask: "Show why?", run: () => { dlg.close(); orbit.openUpdateDetails() } })
        const un = orbit && updAsk && !orbit.updRunning ? orbit.updates.system + orbit.updates.flatpak : 0
        if (un > 0)
            a.push({ key: "install", type: "install", error: false, icon: "system_update_alt",
                     text: un + (un === 1 ? " update" : " updates"),
                     ask: un === 1 ? "Install 1 update?" : "Install " + un + " updates?", run: () => orbit.runUpdates(false) })
        if (orbit && orbit.widgetNew && !orbit.updRunning)
            a.push({ key: "widget", type: "widget", error: false, icon: "download",
                     text: orbit.widgetRelease ? (orbit.widgetUpdating ? "Updating Orbit to " + orbit.widgetNew : "Update Orbit to " + orbit.widgetNew)
                         : orbit.widgetUpdating ? "Updating the widget\u2026" : "Update widget to " + orbit.widgetNew,
                     ask: "Install it now?", run: () => { dlg.close(); orbit.updateWidget() } })
        if (orbit && orbit.updates.apps > 0 && !orbit.updRunning)
            a.push({ key: "bauh", type: "apps", error: false, icon: "apps",
                     text: orbit.updates.apps + (orbit.updates.apps === 1 ? " AppImage update" : " AppImage updates") + " in bauh",
                     ask: "Open bauh?", run: () => { dlg.close(); orbit.openBauh() } })
        return a
    }
    readonly property var actionGroups: {
        const g = [], it = actionItems
        for (let i = 1; i < it.length; i++) {
            const t = it[i].type, last = g.length ? g[g.length - 1] : null
            if (last && last.type === t) last.n++
            else g.push({ type: t, n: 1, first: it[i] })
        }
        return g
    }
    function typeLabel(t, n) {
        const one = { ghelper: "G-Helper error", gpumode: "GPU mode error", settings: "settings error",
                      stat: "statistic error", reboot: "pending reboot", apps: "app update",
                      approval: "update to approve", update: "update error", shared: "sharing advice", widget: "widget update", install: "app update" }[t] || "item"
        if (t === "approval") return n === 1 ? one : "updates to approve"
        return n === 1 ? one : one + "s"
    }
    // bring an item into the bar and ask about it (the Updates tile's click while it needs approval)
    signal askAbout(string key)
    function askItem(key) {
        const it = actionItems
        if (it.length && it[0].key === key) actionIdx = 0
        else {
            const g = actionGroups.findIndex(x => x.first.key === key)
            if (g < 0) return
            actionIdx = g + 1
        }
        askAbout(key)
    }
    property int actionIdx: 0
    property bool barAsking: false
    property bool updAsk: false           // the Updates tile was clicked: the bar asks before anything is installed
    onBarAskingChanged: if (!barAsking) Qt.callLater(() => { if (!barAsking) updAsk = false })      // answered: after the answer has run
    property bool barHover: false
    property string worstKey: ""
    onActionItemsChanged: {
        const k = actionItems.length ? actionItems[0].key : ""
        if (k !== worstKey && !barAsking) { worstKey = k; actionIdx = 0 }
        if (actionIdx > actionGroups.length) actionIdx = 0
    }
    function actionFor(key) {
        const it = actionItems
        if (!it.length) return null
        if (actionIdx === 0 || actionIdx > actionGroups.length) return it[0]
        const g = actionGroups[actionIdx - 1], f = g.first
        return { key: "group:" + g.type, type: g.type, error: f.error, icon: f.icon,
                 text: "+ " + g.n + " " + typeLabel(g.type, g.n), ask: f.ask, run: f.run, choices: f.choices }
    }

    // ---------------------------------------------------------------- battery pills
    //   Health: red fill = health; "Health" / "88.5 %  ·  Limit 80 %  ·  New". Hover: "64.6 Wh", "−2.3 % / 5 mo".
    //           Click "Limit": the bar becomes the charge-limit slider (80 % or 100 %); 100 asks first.
    //   Power:  lime fill = charge (red at 20 % or less), hatched past the limit, chevrons up to the limit
    //           while charging; source / "82 %  ·  +45 W  ·  1 h 05 m". Hover: "52.8 Wh", "65 min".
    //           Click: Plasma's power settings.
    property bool batSlider: false
    property bool batConfirm: false
    property bool batDragging: false
    property int batSliderVal: 80
    property bool limPress: false
    property int barLimit: -1           // the limit the bar shows: the applied one (moves once in force)
    property string lastSource: ""      // to spot plugging in while the menu is open
    property bool tailPending: false
    readonly property var bat: orbit ? orbit.battery : ({ present: false })
    function fixed1(v) { return (Math.round(v * 10) / 10).toFixed(1) }
    function hoursMinutes(m) {
        if (m < 0) return ""
        if (m < 60) return m + " min"
        return Math.floor(m / 60) + " h " + String(m % 60).padStart(2, "0") + " m"
    }
    function refreshBattery() {
        if (!orbit || !healthBar) return
        const b = bat
        if (!b.present) return
        const curLimit = b.limit || 100
        const busy = orbit.limitApplying
        if (!busy || barLimit < 0) barLimit = curLimit
        const slider = batSlider || batConfirm || busy
        healthBar.pulsing = busy
        healthBar.textDimmed = batConfirm
        if (slider) {
            const v = busy ? (orbit.limitReq >= 0 ? orbit.limitReq : curLimit) : batSliderVal
            healthBar.value = v
            healthBar.fillColor = cTileOn
            healthBar.icon = "bat:normal:" + v
            healthBar.title = "Charge limit"
            healthBar.setDetails(v + " %", busy ? "Applying\u2026" : batDragging ? "Release to set" : limitStops.length === 2 ? "Drag to " + limitStops[0] + " or " + limitStops[1] : "Drag to set", "")
            healthBar.lavender = true
        } else {
            const h = b.health < 0 ? 0 : Math.max(0, Math.min(100, b.health))
            healthBar.value = h
            healthBar.fillColor = orbit.cTurbo
            healthBar.icon = "favorite"
            healthBar.title = "Health"
            const span = b.spanDays || 0
            const when = span >= 365 ? "1 yr" : Math.max(1, Math.round(span / 30.4)) + " mo"
            const ratingAlt = b.rating === "New" ? "too new" : b.rating === "Unknown" ? "?" : "\u2212" + fixed1(b.lossPct) + " % / " + when
            const hFail = orbit.statFailed("health")
            // hover: the capacity and the day the battery came up with it ("61.8 Wh (22/12)"); on 2 cells the
            // limit makes room meanwhile
            const at = b.fullAt ? " (" + b.fullAt.slice(8, 10) + "/" + b.fullAt.slice(5, 7) + ")" : ""
            healthBar.setDetails(hFail ? "\u2013 %" : healthBar.hover === 0 ? fixed1(b.fullWh) + " Wh" + at : b.health < 0 ? "?" : fixed1(b.health) + " %",
                                 healthBar.compact && healthBar.hover === 0 && !hFail ? "" : "Limit " + curLimit + " %" + (b.once ? " once" : ""),
                                 healthBar.hover === 2 ? ratingAlt : b.rating)
            healthBar.lavender = false
        }
        // power
        const pct = b.pct, low = pct <= 20
        powerBar.value = pct
        powerBar.overFrom = barLimit
        powerBar.chevTo = barLimit
        powerBar.charging = b.flow === "charging" && pct < barLimit
        powerBar.fillColor = low ? orbit.cTurbo : orbit.cSilent
        const onAc = b.flow !== "discharging"
        const lvl = Math.round(pct / 100 * 6)
        // the shared battery drawing: level inside; a bolt while on power; struck through when plugged in
        // but draining (the widget's Not charging mark)
        powerBar.icon = b.ac && b.flow === "discharging" ? "bat:off:0"
                      : "bat:" + (onAc ? "charging" : "normal") + ":" + pct
        // USB-C: what the charger can give this laptop, and how it's coping ("USB-C · 65 W · Good")
        // title: the charger type; the detail slides in after it ("· Best", "· 65 W · Good")
        // ("65 W USB-C": the watts the charger gives this laptop are part of the type)
        const small = powerBar.compact             // 2 cells: the title loses its detail (the watts)
        powerBar.title = b.source === "usbc" ? (b.chargerW > 0 && !small ? b.chargerW + " W USB-C" : "USB-C")
                       : b.source === "adapter" ? "AC adapter" : "Battery"
        const rating = b.source === "adapter" ? "Best" : b.source === "usbc" ? (b.chargerRating || "") : ""
        powerBar.tail = rating                     // "Best" for the barrel brick: the laptop's full power
        powerBar.shimmerTail = rating
        // the rating word glints while plugged into a good charger (charging or holding at the limit)
        powerBar.shimmer = b.ac && (b.source === "adapter" || rating === "Full speed" || rating === "Good")
        // plugged in while the menu is open: type only, a glint across the pill, then the detail
        const plugged = b.source === "adapter" || b.source === "usbc"
        if (plugged && lastSource === "battery" && settled) {
            powerBar.tailShown = false
            tailPending = true
            powerBar.plugGlint(() => { dlg.tailPending = false; powerBar.tailShown = true })
        } else if (!plugged) powerBar.tailShown = false
        else if (settled && !powerBar.tailShown && !tailPending) powerBar.tailShown = true
        lastSource = b.source
        powerBar.warn = b.source === "usbc" && ["Slow", "Weak", "Not charging"].indexOf(b.chargerRating) >= 0
        const w = orbit.statFailed("speed") ? "\u2013 W" : (b.watts > 0 ? "+" : b.watts < 0 ? "\u2212" : "") + Math.round(Math.abs(b.watts)) + " W"
        const moving = b.flow === "charging" || b.flow === "discharging"
        const idle = b.flow === "full" ? "Full" : "Holding"
        let state = "", time = ""
        if (moving) { state = w; time = b.minutes < 0 ? "" : powerBar.hover === 2 ? b.minutes + " min" : hoursMinutes(b.minutes) }
        else if (orbit.statFailed("draw")) { state = "\u2013 W"; time = idle }
        // the laptop's draw: "~14 W"; "14 W + GPU" with an awake dGPU that isn't measured; "14+ W" before the rest
        // of the laptop has been learned on battery (battery.py laptop_draw)
        else if (b.draw >= 1) {
            const d = Math.round(b.draw)
            state = b.drawMissing === "gpu" ? d + " W + GPU" : b.drawMissing === "rest" ? d + "+ W" : "~" + d + " W"
            time = idle
        }
        else state = idle
        // USB-C: the power type before the percentage ("PD  ·  74 %", "Type-C  ·  74 %")
        const kind = small || b.source !== "usbc" ? "" : orbit.statFailed("charger") ? "\u2013  \u00B7  "
                   : b.chargerKind ? b.chargerKind + "  \u00B7  " : ""
        const pctText = orbit.statFailed("battery") ? "\u2013 %" : pct + " %"
        powerBar.setDetails(kind + (powerBar.hover === 0 && !orbit.statFailed("battery") ? fixed1(b.nowWh) + " Wh" : pctText), state, time)
        powerBar.drainWarn = b.ac && b.flow === "discharging"        // plugged in, still draining: the watts go red
    }
    // where the slider stops: the limits G-Helper takes on this laptop (laptop.py; on the G14 80 and 100)
    readonly property var limitStops: orbit && orbit.device && orbit.device.limits && orbit.device.limits.length ? orbit.device.limits : [80, 100]
    function limitFromX(x) {
        const p = x / healthBar.barW * 100
        let best = limitStops[0]
        for (const s of limitStops) if (Math.abs(s - p) < Math.abs(best - p)) best = s
        return best
    }
    // ---------------------------------------------------------------- updates bar
    //   idle:     "Updates" / "System 75  ·  Flatpak 40  ·  Apps 1" (2 cells: the first two). Hover System:
    //             how many are security fixes. Nothing to do: "Up to date" / "Checked 14:05".
    //   asking:   polkit is asking (Gaze looks for a face, then the password): face icon, "Verifying" pulses
    //   running:  cyan fill across the whole job, chevrons ahead of it; "Downloading 12/75" or
    //             "Installing 40/152", then "Flatpak 3/40"; the percent last
    //   failed:   "Update failed" / "Show log"
    // Click: ask, then start (idle), show the log (failed), check again (up to date).
    function refreshUpdates() {
        if (!updBar || !orbit) return
        const u = orbit.updates, p = orbit.updProg, small = updBar.compact
        // worked out here from the raw fields: a change signal can arrive before orbit.updAuth re-evaluates
        const running = orbit.updRunning || orbit.updStarting
        const auth = (orbit.updStarting || orbit.updRunning) && p.phase === "auth"     // never for Flatpaks alone: no prompt
        const n = u.system + u.flatpak
        // stuck: set once, straight to its own look (going through "Updating" first restarted the colour,
        // title and chevron animations on every 1 s poll); only "Stuck" pulses
        updBar.pulseSub = (running && !auth && !!p.stuck)
        if (updBar.pulseSub) {
            updBar.fillColor = "#ff453a"; updBar.icon = "error"; updBar.title = "Updating"
            updBar.pulsing = false; updBar.charging = false; updBar.shimmer = false; updBar.warn = false; updBar.tail = ""
            updBar.value = Math.max(Math.round(100 * (p.frac || 0)), 1)
            updBar.setDetails("Stuck", small ? "" : "at " + p.done + "/" + p.total, "")
            return
        }
        updBar.fillColor = orbit.cBalanced
        updBar.overFrom = -1
        updBar.chevTo = 100
        updBar.shimmer = false; updBar.warn = false; updBar.tail = ""
        updBar.pulsing = auth
        if (auth) {
            // the ways polkit really asks on this system (the helper reads its PAM stack)
            const w = (orbit.device && orbit.device.signIn) || ["password"]
            const face = w.indexOf("face") >= 0, finger = w.indexOf("finger") >= 0, key = w.indexOf("key") >= 0
            const ask = face && finger ? ["face", "Face, fingerprint or password", "Look at the camera, touch the reader, or type your password"]
                      : face ? ["face", "Face or password", "Look at the camera, or type your password"]
                      : finger ? ["fingerprint", "Fingerprint or password", "Touch the fingerprint reader, or type your password"]
                      : key ? ["key", "Security key or password", "Touch your security key, or type your password"]
                      : ["password", "Password", "Type your password"]
            updBar.icon = ask[0]
            updBar.title = "Verifying"
            updBar.value = 0; updBar.charging = false
            updBar.setDetails(small ? ask[1] : ask[2], "", "")
            return
        }
        if (running) {
            const pct = Math.round(100 * (p.frac || 0))
            updBar.icon = "downloading"
            updBar.title = "Updating"
            updBar.value = Math.max(pct, 1)
            updBar.charging = true
            // 2 cells: the percent and the bare count; wider: what it's doing, the count, then the percent
            const step = p.phase === "flatpak" ? "Flatpak " : p.step === "download" ? "Downloading " : "Installing "
            const count = p.total > 0 ? (small ? "" : step) + p.done + "/" + p.total : p.phase === "flatpak" ? "Flatpak" : "Starting"
            // the time left stands where the count was, and hovering it shows the count (as on Windows);
            // "--" when it can't be relied on (updates.py left(): never a guess)
            const left = p.left === undefined ? -1 : p.left, mins = Math.floor(left / 60)
            const eta = left < 0 ? "--" : mins < 1 ? "<1 min" : mins < 60 ? "~" + mins + " min"
                      : "~" + Math.floor(mins / 60) + " h" + (mins % 60 ? " " + (mins % 60) : "")
            const h = updBar.hover
            if (small) updBar.setDetails(pct + " %", h === 1 ? count : eta, "")
            else updBar.setDetails(h === 0 ? count : eta + " left", pct + " %", "")
            return
        }
        updBar.value = 0; updBar.charging = false
        if (orbit.updOutBusy) {               // the system's own updater at work: it keeps its progress to itself
            updBar.icon = "downloading"
            updBar.title = "Updating"
            updBar.pulsing = true
            updBar.setDetails((small ? "Sys " : "System ") + u.system, "", "")
            return
        }
        if (orbit.updChecking && orbit.updClickCheck) {
            // the fill follows the check (repositories loaded, then the quick parts); without the
            // helper's progress it just pulses as before
            const c = orbit.updCheckProg
            updBar.icon = "sync"
            updBar.title = "Checking"
            updBar.pulsing = true
            updBar.value = c ? Math.max(1, Math.round(100 * c.frac)) : 0
            const what = !c ? "Checking\u2026"
                       : ({ repos: small ? "Repos" : "Loading repositories", packages: small ? "Packages" : "Comparing packages",
                            approval: small ? "Conflicts" : "Looking at conflicts", security: small ? "Security" : "Security notices",
                            flatpak: "Flatpak", apps: small ? "Apps" : "AppImages" })[c.step] || "Checking\u2026"
            updBar.setDetails(what, c ? Math.round(100 * c.frac) + " %" : "", "")
            return
        }
        if (p.phase === "failed" && orbit.updLastPhase === "failed") {
            updBar.icon = "error"
            updBar.title = "Update failed"
            updBar.setDetails("Show log", "", "")
            return
        }
        const err = (u.error || []).length > 0
        const wid = orbit.widgetNew ? 1 : 0
        if (n === 0 && u.apps === 0 && wid && !err) {         // only the widget's own update: the tile offers it
            updBar.icon = "download"
            updBar.title = orbit.widgetUpdating ? "Updating" : "Widget update"
            updBar.pulsing = orbit.widgetUpdating
            updBar.setDetails(orbit.widgetUpdating ? "Restarting Plasma" : orbit.widgetNew, "", "")
            return
        }
        if (n === 0 && u.apps === 0) {
            updBar.icon = "check_circle"
            const t = u.checked ? new Date(u.checked * 1000) : null
            updBar.title = err || !t ? "Updates" : "Up to date"
            const nh = (u.held || []).length
            updBar.setDetails(err ? "Can't check" : nh ? nh + " held back" : t ? "Checked " + Qt.formatTime(t, "hh:mm")
                              : orbit.updChecking ? "Checking\u2026" : "Not checked yet",
                              nh && t && !small ? "Checked " + Qt.formatTime(t, "hh:mm") : "", "")
            return
        }
        updBar.icon = "system_update_alt"
        updBar.title = n > 0 ? n + (n === 1 ? " update" : " updates") : "Updates"
        // the categories that have something, in this order; 2 cells take the first two, shortened
        const d = []
        if ((u.erase || []).length) d.push("Needs approval")
        if (u.system > 0) d.push(updBar.hover === 0 && u.security > 0 ? u.security + " security" : (small ? "Sys " : "System ") + u.system)
        if (u.flatpak > 0) d.push((small ? "Flat " : "Flatpak ") + u.flatpak)
        if (u.apps > 0) d.push("Apps " + u.apps)
        if (wid) d.push("Widget")
        if (small) d.splice((u.erase || []).length ? 1 : 2)     // 2 cells: "Needs approval" stands alone
        while (d.length < 3) d.push("")
        updBar.setDetails(d[0], d[1], d[2])
    }
    function updClicked() {
        const u = orbit.updates, p = orbit.updProg
        if (orbit.updRunning || orbit.updStarting) return
        if (p.phase === "failed" && orbit.updLastPhase === "failed") { close(); orbit.openUpdateLog(); return }
        if ((u.erase || []).length) { askItem("erase"); return }      // the actions bar asks: allow the removals?
        if (u.system > 0 && u.opens) {         // not dnf: the system's own updater installs (without one, just the list)
            close(); if (u.opens === "window") orbit.openUpdater(); else orbit.openUpdateDetails(); return
        }
        if (u.system + u.flatpak > 0) { updAsk = true; askItem("install"); return }      // the actions bar asks: install them?
        if (u.apps > 0) { close(); orbit.openBauh(); return }
        if (orbit.widgetNew) { askItem("widget"); return }      // the actions bar asks: install it now?
        orbit.updClickCheck = true
        orbit.checkUpdates(true)
    }

    function enterSlider() { batSlider = true; batConfirm = false; batSliderVal = bat.limit === 100 ? 100 : 80; refreshBattery() }
    function leaveSlider() { batSlider = false; batDragging = false; batConfirm = false; refreshBattery() }
    function applyLimit() {
        batDragging = false
        if (batSliderVal === bat.limit) { leaveSlider(); return }       // unchanged
        if (batSliderVal === 100) { batConfirm = true; refreshBattery(); return }   // 100 % asks: once, or permanently?
        sendLimit(batSliderVal, false)
    }
    function sendLimit(v, once) {
        batSlider = false; batDragging = false; batConfirm = false
        orbit.requestLimit(v, once)
        refreshBattery()
    }

    // ---------------------------------------------------------------- reusable bits
    component Appear: Item {      // one row of the card: fades and slides in after its delay
        id: ap
        property int order: 0     // 0 = nearest the widget
        property real appearOp: 1
        property real extraOp: 1  // a slot in the spare pad also fades with the pad
        opacity: appearOp * extraOp
        transform: Translate { id: apShift }
        Connections {
            target: dlg
            function onRowsAppear() {
                ap.appearOp = 0
                apShift.y = dlg.fromTop ? -10 : 10
                apAnim.restart()
            }
        }
        SequentialAnimation {
            id: apAnim
            PauseAnimation { duration: Math.max(0, 40 + 45 * ap.order) * dlg.ds }      // order is -1 until the row is placed
            ParallelAnimation {
                NumberAnimation { target: ap; property: "appearOp"; to: 1; duration: 220 * dlg.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: apShift; property: "y"; to: 0; duration: 260 * dlg.ds; easing.type: Easing.InOutCubic }
            }
        }
    }

    // One movable item of the card (a pill, a bar or a tile), placed by the layout (dlg.slotGeo). In edit
    // mode a cover takes the pointer: drag to reorder, or into the spare pad to hide.
    component Slot: Appear {
        id: sl
        property string key: ""
        readonly property var g: dlg.slotGeo(key)
        readonly property bool dragging: dlg.dragKey === key && key !== ""
        // while dragged, both windows draw it at the pointer (each shows the part over itself), so it's on
        // top wherever it is; its grab on the pointer holds whichever window it started in
        visible: g !== null || grabbing || dragging
        extraOp: dragging ? (dlg.dragStyle === "live" ? 1 : 0) : g ? 1 : 0
        readonly property bool isSlot: true
        property bool grabbing: false
        x: dragging ? dlg.dragCX - dlg.dragOffX : g ? g.x : 0
        y: dragging ? dlg.dragCY - dlg.dragOffY : g ? g.y : 0
        width: g ? g.w : dlg.spanW(dlg.spanOf(key))
        height: g ? g.h : dlg.keyH(key)
        z: dragging ? 50 : 1
        order: g && !g.spare ? col.orderOf(g.row) : 0
        scale: dragging ? 1.04 : 1
        Behavior on scale { NumberAnimation { duration: 160 * dlg.ds; easing.type: Easing.OutCubic } }
        Behavior on x { enabled: dlg.moving && !sl.dragging; NumberAnimation { duration: 260 * dlg.ds; easing.type: Easing.InOutCubic } }
        Behavior on y { enabled: dlg.moving && !sl.dragging; NumberAnimation { duration: 260 * dlg.ds; easing.type: Easing.InOutCubic } }
        Behavior on width { enabled: dlg.moving && !sl.dragging; NumberAnimation { duration: 260 * dlg.ds; easing.type: Easing.InOutCubic } }
        // edit mode: a faint ring, and the cover
        Rectangle {
            z: 99
            anchors.fill: parent
            radius: height / 2
            color: "transparent"
            border.width: 1.5
            border.color: Qt.rgba(1, 1, 1, sl.dragging ? 0.55 : 0.28)
            opacity: dlg.editE
            visible: opacity > 0
        }
        MouseArea {
            z: 100
            anchors.fill: parent
            enabled: dlg.editing || sl.grabbing
            visible: dlg.editing || sl.grabbing
            hoverEnabled: true
            cursorShape: sl.dragging ? Qt.ClosedHandCursor : Qt.OpenHandCursor
            onPressed: m => {
                sl.grabbing = true
                const p = mapToGlobal(m.x, m.y)
                dlg.dragStart(sl.key, p.x, p.y, m.x, m.y, "live")
            }
            onPositionChanged: m => { if (sl.grabbing) { const p = mapToGlobal(m.x, m.y); dlg.dragMove(p.x, p.y) } }
            onReleased: { sl.grabbing = false; dlg.dragEnd() }
            onCanceled: { sl.grabbing = false; dlg.dragEnd() }
        }
        SizeHandle { key: sl.key; host: sl }
    }

    // A hidden item in the pad: icon, name and what it does. Drag it out onto the card to show it.
    // The look of a hidden item (icon, name, what it does; icon only at 1 cell). Used by the pad's
    // entries and by the card while a dragged item still looks like an entry.
    component EntryLook: Rectangle {
        id: el
        property string key: ""
        property bool lifted: false
        readonly property var info: dlg.entryInfo(key)
        readonly property bool iconOnly: width < 100
        radius: 28
        color: dlg.cTileOff
        border.width: 1.5
        border.color: Qt.rgba(1, 1, 1, lifted ? 0.55 : 0.28)
        Text {
            x: el.iconOnly ? (el.width - width) / 2 : 16; anchors.verticalCenter: parent.verticalCenter
            text: el.info.icon
            renderType: Text.QtRendering
            font.family: dlg.iconFont; font.pixelSize: 18
            color: dlg.cTextOff
        }
        Column {
            visible: !el.iconOnly
            x: 16 + 18 + 12; anchors.verticalCenter: parent.verticalCenter
            width: parent.width - x - 16
            Text { width: parent.width; fontSizeMode: Text.HorizontalFit; minimumPixelSize: 8; text: dlg.tr(el.info.title)
                   font.family: dlg.textFont; font.pixelSize: 14; font.weight: Font.DemiBold; color: dlg.cTextOff }
            Scroller { width: parent.width; text: el.info.desc; pixelSize: 12; color: dlg.cSubOff }
        }
    }

    // A hidden item in the pad. Dragged, it keeps the style it had until it's fully inside the other
    // window (or dropped): while it still looks like a card item, the pad shows a snapshot of it.
    component PadEntry: Item {
        id: pe
        property string key: ""
        readonly property var g: dlg.entryGeo(key)
        readonly property bool dragging: dlg.dragKey === key && key !== ""
        property bool grabbing: false
        visible: g !== null || grabbing || dragging
        opacity: g || dragging ? 1 : 0
        x: dragging ? dlg.dragPX - dlg.dragOffX : g ? g.x : 0
        y: dragging ? dlg.dragPY - dlg.dragOffY : g ? g.y : 0
        width: g ? g.w : dlg.spanW(dlg.spanOf(key)); height: g ? g.h : dlg.keyH(key)
        Behavior on width { NumberAnimation { duration: 220 * dlg.ds; easing.type: Easing.InOutCubic } }
        z: dragging ? 50 : 1
        scale: dragging ? 1.04 : 1
        Behavior on scale { NumberAnimation { duration: 160 * dlg.ds; easing.type: Easing.OutCubic } }
        Behavior on x { enabled: !pe.dragging; NumberAnimation { duration: 260 * dlg.ds; easing.type: Easing.InOutCubic } }
        Behavior on y { enabled: !pe.dragging; NumberAnimation { duration: 260 * dlg.ds; easing.type: Easing.InOutCubic } }
        EntryLook {
            anchors.fill: parent
            key: pe.key
            lifted: pe.dragging
            visible: !(pe.dragging && dlg.dragStyle === "live")
        }
        Image {
            anchors.fill: parent
            visible: pe.dragging && dlg.dragStyle === "live" && dlg.ghostKey === pe.key
            source: visible ? dlg.ghostUrl : ""
            smooth: true
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: pe.grabbing ? Qt.ClosedHandCursor : Qt.OpenHandCursor
            onPressed: m => {
                pe.grabbing = true
                const p = mapToGlobal(m.x, m.y)
                dlg.dragStart(pe.key, p.x, p.y, m.x, m.y, "entry")
            }
            onPositionChanged: m => { if (pe.grabbing) { const p = mapToGlobal(m.x, m.y); dlg.dragMove(p.x, p.y) } }
            onReleased: { pe.grabbing = false; dlg.dragEnd() }
            onCanceled: { pe.grabbing = false; dlg.dragEnd() }
        }
        SizeHandle { key: pe.key; host: pe }
    }

    // Edit mode: a white tab hugging a resizable item's bottom-right corner. Drag it to pick a width (it
    // snaps to the sizes the item allows), or click it to step through them.
    component SizeHandle: Item {
        id: sh
        property string key: ""
        property Item host
        readonly property var opts: dlg.spanOptions(key)
        z: 101
        visible: dlg.editing && opts.length > 1 && (dlg.dragKey === "" || resizing)
        property bool resizing: false
        readonly property real r: host ? Math.min(host.height / 2, 28) : 28      // the corner's radius
        width: 26; height: 26
        x: host ? host.width - width : 0
        y: host ? host.height - height : 0
        Shape {
            // an arc along the corner, 4 px in from the edge
            x: -(sh.host ? sh.host.width - sh.width : 0); y: -(sh.host ? sh.host.height - sh.height : 0)
            width: sh.host ? sh.host.width : 0; height: sh.host ? sh.host.height : 0
            antialiasing: true
            preferredRendererType: Shape.CurveRenderer
            opacity: shm.containsMouse || sh.resizing ? 1 : 0.85
            ShapePath {
                strokeColor: "white"; strokeWidth: shm.containsMouse || sh.resizing ? 4 : 3.2
                fillColor: "transparent"; capStyle: ShapePath.RoundCap
                PathAngleArc {
                    centerX: (sh.host ? sh.host.width : 0) - sh.r; centerY: (sh.host ? sh.host.height : 0) - sh.r
                    radiusX: sh.r - 4.5; radiusY: sh.r - 4.5
                    startAngle: 18; sweepAngle: 54
                }
            }
        }
        MouseArea {
            id: shm
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            cursorShape: Qt.SizeFDiagCursor
            property real startGX: 0
            property bool moved: false
            onPressed: m => { sh.resizing = true; moved = false; startGX = sh.host.mapToGlobal(0, 0).x }
            onPositionChanged: m => {
                if (!sh.resizing) return
                const want = mapToGlobal(m.x, m.y).x - startGX
                let best = sh.opts[0]
                for (const n of sh.opts) if (Math.abs(dlg.spanW(n) - want) < Math.abs(dlg.spanW(best) - want)) best = n
                if (best !== dlg.spanOf(sh.key)) { dlg.moving = true; dlg.setSpan(sh.key, best); moved = true }
            }
            onReleased: {
                sh.resizing = false
                if (!moved) {
                    const o = sh.opts, i = o.indexOf(dlg.spanOf(sh.key))
                    dlg.moving = true
                    dlg.setSpan(sh.key, o[(i + 1) % o.length])
                }
                dlg.saveLayout()
            }
            onCanceled: { sh.resizing = false; dlg.saveLayout() }
        }
    }

    // a warning triangle with an exclamation mark (the widget's warning glyph, at 18 px)
    component WarnGlyph: Shape {
        id: wg
        property color color: "black"
        width: 18; height: 18
        antialiasing: true
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: wg.color; strokeWidth: 1.7; fillColor: "transparent"
            capStyle: ShapePath.RoundCap; joinStyle: ShapePath.RoundJoin
            startX: 9; startY: 2.2
            PathLine { x: 16.4; y: 15.2 }
            PathLine { x: 1.6; y: 15.2 }
            PathLine { x: 9; y: 2.2 }
            PathMove { x: 9; y: 7 }
            PathLine { x: 9; y: 10.1 }
        }
        ShapePath {
            strokeColor: "transparent"; fillColor: wg.color
            PathAngleArc { centerX: 9; centerY: 12.7; radiusX: 1; radiusY: 1; startAngle: 0; sweepAngle: 360 }
        }
    }

    // the edit circle and the action bar's reboot glyph (the widget's own drawing: arc + arrowhead)
    component RebootGlyph: Shape {
        id: rg
        property color color: "black"
        property real size: 14                  // the arc's diameter is 10/14 of this
        property real rot: 0
        width: size; height: size
        antialiasing: true
        preferredRendererType: Shape.CurveRenderer
        readonly property real k: size / 14
        transform: Rotation { origin.x: rg.size / 2; origin.y: rg.size / 2; angle: rg.rot }
        ShapePath {
            strokeColor: rg.color; strokeWidth: 1.6 * rg.k; fillColor: "transparent"; capStyle: ShapePath.RoundCap
            PathAngleArc { centerX: 7 * rg.k; centerY: 7 * rg.k; radiusX: 5 * rg.k; radiusY: 5 * rg.k; startAngle: -40; sweepAngle: 290 }
        }
        ShapePath {
            strokeColor: rg.color; strokeWidth: 1.6 * rg.k; fillColor: "transparent"; capStyle: ShapePath.RoundCap; joinStyle: ShapePath.RoundJoin
            startX: 2.9 * rg.k; startY: 1.4 * rg.k
            PathLine { x: 5.3 * rg.k; y: 2.3 * rg.k }
            PathLine { x: 4.1 * rg.k; y: 4.6 * rg.k }
        }
    }

    component RoundButton: Rectangle {
        id: rb
        property string glyph: ""
        property bool active: true
        signal clicked()
        property bool small: false
        width: small ? 28 : 40; height: width; radius: width / 2
        Layout.preferredWidth: width; Layout.preferredHeight: height
        property bool kicked: false
        function kick() { kicked = true; kickTimer.restart() }
        Timer { id: kickTimer; interval: 160; onTriggered: rb.kicked = false }
        color: (rbMouse.containsMouse || kicked) && active ? "#38000000" : "#1f000000"
        Behavior on color { ColorAnimation { duration: 140 * dlg.ds; easing.type: Easing.InOutCubic } }
        opacity: active ? 1 : 0.25
        Behavior on opacity { NumberAnimation { duration: 140 * dlg.ds; easing.type: Easing.InOutCubic } }
        Text {
            anchors.centerIn: parent
            text: rb.glyph
            font.family: dlg.iconFont
            font.pixelSize: 16
            color: dlg.cInk
        }
        MouseArea {
            id: rbMouse
            anchors.fill: parent
            hoverEnabled: true
            enabled: rb.active
            cursorShape: rb.active ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: rb.clicked()
        }
    }

    component Pill: Rectangle {
        id: pill
        property string title: ""
        property string sub: ""
        property int order: 0             // position in the row (Eco < Hybrid < Ultimate, Silent < Balanced < Turbo)
        property bool canPrev: false
        property bool canNext: false
        property bool busy: false         // a change is on its way: arrows inactive
        property bool pulsing: false      // title pulses 1 -> 0.4 -> 1 while busy
        property bool selected: false     // arrow keys drive this pill
        signal prev()
        signal next()
        signal hovered()
        function step(d) {
            if (busy) return
            if (d < 0 && canPrev) { lastDir = -1; prevBtn.kick(); prev() }
            else if (d > 0 && canNext) { lastDir = 1; nextBtn.kick(); next() }
        }
        implicitHeight: 64
        readonly property bool compact: width > 0 && width < 250     // 2 cells: 28 px arrows, 15 px title
        // keyboard selection ring, just outside the pill
        Rectangle {
            anchors.fill: parent
            anchors.margins: -4
            radius: pill.radius + 4
            color: "transparent"
            border.width: 2
            border.color: dlg.cTextOff
            opacity: pill.selected ? 0.9 : 0
            Behavior on opacity { NumberAnimation { duration: 180 * dlg.ds; easing.type: Easing.InOutCubic } }
        }
        readonly property bool pointerOver: hover.hovered
        HoverHandler { id: hover; onHoveredChanged: if (hovered) pill.hovered() }
        // a two-finger swipe sideways or a wheel tilt does what the arrow on that side does: one step per
        // gesture (once it adds up to 90; a notch is 120), then nothing until 200 ms of quiet so a swipe's
        // coasting tail or a held tilt can't run on. Vertical scrolling clears the count. Natural scrolling
        // turns a trackpad's sign round, so it's turned back. Not in edit mode or while opening.
        property real swipeSum: 0
        property bool swipeSpent: false
        Timer { id: swipeQuiet; interval: 200; onTriggered: { pill.swipeSpent = false; pill.swipeSum = 0 } }
        // WheelHandler only sees the axis its orientation names (vertical by default): one handler for
        // sideways movement, one that only clears the count on vertical scrolling
        WheelHandler {
            orientation: Qt.Vertical
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: ev => { if (Math.abs(ev.angleDelta.y) > Math.abs(ev.angleDelta.x)) pill.swipeSum = 0 }
        }
        WheelHandler {
            orientation: Qt.Horizontal
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: ev => {
                if (dlg.editing || !dlg.settled) return
                const dx = ev.angleDelta.x, dy = ev.angleDelta.y
                swipeQuiet.restart()
                if (Math.abs(dy) > Math.abs(dx)) { pill.swipeSum = 0; return }
                if (pill.swipeSpent || dx === 0) return
                const sgn = ev.inverted ? -1 : 1
                pill.swipeSum += dx * sgn
                if (Math.abs(pill.swipeSum) >= 90) {
                    // angleDelta.x > 0 is a swipe / tilt to the left: the left arrow
                    pill.step(pill.swipeSum > 0 ? -1 : 1)
                    pill.swipeSpent = true; pill.swipeSum = 0
                }
            }
        }
        radius: 32
        Behavior on color { ColorAnimation { duration: 350 * dlg.ds; easing.type: Easing.InOutCubic } }

        // ---- text slides sideways: old out 18 px away from the arrow pressed (220 ms), new in from that
        // arrow's side (240 ms). A change that arrives mid-slide is picked up when the new text comes in.
        property int lastDir: 1
        property string shownTitle: ""
        property string shownSub: ""
        property int shownOrder: 0
        property int dir: 1
        property real textX: 0
        property real textOp: 1
        Component.onCompleted: { shownTitle = title; shownSub = sub; shownOrder = order }
        onTitleChanged: slide()
        onSubChanged: if (!slideAnim.running && title === shownTitle) shownSub = sub
        function slide() {
            if (slideAnim.running) return
            if (title === shownTitle) { shownSub = sub; return }
            dir = order > shownOrder ? 1 : order < shownOrder ? -1 : lastDir
            slideAnim.restart()
        }
        SequentialAnimation {
            id: slideAnim
            ParallelAnimation {
                NumberAnimation { target: pill; property: "textX"; to: -18 * pill.dir; duration: 220 * dlg.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: pill; property: "textOp"; to: 0; duration: 220 * dlg.ds; easing.type: Easing.InOutCubic }
            }
            ScriptAction { script: { pill.shownTitle = pill.title; pill.shownSub = pill.sub; pill.shownOrder = pill.order; pill.textX = 18 * pill.dir } }
            ParallelAnimation {
                NumberAnimation { target: pill; property: "textX"; to: 0; duration: 240 * dlg.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: pill; property: "textOp"; to: 1; duration: 240 * dlg.ds; easing.type: Easing.InOutCubic }
            }
            onFinished: if (pill.title !== pill.shownTitle) pill.slide(); else pill.shownSub = pill.sub
        }

        // ---- title pulse while a slow switch is on its way (560 ms each way, sine)
        property real pulseOp: 1
        SequentialAnimation on pulseOp {
            running: pill.pulsing && dlg.ds > 0
            loops: Animation.Infinite
            NumberAnimation { to: 0.4; duration: 560; easing.type: Easing.InOutSine }
            NumberAnimation { to: 1; duration: 560; easing.type: Easing.InOutSine }
            onRunningChanged: if (!running) pill.pulseOp = 1
        }

        // ---- two-colour stripes (a = colour being left, b = colour switched to): 45 deg, ~10 px each,
        // scrolling one period per 1.4 s. When the switch lands b widens outward on both sides until it
        // fills the pill (450 ms); if it fails they just fade out (300 ms).
        property color stripeA: "white"
        property color stripeB: "white"
        property real stripeE0: 0.25      // b's edges within a period: a | b | a
        property real stripeE1: 0.75
        property real stripePhase: 0
        property real stripeOp: 0
        function stripesStart(a, b) {
            stripeLand.stop(); stripeFail.stop()
            stripeA = a; stripeB = b; stripeE0 = 0.25; stripeE1 = 0.75
            stripeIn.restart()
        }
        function stripesLand() { if (stripeOp > 0) { stripeIn.stop(); stripeOp = 1; stripeLand.restart() } }
        function stripesFail() { if (stripeOp > 0) { stripeIn.stop(); stripeFail.restart() } }
        NumberAnimation { id: stripeIn; target: pill; property: "stripeOp"; to: 1; duration: 250 * dlg.ds; easing.type: Easing.InOutCubic }
        NumberAnimation { id: stripeFail; target: pill; property: "stripeOp"; to: 0; duration: 300 * dlg.ds; easing.type: Easing.InOutCubic }
        SequentialAnimation {
            id: stripeLand
            ParallelAnimation {
                NumberAnimation { target: pill; property: "stripeE0"; to: 0; duration: 450 * dlg.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: pill; property: "stripeE1"; to: 1; duration: 450 * dlg.ds; easing.type: Easing.InOutCubic }
            }
            ScriptAction { script: pill.stripeOp = 0 }    // the pill's own colour is already b
        }
        NumberAnimation on stripePhase { from: 0; to: 1; duration: 1400; loops: Animation.Infinite; running: pill.stripeOp > 0 && dlg.ds > 0 }

        Canvas {
            id: stripes
            anchors.fill: parent
            visible: pill.stripeOp > 0
            opacity: pill.stripeOp
            readonly property real period: 20 * Math.SQRT2      // 10 px a + 10 px b, measured across the stripes
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.beginPath()
                ctx.roundedRect(0, 0, width, height, pill.radius, pill.radius)
                ctx.clip()
                ctx.fillStyle = pill.stripeA
                ctx.fillRect(0, 0, width, height)
                ctx.fillStyle = pill.stripeB
                const P = period, h = height
                const off = pill.stripePhase * P
                // 45 deg stripes: lines x + y = const; b spans [e0, e1] of each period along x + y
                for (let k = -Math.ceil(h / P) - 2; k * P < width + h + P; k++) {
                    const s0 = k * P + pill.stripeE0 * P + off, s1 = k * P + pill.stripeE1 * P + off
                    ctx.beginPath()
                    ctx.moveTo(s0, 0); ctx.lineTo(s1, 0); ctx.lineTo(s1 - h, h); ctx.lineTo(s0 - h, h)
                    ctx.closePath()
                    ctx.fill()
                }
            }
            Connections {
                target: pill
                function onStripePhaseChanged() { if (stripes.visible) stripes.requestPaint() }
                function onStripeE0Changed() { stripes.requestPaint() }
                function onStripeAChanged() { stripes.requestPaint() }
                function onStripeBChanged() { stripes.requestPaint() }
            }
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: pill.compact ? 6 : 12
            anchors.rightMargin: pill.compact ? 6 : 12
            spacing: 0
            RoundButton { id: prevBtn; small: pill.compact; glyph: "chevron_left"; active: pill.canPrev && !pill.busy; onClicked: { pill.lastDir = -1; pill.prev() } }
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                Column {
                    width: parent.width
                    anchors.verticalCenter: parent.verticalCenter
                    x: pill.textX
                    opacity: pill.textOp
                    Text {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: dlg.tr(pill.shownTitle)
                        opacity: pill.pulseOp
                        elide: Text.ElideRight
                        font.family: dlg.textFont; font.pixelSize: pill.compact ? 15 : 20; font.weight: Font.DemiBold
                        color: dlg.cInk
                    }
                    Item {      // the subtitle: centred, or a marquee when it doesn't fit (as everywhere else)
                        width: parent.width
                        height: subSc.implicitHeight
                        Scroller {
                            id: subSc
                            width: Math.min(parent.width, naturalWidth)
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: pill.shownSub
                            pixelSize: pill.compact ? 11 : 12; weight: Font.Medium
                            color: Qt.rgba(dlg.cInk.r, dlg.cInk.g, dlg.cInk.b, 0.72)
                            edgeColor: pill.color
                        }
                    }
                }
            }
            RoundButton { id: nextBtn; small: pill.compact; glyph: "chevron_right"; active: pill.canNext && !pill.busy; onClicked: { pill.lastDir = 1; pill.next() } }
        }
    }

    // A pending action: a long thin amber bar (32 px). It grows in (height, fade, a short rise) when its
    // action appears, folds away when it's done, and plays again after the rows each time the menu opens.
    // Its text changes in place (out up, in from below) without the bar going anywhere. Click: the bar asks
    // ("Reboot now?") with a cross (back) and a tick (run).
    component ActionBar: Item {
        id: ab
        property string key: ""
        readonly property var act: dlg.orbit ? dlg.actionFor(key) : null
        property var shown: null              // what's drawn (kept while folding away)
        property bool asking: false
        property real e: 0
        // 8 above the bar, growing from nothing
        visible: e > 0.01
        height: 40 * e
        clip: true
        NumberAnimation { id: abTo; target: ab; property: "e"; duration: 360 * dlg.ds; easing.type: Easing.InOutCubic }
        SequentialAnimation {
            id: abIn
            property int delay: 0
            PauseAnimation { duration: abIn.delay }
            NumberAnimation { target: ab; property: "e"; to: 1; duration: 360 * dlg.ds; easing.type: Easing.InOutCubic }
        }
        function grow(delay) { abTo.stop(); abIn.stop(); e = 0; abIn.delay = delay; abIn.start(); spin(delay) }
        // the reboot glyph turns once as the bar appears (as the widget's does)
        property real rot: 0
        SequentialAnimation {
            id: abSpin
            property int delay: 0
            PropertyAction { target: ab; property: "rot"; value: -360 }
            PauseAnimation { duration: abSpin.delay }
            NumberAnimation { target: ab; property: "rot"; to: 0; duration: 900 * dlg.ds; easing.type: Easing.InOutCubic }
        }
        function spin(delay) { if (dlg.ds === 0) return; abSpin.stop(); abSpin.delay = delay; abSpin.start() }
        function sync(animate) {
            if (act) {
                const was = shown
                // while asking, the bar holds its item unless that item has gone
                if (asking && was && act.key !== was.key && dlg.actionItems.some(x => x.key === was.key)) return
                if (asking && was && act.key !== was.key) ask(false)
                shown = act
                if (!was || !animate) { glyphKind = act.icon; setText(label()) }
                else swapTo(label(), act.icon)
                if (e < 1 && !abIn.running) {
                    if (animate) { abTo.stop(); abTo.to = 1; abTo.start(); if (e === 0) spin(0) } else e = 1
                }
            } else {
                asking = false
                if (e > 0) {
                    if (animate) { abIn.stop(); abTo.stop(); abTo.to = 0; abTo.start() } else e = 0
                }
            }
        }
        onActChanged: sync(dlg.open && dlg.ds > 0)
        Component.onCompleted: sync(false)
        // a warning pulses twice as it comes up (the widget's pulse: 1 -> 0.4 -> 1, 280 ms a half)
        property real warnOp: 1
        property string warnKey: ""
        onShownChanged: {
            const k = shown && shown.icon === "warn" ? shown.key + "|" + shown.text : ""
            if (k && k !== warnKey && dlg.ds > 0) warnPulse.restart()
            warnKey = k
        }
        SequentialAnimation {
            id: warnPulse
            PauseAnimation { duration: 260 }
            SequentialAnimation { loops: 2
                NumberAnimation { target: ab; property: "warnOp"; to: 0.4; duration: 280; easing.type: Easing.InOutSine }
                NumberAnimation { target: ab; property: "warnOp"; to: 1; duration: 280; easing.type: Easing.InOutSine } }
            onStopped: ab.warnOp = 1
        }
        Connections {
            target: dlg
            function onRowsAppear() {
                askAnim.stop(); ab.asking = false; ab.askE = 0; dlg.actionIdx = 0
                if (ab.act) { ab.shown = null; ab.sync(false); ab.grow((40 + 45 * col.rowCount + 80) * dlg.ds) }
            }
        }
        onAskingChanged: dlg.barAsking = asking
        Connections {
            target: dlg
            function onAskAbout(key) { Qt.callLater(() => { ab.sync(true); if (ab.act) ab.ask(true) }) }
        }
        // the glyph changes with the text only when it's a different glyph; the reboot glyph turns as it comes
        property string glyphKind: ""
        property bool glyphSwap: false
        property real askE: 0
        NumberAnimation { id: askAnim; target: ab; property: "askE"; duration: 260 * dlg.ds; easing.type: Easing.InOutCubic }
        function label() { return asking && shown ? shown.ask : (shown ? shown.text : "") }
        function ask(on) {
            if (asking === on) return
            asking = on
            askAnim.stop(); askAnim.to = on ? 1 : 0; askAnim.start()
            swapTo(label())
        }
        // only the words that change move: the shared leading words stay put in abHead, the rest
        // (abTail) goes out up and the new rest comes in from below
        property string pendingText: ""
        property string pendingGlyph: ""
        function setText(t) { abHead.text = ""; abTail.text = dlg.tr(t) }
        function swapTo(t, glyph) {
            t = dlg.tr(t)
            const cur = abHead.text + abTail.text
            pendingGlyph = glyph === undefined ? glyphKind : glyph
            glyphSwap = pendingGlyph !== glyphKind
            if (t === cur && !glyphSwap) return
            const a = cur.split(" "), b = t.split(" ")
            let n = 0
            while (n < a.length - 1 && n < b.length - 1 && a[n] === b[n]) n++
            const head = n > 0 ? a.slice(0, n).join(" ") + " " : ""
            abHead.text = head
            abTail.text = cur.slice(head.length)
            pendingText = t.slice(head.length)
            abSwap.restart()
        }
        // the text's own change: out up 150 ms, swap, in from below 170 ms
        property real tOp: 1
        property real tY: 0
        SequentialAnimation {
            id: abSwap
            ParallelAnimation {
                NumberAnimation { target: ab; property: "tOp"; to: 0; duration: 150 * dlg.ds; easing.type: Easing.InCubic }
                NumberAnimation { target: ab; property: "tY"; to: -6; duration: 150 * dlg.ds; easing.type: Easing.InCubic }
            }
            ScriptAction { script: {
                abTail.text = ab.pendingText; ab.tY = 6
                if (ab.glyphSwap) { ab.glyphKind = ab.pendingGlyph; if (ab.glyphKind === "reboot") ab.spin(0) }
            } }
            onFinished: ab.glyphSwap = false
            ParallelAnimation {
                NumberAnimation { target: ab; property: "tOp"; to: 1; duration: 170 * dlg.ds; easing.type: Easing.OutCubic }
                NumberAnimation { target: ab; property: "tY"; to: 0; duration: 170 * dlg.ds; easing.type: Easing.OutCubic }
            }
        }
        Rectangle {
            id: abBar
            y: ab.height - 32 + 6 * (1 - ab.e)
            width: parent.width; height: 32; radius: 16
            opacity: ab.e
            readonly property color base: ab.shown && ab.shown.error ? "#ff453a" : dlg.orbit.cBurnt
            color: abm.containsMouse && !ab.asking ? Qt.lighter(base, 1.1) : base
            Behavior on color { ColorAnimation { duration: 260 * dlg.ds } }
            MouseArea { id: abm; anchors.fill: parent; hoverEnabled: true
                        onContainsMouseChanged: dlg.barHover = containsMouse
                        cursorShape: ab.asking ? Qt.ArrowCursor : Qt.PointingHandCursor
                        onClicked: if (!ab.asking && ab.act) ab.ask(true) }
            // glyph on the left; text after it (only the changing words move); a chevron on the right, which
            // gives way to cross and tick while asking
            Item {
                id: abGlyph
                x: 13; width: 18; height: 18
                y: (parent.height - height) / 2 + (ab.glyphSwap ? ab.tY : 0)
                opacity: ab.glyphSwap ? ab.tOp : 1
                RebootGlyph {
                    visible: ab.glyphKind === "reboot"
                    anchors.centerIn: parent
                    size: 18
                    rot: ab.rot
                    color: dlg.cInk
                }
                WarnGlyph {
                    visible: ab.glyphKind === "warn"
                    anchors.centerIn: parent
                    opacity: ab.warnOp
                    color: dlg.cInk
                }
                Text {
                    visible: ab.glyphKind !== "reboot" && ab.glyphKind !== "warn"
                    anchors.centerIn: parent
                    renderType: Text.QtRendering
                    text: ab.glyphKind
                    font.family: dlg.iconFont; font.pixelSize: 16
                    color: dlg.cInk
                }
            }
            Text {
                id: abHead
                x: 13 + 18 + 9; anchors.verticalCenter: parent.verticalCenter
                font.family: dlg.textFont; font.pixelSize: 13; font.weight: Font.DemiBold
                color: dlg.cInk
            }
            Text {
                id: abTail
                x: abHead.x + abHead.contentWidth; y: (parent.height - height) / 2 + ab.tY
                opacity: ab.tOp
                font.family: dlg.textFont; font.pixelSize: 13; font.weight: Font.DemiBold
                color: dlg.cInk
            }
            // the Windows glyph after the text it ends ("Reboot to install Orbit on"), coming and going with it
            Shape {
                visible: !!ab.shown && ab.shown.glyph === "windows" && abTail.text !== ""
                x: abTail.x + abTail.contentWidth + 6
                y: (parent.height - 12) / 2 + ab.tY
                width: 12; height: 12
                opacity: ab.tOp
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    fillColor: dlg.cInk; strokeColor: "transparent"
                    scale: Qt.size(0.12, 0.12)
                    PathSvg { path: "M0,0 H47 V47 H0 Z M53,0 H100 V47 H53 Z M0,53 H47 V100 H0 Z M53,53 H100 V100 H53 Z" }
                }
            }
            Text {
                anchors.right: parent.right; anchors.rightMargin: 12; anchors.verticalCenter: parent.verticalCenter
                text: "chevron_right"
                font.family: dlg.iconFont; font.pixelSize: 16
                color: dlg.cInk
                opacity: 1 - ab.askE
            }
            Row {
                spacing: 4
                anchors.verticalCenter: parent.verticalCenter
                x: parent.width - 3 - width + 12 * (1 - ab.askE)
                opacity: ab.askE
                visible: ab.askE > 0.01
                enabled: ab.asking
                AskButton { glyph: "close"; onClicked: ab.ask(false) }
                // several answers (Log out / Reboot), or a tick
                Repeater {
                    model: ab.shown && ab.shown.choices ? ab.shown.choices : []
                    AskButton {
                        required property var modelData
                        glyph: modelData.glyph
                        onClicked: { ab.ask(false); modelData.run() }
                    }
                }
                AskButton { visible: !(ab.shown && ab.shown.choices); glyph: "check"; onClicked: { ab.ask(false); if (ab.act && ab.act.run) ab.act.run() } }
            }
        }
    }
    component AskButton: Rectangle {
        id: ak
        property string glyph: ""
        signal clicked()
        anchors.verticalCenter: parent.verticalCenter
        width: 26; height: 26; radius: 13
        color: Qt.rgba(0, 0, 0, akm.containsMouse ? 0.22 : 0.12)
        Behavior on color { ColorAnimation { duration: 140 * dlg.ds } }
        // drawn, not a font glyph: font glyphs get snapped to pixels at Plasma's scale and sat off-centre.
        // Centred on the circle; the tick is placed by eye (its weight sits up-right)
        RebootGlyph { visible: ak.glyph === "reboot"; anchors.centerIn: parent; size: 17; color: dlg.cInk }
        // log out: a door frame open on the right, an arrow leaving through it
        Shape {
            visible: ak.glyph === "logout"
            anchors.fill: parent
            antialiasing: true
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: dlg.cInk; strokeWidth: 1.6; fillColor: "transparent"
                capStyle: ShapePath.RoundCap; joinStyle: ShapePath.RoundJoin
                startX: 12.2; startY: 7.6
                PathLine { x: 8.2; y: 7.6 }
                PathLine { x: 8.2; y: 18.4 }
                PathLine { x: 12.2; y: 18.4 }
                PathMove { x: 11.6; y: 13 }
                PathLine { x: 18.6; y: 13 }
                PathMove { x: 15.8; y: 10.2 }
                PathLine { x: 18.6; y: 13 }
                PathLine { x: 15.8; y: 15.8 }
            }
        }
        Shape {
            visible: ak.glyph === "check" || ak.glyph === "close"
            anchors.fill: parent
            antialiasing: true
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: dlg.cInk; strokeWidth: 1.8; fillColor: "transparent"
                capStyle: ShapePath.RoundCap; joinStyle: ShapePath.RoundJoin
                startX: ak.glyph === "check" ? 13 - 4.8 : 13 - 4.2; startY: ak.glyph === "check" ? 13 + 0.6 : 13 - 4.2
                PathLine { x: ak.glyph === "check" ? 13 - 1.6 : 13 + 4.2; y: ak.glyph === "check" ? 13 + 3.8 : 13 + 4.2 }
                PathMove { x: ak.glyph === "check" ? 13 - 1.6 : 13 + 4.2; y: ak.glyph === "check" ? 13 + 3.8 : 13 - 4.2 }
                PathLine { x: ak.glyph === "check" ? 13 + 5.0 : 13 - 4.2; y: ak.glyph === "check" ? 13 - 3.4 : 13 + 4.2 }
            }
        }
        MouseArea { id: akm; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: ak.clicked() }
    }

    component ConfirmButton: Rectangle {
        id: cb
        property string text: ""
        signal clicked()
        height: 36; radius: 18
        width: cbt.implicitWidth + 28
        color: Qt.rgba(dlg.cTextOn.r, dlg.cTextOn.g, dlg.cTextOn.b, cbm.containsMouse ? 0.24 : 0.12)
        Behavior on color { ColorAnimation { duration: 140 * dlg.ds } }
        Text { id: cbt; anchors.centerIn: parent; text: dlg.tr(cb.text); color: dlg.cTextOn
               font.family: dlg.textFont; font.pixelSize: 13; font.weight: Font.DemiBold }
        MouseArea { id: cbm; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: cb.clicked() }
    }

    // Text that doesn't fit scrolls: hold 1.4 s, glide to the end (~28 px/s, sine in/out), hold, glide back, forever.
    component Scroller: Item {
        id: sc
        property string text: ""
        property alias color: st.color
        property alias pixelSize: st.font.pixelSize
        property alias weight: st.font.weight
        // the long-text rule (as on Windows): a little smaller if that is enough (to 88 %), else it scrolls
        readonly property real shrink: st.implicitWidth > width && width > 0 && st.implicitWidth * 0.88 <= width ? width / st.implicitWidth : 1
        readonly property real naturalWidth: st.implicitWidth          // for sizing it (textWidth follows the width)
        readonly property real textWidth: st.implicitWidth * shrink
        readonly property real overflow: textWidth - width
        readonly property real travel: Math.max(800, (overflow + 2) / 28 * 1000)
        property color edgeColor: dlg.cTileOff     // the tile's colour: soft edges where text is cut off
        // 0 at the start, 1 at the end of the glide: the left edge fades in, the right one out, on the
        // glide's own timeline and easing (they follow the text's position)
        readonly property real at: sc.overflow > 1 ? Math.max(0, Math.min(1, -st.x / (sc.overflow + 2))) : 0
        implicitHeight: st.implicitHeight
        clip: true
        Text {
            id: st
            text: dlg.tr(sc.text)
            font.family: dlg.textFont
            elide: Text.ElideNone
            scale: sc.shrink; transformOrigin: Item.Left
            anchors.verticalCenter: parent.verticalCenter
            onTextChanged: x = 0
        }
        SequentialAnimation {
            running: dlg.open && dlg.ds > 0 && sc.overflow > 1
            loops: Animation.Infinite
            onRunningChanged: if (!running) st.x = 0
            PauseAnimation { duration: 1400 }
            NumberAnimation { target: st; property: "x"; to: -(sc.overflow + 2); duration: sc.travel; easing.type: Easing.InOutSine }
            PauseAnimation { duration: 1400 }
            NumberAnimation { target: st; property: "x"; to: 0; duration: sc.travel; easing.type: Easing.InOutSine }
        }
        Rectangle {
            visible: sc.overflow > 1
            anchors.left: parent.left; height: parent.height; width: 14
            opacity: sc.at
            gradient: Gradient { orientation: Gradient.Horizontal
                GradientStop { position: 0; color: sc.edgeColor }
                GradientStop { position: 1; color: Qt.rgba(sc.edgeColor.r, sc.edgeColor.g, sc.edgeColor.b, 0) } }
        }
        Rectangle {
            visible: sc.overflow > 1
            anchors.right: parent.right; height: parent.height; width: 14
            opacity: 1 - sc.at
            gradient: Gradient { orientation: Gradient.Horizontal
                GradientStop { position: 0; color: Qt.rgba(sc.edgeColor.r, sc.edgeColor.g, sc.edgeColor.b, 0) }
                GradientStop { position: 1; color: sc.edgeColor } }
        }
    }

    component Tile: Rectangle {
        id: tile
        property string icon: ""
        property string title: ""
        property string sub: ""
        property bool on: false
        property bool active: true
        signal clicked()
        implicitHeight: 56
        radius: 28
        color: on ? dlg.cTileOn : dlg.cTileOff
        Behavior on color { ColorAnimation { duration: 350 * dlg.ds; easing.type: Easing.InOutCubic } }
        opacity: !active ? 0.38 : tMouse.containsMouse ? 0.86 : 1
        Behavior on opacity { NumberAnimation { duration: 140 * dlg.ds; easing.type: Easing.InOutCubic } }
        readonly property color fg: on ? dlg.cTextOn : dlg.cTextOff
        readonly property bool iconOnly: width < 100       // a 1-cell tile: just the icon
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: tile.iconOnly ? (tile.width - 18) / 2 : 16
            anchors.rightMargin: 12
            spacing: 12
            Text {
                text: tile.icon
                font.family: dlg.iconFont
                font.pixelSize: 18
                color: tile.fg
                Behavior on color { ColorAnimation { duration: 350 * dlg.ds; easing.type: Easing.InOutCubic } }
            }
            Column {
                visible: !tile.iconOnly
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                Scroller {
                    width: parent.width
                    edgeColor: tile.color
                    text: tile.title; pixelSize: 14; weight: Font.DemiBold
                    color: tile.fg
                    Behavior on color { ColorAnimation { duration: 350 * dlg.ds; easing.type: Easing.InOutCubic } }
                }
                Scroller {
                    width: parent.width
                    edgeColor: tile.color
                    text: tile.sub; pixelSize: 12; weight: Font.Normal
                    color: tile.on ? Qt.rgba(dlg.cTextOn.r, dlg.cTextOn.g, dlg.cTextOn.b, 0.8) : dlg.cSubOff
                    Behavior on color { ColorAnimation { duration: 350 * dlg.ds; easing.type: Easing.InOutCubic } }
                }
            }
        }
        MouseArea {
            id: tMouse
            anchors.fill: parent
            hoverEnabled: true
            enabled: tile.active
            cursorShape: tile.active ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: tile.clicked()
        }
    }

    // ---------------------------------------------------------------- the card
    mainItem: Item {
        id: content
        // the spare pad: its own popup on the card's left (Plasma places it), so the menu never moves.
        // Its contents slide out from behind the card and fade in.
        PlasmaCore.Dialog {
            id: padDlg
            visualParent: dlg.sideways ? null : dlg.sideAnchor     // set afresh as it opens (placeSides)
            location: dlg.location
            type: PlasmaCore.Dialog.PopupMenu
            backgroundHints: PlasmaCore.Dialog.NoBackground
            hideOnWindowDeactivate: false
            flags: Qt.WindowStaysOnTopHint | Qt.WindowDoesNotAcceptFocus
            visible: false
            onActiveChanged: if (!active) focusT.restart()
            mainItem: Item {
                width: dlg.cardW + dlg.padGap      // Plasma puts it flush against the card: this is the gap
                height: dlg.sideTop + dlg.padH + dlg.sideBottom
                clip: true
                // goes with the card as the menu closes: one stage on Windows, so the same fade, drop and shrink
                // towards the card's middle
                opacity: card.opacity
                transform: [
                    Scale { origin.x: dlg.sideRight ? 0 : dlg.cardW + dlg.padGap; origin.y: dlg.fromTop || !parent ? 0 : parent.height; xScale: cardScale.xScale; yScale: cardScale.yScale },
                    Translate { x: (dlg.sideRight ? -1 : 1) * (1 - cardScale.xScale) * (dlg.padGap + dlg.cardW / 2); y: cardShift.y }
                ]
                Item {
                    id: padStage
                    y: dlg.sideTop
                    width: dlg.cardW; height: dlg.padH
                    x: dlg.sideRight ? dlg.padGap - 60 * (1 - dlg.padE) : 60 * (1 - dlg.padE)
                    opacity: dlg.padE
                    Rectangle {
                        anchors.fill: parent
                        radius: 28
                        color: dlg.cCard
                        border.width: 1
                        border.color: "#18ffffff"
                        MouseArea { anchors.fill: parent }
                    }
                    Text {
                        x: 20; y: 14
                        opacity: 0.8
                        text: dlg.tr("Hidden \u00B7 drag here to hide, out to show")
                        font.family: dlg.textFont; font.pixelSize: 12
                        color: dlg.cSubOff
                    }
                    Item {
                        anchors.centerIn: parent
                        width: 30; height: 30
                        visible: dlg.geoSpare.rows === 0
                        opacity: dlg.dragKey !== "" ? 0.8 : 0.45
                        Behavior on opacity { NumberAnimation { duration: 160 * dlg.ds } }
                        Rectangle { anchors.centerIn: parent; width: 30; height: 2.6; radius: 1.3; color: dlg.cSubOff; antialiasing: true }
                        Rectangle { anchors.centerIn: parent; width: 2.6; height: 30; radius: 1.3; color: dlg.cSubOff; antialiasing: true }
                    }
                    // one entry per known item; shown while hidden (or held here by a drag)
                    Repeater {
                        model: dlg.avail
                        PadEntry { required property string modelData; key: modelData }
                    }
                }
            }
        }
        // the settings card: its own popup on the card's left too, as tall as it gets with its tallest section open
        PlasmaCore.Dialog {
            id: setDlg
            visualParent: dlg.sideways ? null : dlg.sideAnchor
            location: dlg.location
            type: PlasmaCore.Dialog.PopupMenu
            backgroundHints: PlasmaCore.Dialog.NoBackground
            hideOnWindowDeactivate: false
            flags: Qt.WindowStaysOnTopHint
            visible: false
            onActiveChanged: if (!active) focusT.restart()
            mainItem: Item {
                width: dlg.cardW + dlg.padGap
                height: dlg.sideTop + Math.max(dlg.cardH, settingsCard.fullH) + dlg.sideBottom
                clip: true
                // goes with the card as the menu closes: one stage on Windows, so the same fade, drop and shrink
                // towards the card's middle
                opacity: card.opacity
                transform: [
                    Scale { origin.x: dlg.sideRight ? 0 : dlg.cardW + dlg.padGap; origin.y: dlg.fromTop || !parent ? 0 : parent.height; xScale: cardScale.xScale; yScale: cardScale.yScale },
                    Translate { x: (dlg.sideRight ? -1 : 1) * (1 - cardScale.xScale) * (dlg.padGap + dlg.cardW / 2); y: cardShift.y }
                ]
                Settings {
                    id: settingsCard
                    menu: dlg
                    orbit: dlg.orbit
                    on: dlg.setOn
                    y: dlg.sideTop
                    width: dlg.cardW; height: Math.max(dlg.cardH, settingsCard.fullH)
                    x: dlg.sideRight ? dlg.padGap - 60 * (1 - dlg.setE) : 60 * (1 - dlg.setE)
                    opacity: dlg.setE
                }
            }
        }
        SequentialAnimation {
            id: setAnim
            property real to: 1
            NumberAnimation { target: dlg; property: "setE"; to: setAnim.to; duration: 300 * dlg.ds; easing.type: Easing.InOutCubic }
            ScriptAction { script: if (setAnim.to === 0) setDlg.visible = false }
        }
        // edit-mode animations (a Dialog only takes Items as children)
            Timer { id: focusT; interval: 120; onTriggered: dlg.checkFocus() }
        Timer {
            id: flipT
            interval: dlg.actionIdx === 0 ? 4000 : 2600
            repeat: true
            running: dlg.open && dlg.actionGroups.length > 0 && !dlg.barAsking && !dlg.barHover
            onTriggered: dlg.actionIdx = (dlg.actionIdx + 1) % (dlg.actionGroups.length + 1)
        }
        SequentialAnimation {
            id: padAnim
            property real to: 1
            NumberAnimation { target: dlg; property: "padE"; to: padAnim.to; duration: 300 * dlg.ds; easing.type: Easing.InOutCubic }
            ScriptAction { script: if (padAnim.to === 0) padDlg.visible = false }
        }
        Timer { id: movingT; interval: 400; onTriggered: if (!dlg.editing) dlg.moving = false }
        width: dlg.em * 2 + dlg.cardW
        height: card.height + (dlg.sideways ? 0 : dlg.gap)       // beside a side panel the card ends at the widget's foot
        focus: true
        Keys.onEscapePressed: {
            if (dlg.setOn) dlg.setSettings(false)
            else if (dlg.editing) dlg.setEditing(false)
            else if (dlg.batConfirm) { dlg.batConfirm = false; dlg.refreshBattery() }      // back to the slider
            else if (dlg.batSlider) dlg.leaveSlider()
            else dlg.close()
        }
        Keys.onReturnPressed: if (dlg.batSlider && !dlg.batConfirm) dlg.applyLimit()
        Keys.onEnterPressed: if (dlg.batSlider && !dlg.batConfirm) dlg.applyLimit()
        // arrow keys: Left/Right switch the pill under the pointer. Pointer elsewhere: Up/Down pick a pill
        // (GPU first) and a ring shows which one.
        Keys.onPressed: event => {
            const pills = [gpuPill, profPill]
            const over = gpuPill.pointerOver ? 0 : profPill.pointerOver ? 1 : -1
            if ((event.key === Qt.Key_Left || event.key === Qt.Key_Right) && dlg.batSlider && !dlg.batConfirm) {
                dlg.batSliderVal = event.key === Qt.Key_Left ? 80 : 100           // slider: Left = 80, Right = 100
                dlg.refreshBattery()
                event.accepted = true
                return
            }
            if (event.key === Qt.Key_Left || event.key === Qt.Key_Right) {
                if (over >= 0) dlg.keyPill = over
                else dlg.keyNav = true
                pills[dlg.keyPill].step(event.key === Qt.Key_Left ? -1 : 1)
                event.accepted = true
            } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                dlg.keyPill = event.key === Qt.Key_Up ? 0 : 1
                dlg.keyNav = true
                event.accepted = true
            }
        }

        ParallelAnimation {
            id: openAnim
            NumberAnimation { target: card; property: "opacity"; to: 1; duration: 180 * dlg.ds; easing.type: Easing.InOutCubic }
            NumberAnimation { target: cardShift; properties: "x,y"; to: 0; duration: 320 * dlg.ds; easing.type: Easing.InOutCubic }
            NumberAnimation { target: cardScale; properties: "xScale,yScale"; to: 1; duration: 320 * dlg.ds; easing.type: Easing.InOutCubic }
        }
        SequentialAnimation {
            id: closeAnim
            ParallelAnimation {
                NumberAnimation { target: card; property: "opacity"; to: 0; duration: 150 * dlg.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: cardShift; property: "y"; to: dlg.sideways ? 0 : dlg.fromTop ? -12 : 12; duration: 160 * dlg.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: cardShift; property: "x"; to: dlg.sideways ? (dlg.fromLeft ? -12 : 12) : 0; duration: 160 * dlg.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: cardScale; properties: "xScale,yScale"; to: 0.96; duration: 160 * dlg.ds; easing.type: Easing.InOutCubic }
            }
            ScriptAction { script: { dlg.sideAway(); dlg.visible = false; dlg.closing = false } }
        }
        ListModel { id: tileModel }
        Timer { id: settleT; interval: 600; onTriggered: { dlg.settled = true; dlg.refreshBattery(); dlg.refreshUpdates() } }
        Connections {
            target: dlg.orbit
            function onGhItemsChanged() { dlg.syncTiles() }
            function onKbSyncChanged() { dlg.syncTiles() }
            function onDgpuKbdChanged() { dlg.syncTiles() }
            function onNoDgpuChanged() { dlg.syncTiles(); dlg.updateAvail() }
            function onDeviceChanged() { dlg.syncTiles() }
            function onLangChanged() { dlg.refreshBattery(); Qt.callLater(dlg.refreshUpdates) }
            function onBatteryChanged() { dlg.refreshBattery(); dlg.updateAvail() }
            function onLimitApplyingChanged() { dlg.refreshBattery() }
            function onUpdatesChanged() { Qt.callLater(dlg.refreshUpdates) }
            function onUpdProgChanged() { Qt.callLater(dlg.refreshUpdates) }
            function onUpdRunningChanged() { Qt.callLater(dlg.refreshUpdates) }
            function onUpdStartingChanged() { Qt.callLater(dlg.refreshUpdates) }
            function onUpdCheckingChanged() { Qt.callLater(dlg.refreshUpdates) }
            function onUpdCheckProgChanged() { Qt.callLater(dlg.refreshUpdates) }
            function onWidgetNewChanged() { Qt.callLater(dlg.refreshUpdates) }
            function onWidgetUpdatingChanged() { Qt.callLater(dlg.refreshUpdates) }
        }

        // the stage: the card, the spare pad (edit mode), every movable item, the action bars and the edit
        // circle. It carries the open / close animation.
        Item {
            id: card
            width: content.width
            height: dlg.stageH
            y: dlg.fromTop ? dlg.gap : 0
            transform: [
                Scale { id: cardScale; origin.x: dlg.cardX + dlg.cardW / 2; origin.y: dlg.fromTop ? 0 : card.height },
                Translate { id: cardShift }
            ]
            Rectangle {
                id: cardBg
                x: dlg.cardX; y: dlg.cardY
                width: dlg.cardW; height: dlg.cardH
                radius: 28
                color: dlg.cCard
                border.width: 1
                border.color: "#18ffffff"
                Behavior on height { enabled: dlg.moving; NumberAnimation { duration: 260 * dlg.ds; easing.type: Easing.InOutCubic } }
                MouseArea { anchors.fill: parent; enabled: dlg.editing }      // gaps don't finish editing
            }
            // rows for the open animation's order (0 = nearest the widget)
            Item {
                id: col
                width: dlg.innerW
                readonly property int rowCount: dlg.geoShown.rows
                function orderOf(r) { return dlg.fromTop ? r : rowCount - 1 - r }
            }

            Slot {
                key: "gpu"
                    Pill {
                        id: gpuPill
                        anchors.fill: parent
                        color: dlg.orbit ? dlg.orbit.modeColor(dlg.gpuShown) : "#f5d361"
                        title: !dlg.orbit ? "" : dlg.orbit.gpuUnknown && !dlg.orbit.reqGpu ? "\u2013" : dlg.orbit.modeName(dlg.gpuShown)
                        order: dlg.gpuOrder.indexOf(dlg.gpuShown)
                        sub: !dlg.orbit ? "" : dlg.orbit.reqGpu ? (dlg.orbit.pending && dlg.orbit.reqGpu === dlg.orbit.mode ? "Cancelling\u2026" : "Switching\u2026")
                             : dlg.orbit.pending ? (dlg.orbit.pending === "eco" && dlg.orbit.ecoLogoutReady
                                                    && !dlg.orbit.crossesMux(dlg.orbit.mode, "eco") ? "Logout or reboot" : "After reboot")
                             : "GPU mode"
                        busy: dlg.orbit ? dlg.orbit.reqGpu !== "" : false
                        pulsing: busy
                        canPrev: dlg.open && dlg.gpuStep(-1) !== null
                        canNext: dlg.open && dlg.gpuStep(1) !== null
                        selected: dlg.keyNav && dlg.keyPill === 0 && !gpuPill.pointerOver && !profPill.pointerOver
                        onHovered: dlg.keyPill = 0
                        onPrev: dlg.gpuGo(-1)
                        onNext: dlg.gpuGo(1)
                    }
            }
            Slot {
                key: "prof"
                    Pill {
                        id: profPill
                        anchors.fill: parent
                        color: dlg.profileColor(dlg.profShown)
                        title: !dlg.orbit ? "" : dlg.orbit.profileUnknown ? "\u2013" : dlg.orbit.profileName(dlg.profShown)
                        order: dlg.profShown
                        sub: dlg.orbit && dlg.orbit.reqProfile >= 0 ? "Switching\u2026" : "Power profile"
                        busy: dlg.orbit ? dlg.orbit.reqProfile >= 0 : false
                        canPrev: dlg.open && dlg.profStep(-1) !== null
                        canNext: dlg.open && dlg.profStep(1) !== null
                        selected: dlg.keyNav && dlg.keyPill === 1 && !gpuPill.pointerOver && !profPill.pointerOver
                        onHovered: dlg.keyPill = 1
                        onPrev: dlg.profGo(-1)
                        onNext: dlg.profGo(1)
                        Connections {
                            target: dlg.orbit
                            function onProfileLanded() { profPill.stripesLand() }
                            function onProfileFailed() { profPill.stripesFail() }
                        }
                    }
            }
            Slot {
                id: healthSlot
                key: "health"
                    BarPill {
                        id: healthBar
                        compactDrop: 2               // 2 cells: health and the limit (the slider's handle)
                        onCompactChanged: dlg.refreshBattery()
                        plain: dlg.editing || dlg.moving
                        readonly property int rowOrder: healthSlot.order
                        anchors.fill: parent
                        menu: dlg
                        hoverable: [true, false, true]
                        onHoverChanged: dlg.refreshBattery()
                        // "Limit" opens the slider (press and release over it); in slider mode a press
                        // anywhere picks 80 or 100 from where it lands, dragging follows, release applies
                        onPressed: (x, y, overLimit) => {
                            if (!dlg.batSlider && !dlg.batConfirm && !dlg.orbit.limitApplying && overLimit) { dlg.limPress = true; return }
                            if (!dlg.batSlider || dlg.batConfirm) return
                            dlg.batDragging = true
                            dlg.batSliderVal = dlg.limitFromX(x)
                            dlg.refreshBattery()
                        }
                        onMoved: x => {
                            if (!dlg.batDragging) return
                            const v = dlg.limitFromX(x)
                            if (v !== dlg.batSliderVal) { dlg.batSliderVal = v; dlg.refreshBattery() }
                        }
                        onReleased: (x, y, overLimit) => {
                            if (dlg.limPress) { dlg.limPress = false; if (overLimit) dlg.enterSlider(); return }
                            if (dlg.batDragging) dlg.applyLimit()
                        }
                        // 100 %: [Once]  Confirm?  [Permanently] over the lavender bar. Hidden, it takes no
                        // input at all (a faded-out prompt once set a permanent 100 % on Windows).
                        Item {
                            anchors.fill: parent
                            anchors.leftMargin: 10; anchors.rightMargin: 10
                            visible: opacity > 0
                            enabled: dlg.batConfirm
                            opacity: dlg.batConfirm ? 1 : 0
                            Behavior on opacity { NumberAnimation { duration: 180 * dlg.ds; easing.type: Easing.InOutCubic } }
                            MouseArea { anchors.fill: parent }                // the bar underneath takes nothing meanwhile
                            ConfirmButton { id: onceBtn; anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter
                                            text: "Once"; onClicked: if (dlg.batConfirm) dlg.sendLimit(100, true) }
                            Text {
                                // centred in the space between the two buttons (they differ in width)
                                x: (onceBtn.x + onceBtn.width + permBtn.x) / 2 - width / 2
                                anchors.verticalCenter: parent.verticalCenter
                                visible: !healthBar.compact
                                text: dlg.tr("Confirm?")
                                font.family: dlg.textFont; font.pixelSize: 14; font.weight: Font.DemiBold
                                color: dlg.cTextOn
                                SequentialAnimation on opacity {
                                    running: dlg.batConfirm && dlg.ds > 0
                                    loops: Animation.Infinite
                                    NumberAnimation { to: 0.4; duration: 560; easing.type: Easing.InOutSine }
                                    NumberAnimation { to: 1; duration: 560; easing.type: Easing.InOutSine }
                                }
                            }
                            ConfirmButton { id: permBtn; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                                            text: healthBar.compact ? "Always" : "Permanently"; onClicked: if (dlg.batConfirm) dlg.sendLimit(100, false) }
                        }
                    }
            }
            Slot {
                id: powerSlot
                key: "power"
                    BarPill {
                        id: powerBar
                        compactDrop: 1               // 2 cells: charge and time, no watts
                        onCompactChanged: dlg.refreshBattery()
                        plain: dlg.editing || dlg.moving
                        readonly property int rowOrder: powerSlot.order
                        anchors.fill: parent
                        menu: dlg
                        hoverable: [true, false, true]
                        onHoverChanged: dlg.refreshBattery()
                        onReleased: { dlg.close(); dlg.orbit.openPowerSettings() }
                    }
            }
            Slot {
                id: updSlot
                key: "upd"
                    BarPill {
                        id: updBar
                        compactDrop: 2               // 2 cells: the first two counts
                        onCompactChanged: dlg.refreshUpdates()
                        plain: dlg.editing || dlg.moving
                        readonly property int rowOrder: updSlot.order
                        anchors.fill: parent
                        menu: dlg
                        hoverable: title === "Checking" ? [false, false, false] : [true, true, false]     // a check has no more to say
                        onHoverChanged: dlg.refreshUpdates()
                        onReleased: dlg.updClicked()
                    }
            }
            Repeater {
                model: tileModel
                Slot {
                    key: model.key
                    Tile {
                        anchors.fill: parent
                        icon: model.icon
                        title: model.title
                        sub: model.sub
                        on: model.on
                        active: model.en
                        onClicked: dlg.tileClicked(model.key, model.ghId, model.ghLabel)
                    }
                }
            }
            // a dragged item that still looks like a pad entry, drawn on the card's side
            EntryLook {
                z: 60
                visible: dlg.dragKey !== "" && dlg.dragStyle === "entry"
                key: dlg.dragKey
                lifted: true
                x: dlg.dragCX - dlg.dragOffX; y: dlg.dragCY - dlg.dragOffY
                width: dlg.dragKey ? dlg.spanW(dlg.spanOf(dlg.dragKey)) : 0
                height: dlg.dragKey ? dlg.keyH(dlg.dragKey) : 0
                scale: 1.04
            }
            // pending actions (thin amber bars), last in the card: one fixed slot per key
            Column {
                id: actionsCol
                x: dlg.cardX + 12
                y: dlg.cardY + 12 + dlg.geoShown.h
                width: dlg.innerW
                Repeater {
                    model: dlg.actionKeys
                    ActionBar {
                        required property var modelData
                        width: dlg.innerW
                        key: modelData
                    }
                }
            }
            // the gear, on the card's top-right corner: the settings card
            Rectangle {
                x: dlg.cardX + dlg.cardW - 3 - 13; y: dlg.cardY + 3 - 13
                width: 26; height: 26; radius: 13
                color: dlg.setOn ? dlg.cTileOn : gearM.containsMouse ? "#3a3740" : dlg.cTileOff
                Behavior on color { ColorAnimation { duration: 200 * dlg.ds } }
                border.width: 1
                border.color: "#22ffffff"
                Text {
                    anchors.centerIn: parent
                    text: dlg.setOn ? "close" : "settings"
                    renderType: Text.QtRendering
                    font.family: dlg.iconFont; font.pixelSize: 15
                    color: dlg.setOn ? dlg.cTextOn : dlg.cTextOff
                }
                MouseArea { id: gearM; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                            onClicked: dlg.setSettings(!dlg.setOn) }
            }
            // the edit circle, on the card's top-left corner
            Rectangle {
                x: dlg.cardX + 3 - 13; y: dlg.cardY + 3 - 13
                width: 26; height: 26; radius: 13
                color: dlg.editing ? dlg.cTileOn : editM.containsMouse ? "#3a3740" : dlg.cTileOff
                Behavior on color { ColorAnimation { duration: 200 * dlg.ds } }
                border.width: 1
                border.color: "#22ffffff"
                Text {
                    anchors.centerIn: parent
                    text: dlg.editing ? "check" : "edit"
                    renderType: Text.QtRendering
                    font.family: dlg.iconFont; font.pixelSize: 15
                    color: dlg.editing ? dlg.cTextOn : dlg.cTextOff
                }
                MouseArea { id: editM; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                            onClicked: dlg.setEditing(!dlg.editing) }
            }
        }
    }
}

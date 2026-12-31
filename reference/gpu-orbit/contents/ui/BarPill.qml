// A bar pill in the menu (Health / Power): tile layout (56 px, radius 28, track #2b2930), icon + title over a
// line of details "a  ·  b  ·  c", on top of a fill bar from the left. Port of the Windows BarPill:
//  - the fill is a full-width layer revealed from the left by a clip; everything is clipped to the pill's
//    rounded shape, so the fill takes the track's ends
//  - opening: one front sweeps from the left with the row (delay, 480 ms, cubic in-out); the fill shows up
//    to min(front, value), the hatch rides inside the fill, the chevrons show from the value up to
//    min(front, limit) (while charging the front runs on to the limit); later changes slide (300 ms)
//  - crosshatch over the part past `overFrom` (lime darkened 45 %, 85 %, 30 % of a 6 px period, both
//    diagonals), inside the fill; it appears by a front sweeping from the limit out to the value, and goes
//    by its left edge wiping across to the value (900 ms, cubic in-out)
//  - chevrons (">" bands, 8 px thick, 16 px apart, chevColor 20 %) from the value to `chevTo`, drifting right
//    20 px/s; fade in 400 ms once the fill has settled, out 250 ms; the limit end moves slowly (1100 ms sine)
//  - text drawn twice: light on the track, dark inside the fill's clip, so the split is exactly at the
//    fill's edge, mid-letter if need be (slider mode: lavender ink)
//  - the title and each detail change by sliding up and fading (out 150 ms, in 170 ms); pieces changed in
//    one update go out together, swap at once, then come in while unchanged pieces glide to their new
//    place (260 ms); a change mid-way is picked up at the end (or turned round, while coming in)
//  - hover is worked out from the pointer's position (a hovered piece keeps at least its width)

import QtQuick
import QtQuick.Shapes

Rectangle {
    id: bp

    property var menu                     // OrbitMenu (palette, fonts, ds, open/settled)
    function say(s) { return menu ? menu.tr(s) : s }     // its language (Lang.js)
    property string icon: ""
    property color fillColor: "#ff5c60"
    property real value: 0                // fill, 0..100
    property real overFrom: -1            // hatch from here (%) up to the value; -1: none
    property bool charging: false         // chevrons from the value up to chevTo
    property real chevTo: 100
    property color chevColor: "#b5dc5a"   // the bar's own colour, also while the fill is red
    property bool lavender: false         // slider mode ink
    property bool pulsing: false          // "Applying…": title and details pulse
    property bool pulseSub: false         // only the details pulse ("Stuck")
    property bool shimmer: false          // good charging: a glint sweeps across the title's last word
    property bool warn: false             // slow charging: that word glows red, breathing
    // Title detail: "AC adapter" + "  ·  Best". The detail (tail) is its own piece: it slides in from the
    // right as the title widens (tailShown), and its last word (shimmerTail) carries the glint / red glow.
    property string tail: ""              // e.g. "65 W  ·  Good" or "Best"; "" for none
    property string shimmerTail: ""       // the rating word: a suffix of tail
    property bool tailShown: false
    property real tailE: 0                // 0 hidden .. 1 shown (cubic in-out by the clock, see tween)
    onTailShownChanged: tween("tailE", tailShown ? 1 : 0, tailShown ? 520 : 300)
    // glint position across the word: -0.4 .. 1.4 (off both ends), 1.6 s sweep then 1.8 s rest
    property real glint: -0.4
    property real glintOp: shimmer && ds > 0 && tailE > 0.98 ? 1 : 0
    Behavior on glintOp { NumberAnimation { duration: 400 * bp.ds; easing.type: Easing.InOutSine } }
    SequentialAnimation on glint {
        running: bp.glintOp > 0
        loops: Animation.Infinite
        NumberAnimation { from: -0.4; to: 1.4; duration: 2200; easing.type: Easing.InOutSine }
        PauseAnimation { duration: 1100 }
    }
    // red glow: 0.25 .. 1, 1.3 s each way (sine); fades in/out with the state
    property real warnOp: warn && tailE > 0.98 ? 1 : 0
    Behavior on warnOp { NumberAnimation { duration: 400 * bp.ds; easing.type: Easing.InOutSine } }
    property real warnPulse: 1
    // slow charging: the rating word turns red, breathing between a light and a full tint (a deep red on
    // the fill's dark ink); drainWarn does the same to the middle detail (the watts) while plugged in but
    // draining
    property bool drainWarn: false
    property real drainOp: drainWarn ? 1 : 0
    Behavior on drainOp { NumberAnimation { duration: 400 * bp.ds; easing.type: Easing.InOutSine } }
    function warnCol(c, op) {
        if (op <= 0) return c
        return Qt.tint(c, Qt.rgba(1, 0.27, 0.23, op * (0.45 + 0.5 * warnPulse)))
    }
    SequentialAnimation on warnPulse {
        running: (bp.warnOp > 0 || bp.drainOp > 0) && bp.ds > 0
        loops: Animation.Infinite
        NumberAnimation { to: 0.25; duration: 1300; easing.type: Easing.InOutSine }
        NumberAnimation { to: 1; duration: 1300; easing.type: Easing.InOutSine }
        onRunningChanged: if (!running) bp.warnPulse = 1
    }
    property var hoverable: [false, false, false]
    property int hover: -1                // detail piece under the pointer
    property real sweepDelay: 0           // set before the menu opens (the row's own timing)
    property real sweepMs: 480
    property bool pulseSecond: false      // only the second detail pulses ("Release to set")
    property bool plainSub: false         // the details in the tiles' weight; else the first one, a reading, stands out
    property bool textDimmed: false       // the confirm prompt covers the text row
    signal pressed(real x, real y, bool overDetail1)
    signal moved(real x)
    signal released(real x, real y, bool overDetail1)

    readonly property real barW: width > 0 ? width : 320
    readonly property real ds: menu ? menu.ds : 1
    height: 56
    radius: plain ? 28 : 0                // the corner caps round the ends (one antialiased edge, no seam)
    // plain: the menu's edit mode. The bar may pass over other items, where the card-coloured caps would
    // show as squares, so it rounds itself instead, and the hatch and chevrons (the only parts that reach
    // the ends) fade out meanwhile
    property bool plain: false
    // 2 cells in the menu: the menu's rule is a title and at most two details, so the detail named here
    // goes, and so does the title's own detail (the tail)
    readonly property bool compact: width > 0 && width < 250
    property int compactDrop: 2
    property var rawDetails: ["", "", ""]
    onCompactChanged: setDetails(rawDetails[0], rawDetails[1], rawDetails[2])
    property real decoOp: plain ? 0 : 1
    Behavior on decoOp { NumberAnimation { duration: 200 * bp.ds; easing.type: Easing.InOutCubic } }
    color: menu ? menu.cTileOff : "#2b2930"

    // ---------------------------------------------------------------- tweens (cubic in-out by the clock)
    property var tw: ({})
    function ease(u) { return u < 0.5 ? 4 * u * u * u : 1 - Math.pow(-2 * u + 2, 3) / 2 }
    // the opening front with chevrons ahead of the fill: the same start as ease(), then top speed to the end
    // instead of slowing down (the chevrons, being last, got all of the slowing and crept in); 2/3 of the time
    function holdEase(u) { const v = u * 2 / 3; return v < 0.5 ? 4 * v * v * v : 0.5 + 3 * (v - 0.5) }
    function sineEase(u) { return -(Math.cos(Math.PI * u) - 1) / 2 }
    function tween(prop, to, ms, delay, sine, done) {
        const now = Date.now()
        if (ds === 0 || ms <= 0) { delete tw[prop]; bp[prop] = to; if (done) done(); return }
        tw[prop] = { from: bp[prop], to: to, t0: now + (delay || 0), dur: ms, kind: sine === "hold" ? 2 : sine ? 1 : 0,
                     done: done || null }
        twTick.running = true
    }
    function stopTween(prop) { delete tw[prop] }
    FrameAnimation {
        id: twTick
        onTriggered: {
            const now = Date.now()
            let any = false
            const done = []
            for (const k in bp.tw) {
                const t = bp.tw[k]
                any = true
                if (now < t.t0) continue
                const u = Math.min(1, (now - t.t0) / t.dur)
                bp[k] = t.from + (t.to - t.from) * (t.kind === 1 ? bp.sineEase(u) : t.kind === 2 ? bp.holdEase(u) : bp.ease(u))
                if (u >= 1) { delete bp.tw[k]; if (t.done) done.push(t.done) }
            }
            for (const f of done) f()
            if (!any) running = false
        }
    }

    // ---------------------------------------------------------------- fill and front
    property real fillPx: 0               // the fill's edge (px), animated
    property real front: 0                // opening sweep front
    property bool sweeping: false
    readonly property real valuePx: barW * Math.max(0, Math.min(100, value)) / 100
    readonly property real fillVis: sweeping ? Math.min(front, valuePx) : fillPx
    property bool settledFill: true
    function openSweep() {
        stopTween("fillPx"); stopTween("front")
        sweeping = true
        front = 0
        fillPx = valuePx
        settledFill = false
        const chevAhead = charging && chevPx - valuePx > 2
        const to = charging ? Math.max(valuePx, chevPx) : valuePx
        overPlace()
        chevPlace(true)
        tween("front", to, chevAhead ? sweepMs * 2 / 3 : sweepMs, sweepDelay, chevAhead ? "hold" : false, () => { bp.sweeping = false; bp.fillPx = bp.valuePx; bp.settledFill = true; bp.chevPlace(false) })
    }
    onValuePxChanged: {
        if (!menu || !menu.open || sweeping) { if (!sweeping) fillPx = valuePx; overPlace(); chevPlace(false); return }
        settledFill = false
        tween("fillPx", valuePx, 300, 0, false, () => { bp.settledFill = true; bp.chevPlace(false) })
        overUpdate()
        chevPlace(false)
    }

    // ---------------------------------------------------------------- hatch (inside the fill)
    property real overL: barW                // left edge (the limit)
    property real overR: barW                // right edge (a front out to the value)
    property bool overShown: false
    readonly property real overPx: overFrom < 0 ? barW : barW * Math.max(0, Math.min(100, overFrom)) / 100
    onOverPxChanged: overUpdate()
    function overPlace() {                // no animation: put it where it belongs
        stopTween("overL"); stopTween("overR")
        overShown = overPx < valuePx - 0.5
        overL = overShown ? overPx : valuePx
        overR = valuePx
    }
    function overUpdate() {
        const show = overPx < valuePx - 0.5
        const anim = menu && menu.open && ds > 0 && !sweeping
        if (!anim) { overPlace(); return }
        if (show) {
            const moved = Math.abs(overL - overPx) >= 0.5
            if (!overShown || moved) {
                stopTween("overL"); stopTween("overR")
                overL = overPx; overR = overPx
                tween("overR", valuePx, 900)       // the front sweeps out to the charge
            } else if (!tw.overR) overR = valuePx
        } else if (overShown) {
            stopTween("overR")
            tween("overL", valuePx, 900)          // the left edge wipes across to the charge
        }
        overShown = show
    }

    // ---------------------------------------------------------------- chevrons (charge -> limit)
    readonly property real chevPx: barW * Math.max(0, Math.min(100, chevTo)) / 100
    property real chevL: 0
    property real chevR: 0
    property real chevOp: 0
    property bool chevOn: false
    property real chevShift: 0
    property real chevLTo: -1             // where the ends are or are heading: an end that hasn't moved is
    property real chevRTo: -1             // left alone (a reading used to restart the slow limit slide)
    onChevPxChanged: chevPlace(false)
    onChargingChanged: chevPlace(false)
    function chevPlace(opening) {
        const on = charging && chevPx - valuePx > 2         // right up to the limit
        const anim = menu && menu.open && ds > 0
        if (on && opening && anim) {          // the opening front reveals them, together with the fill
            stopTween("chevL"); stopTween("chevR"); stopTween("chevOp")
            chevL = valuePx; chevR = chevPx; chevOp = 1; chevOn = true
            chevLTo = valuePx; chevRTo = chevPx
            return
        }
        if (on) {
            if (anim && chevOn) {
                if (Math.abs(valuePx - chevLTo) >= 0.5) tween("chevL", valuePx, 300)
                if (Math.abs(chevPx - chevRTo) >= 0.5) tween("chevR", chevPx, 1100, 0, true)   // the limit end: slow, like the hatch
            } else { stopTween("chevL"); stopTween("chevR"); chevL = valuePx; chevR = chevPx }
            chevLTo = valuePx; chevRTo = chevPx
        }
        if (on === chevOn) return
        chevOn = on
        if (!anim) { chevOp = on ? 1 : 0; return }
        if (on) { chevOp = 0; tween("chevOp", 1, 400, settledFill ? 0 : 320) }
        else tween("chevOp", 0, 250)
    }
    NumberAnimation on chevShift { from: 0; to: 16; duration: 800; loops: Animation.Infinite; running: bp.chevOp > 0 && bp.ds > 0 }

    // ---------------------------------------------------------------- text state
    property string title: ""
    property string tCur: ""
    property real tOp: 1
    property real tY: 0
    property int tPhase: 0
    onTitleChanged: {
        minW = [0, 0, 0]          // other details now: the width held for the text under the pointer was the old one's
        titleStep()
    }
    function titleStep() {
        if (!menu || !menu.settled) { stopTween("tOp"); stopTween("tY"); tPhase = 0; tCur = title; tOp = 1; tY = 0; return }
        if (tPhase === 1) return                       // going out: the swap picks it up
        if (title === tCur) return
        tPhase = 1
        const ms = Math.max(40, 150 * tOp)                // a partly-shown text has less way to go
        tween("tOp", 0, ms); tween("tY", -6, ms, 0, false, () => {
            bp.tCur = bp.title; bp.tY = 6; bp.tPhase = 2
            bp.tween("tOp", 1, 170); bp.tween("tY", 0, 170, 0, false, () => { bp.tPhase = 0; if (bp.title !== bp.tCur) bp.titleStep() })
        })
    }

    property var dWant: ["", "", ""]
    property var dCur: ["", "", ""]
    property int dPhase: 0
    // per piece: opacity, y, x offset; dots: opacity, x offset
    property real s0op: 1; property real s1op: 1; property real s2op: 1
    property real s0y: 0;  property real s1y: 0;  property real s2y: 0
    property real s0dx: 0; property real s1dx: 0; property real s2dx: 0
    property real d0op: 1; property real d1op: 1
    property real d0dx: 0; property real d1dx: 0
    property var minW: [0, 0, 0]
    function setDetails(a, b, c) {
        rawDetails = [a, b, c]
        dWant = [a, b, c]
        if (compact) dWant[compactDrop] = ""
        if (!menu || !menu.settled) {
            dPhase = 0
            for (const k of ["s0op", "s1op", "s2op", "d0op", "d1op"]) { stopTween(k); bp[k] = 1 }
            for (const k of ["s0y", "s1y", "s2y", "s0dx", "s1dx", "s2dx", "d0dx", "d1dx"]) { stopTween(k); bp[k] = 0 }
            dCur = dWant.slice()
            return
        }
        if (dPhase !== 0) return
        if (dWant[0] === dCur[0] && dWant[1] === dCur[1] && dWant[2] === dCur[2]) return
        detailsStep()
    }
    function pieceX(k) {            // x of piece k (0 seg0, 1 dot0, 2 seg1, 3 dot1, 4 seg2) in the row, or null
        const it = [lightRow.seg0, lightRow.dot0, lightRow.seg1, lightRow.dot1, lightRow.seg2][k]
        return it.visible ? it.x : null
    }
    function detailsStep() {
        const oldX = [0, 1, 2, 3, 4].map(pieceX)
        const ch = [0, 1, 2].map(i => dWant[i] !== dCur[i])
        dPhase = 1
        let outs = 0
        const swap = () => {
            for (let i = 0; i < 3; i++) if (ch[i]) bp["s" + i + "op"] = 0
            dCur = dWant.slice()
            lightRow.forceLayout()
            for (let k = 0; k < 5; k++) {
                const nx = pieceX(k)
                if (nx === null) continue
                const isSeg = k % 2 === 0
                const i = k >> 1
                const pre = isSeg ? "s" + i : "d" + i
                if ((isSeg && ch[i]) || oldX[k] === null) {     // new text or a piece appearing: in from below
                    bp[pre + "dx"] = 0
                    bp[pre + "op"] = 0
                    tween(pre + "op", 1, 170)
                    if (isSeg) { bp[pre + "y"] = 6; tween(pre + "y", 0, 170) }
                } else {                                          // same text, new place: glide there
                    const dx = oldX[k] - nx
                    if (Math.abs(dx) > 0.5) { bp[pre + "dx"] = dx; tween(pre + "dx", 0, 260) }
                }
            }
            dPhase = 2
            Qt.callLater(() => tween("dEnd", 1, 260, 0, false, () => {
                bp.dPhase = 0
                if (bp.dWant[0] !== bp.dCur[0] || bp.dWant[1] !== bp.dCur[1] || bp.dWant[2] !== bp.dCur[2]) bp.detailsStep()
            }))
        }
        for (let i = 0; i < 3; i++) {
            if (!ch[i] || oldX[2 * i] === null) continue
            outs++
            tween("s" + i + "op", 0, 150)
            tween("s" + i + "y", -6, 150)
        }
        dEnd = 0
        if (outs === 0) swap()
        else tween("dEnd", 1, 150, 0, false, swap)
    }
    property real dEnd: 0

    // ---------------------------------------------------------------- plug-in glint
    // A soft band of light sweeps the whole pill (900 ms, sine); `done` runs as it passes two thirds of
    // the way, which is when the detail starts sliding in, so the light seems to hand over to the word.
    property real pillGlint: -1           // band centre as a fraction of the width; -1 = off
    function plugGlint(done) {
        if (ds === 0) { if (done) done(); return }
        pillGlint = -0.25
        tween("pillGlint", 1.25, 900, 0, true, () => { bp.pillGlint = -1 })
        if (done) glintHandT.fire = done, glintHandT.restart()
    }
    Timer { id: glintHandT; interval: 560; property var fire: null; onTriggered: if (fire) { const f = fire; fire = null; f() } }

    // ---------------------------------------------------------------- pulse ("Applying…")
    property real pulseOp: 1
    SequentialAnimation on pulseOp {
        running: (bp.pulsing || bp.pulseSub || bp.pulseSecond) && bp.ds > 0
        loops: Animation.Infinite
        NumberAnimation { to: 0.4; duration: 560; easing.type: Easing.InOutSine }
        NumberAnimation { to: 1; duration: 560; easing.type: Easing.InOutSine }
        onRunningChanged: if (!running) bp.pulseOp = 1
    }

    // ---------------------------------------------------------------- long text
    // The menu's long-text rule (Scroller): a little smaller if that is enough (to 88 %), else it glides, between the same
    // edges as in a tile. Worked out here once, so the light and the dark copy stay on top of each other.
    readonly property real textX: 16 + 18 + 12
    readonly property real textRoom: Math.max(1, barW - textX - 12)
    function shrinkOf(w) { return w > textRoom && w * 0.88 <= textRoom ? textRoom / w : 1 }
    readonly property real tShrink: shrinkOf(lightRow.titleW)
    readonly property real dShrink: shrinkOf(lightRow.detailW)
    readonly property real tOver: lightRow.titleW * tShrink - textRoom
    readonly property real dOver: lightRow.detailW * dShrink - textRoom
    property real tAt: 0                  // how far along the glide: 0 at the start, 1 at the end
    property real dAt: 0
    component Glide: SequentialAnimation {
        id: gl
        property string at
        property real over: 0
        readonly property real travel: Math.max(800, (over + 2) / 28 * 1000)
        running: bp.menu !== null && bp.menu !== undefined && bp.menu.open && bp.ds > 0 && over > 1
        loops: Animation.Infinite
        onRunningChanged: if (!running) bp[at] = 0
        PauseAnimation { duration: 1400 }
        NumberAnimation { target: bp; property: gl.at; to: 1; duration: gl.travel; easing.type: Easing.InOutSine }
        PauseAnimation { duration: 1400 }
        NumberAnimation { target: bp; property: gl.at; to: 0; duration: gl.travel; easing.type: Easing.InOutSine }
    }
    Glide { at: "tAt"; over: bp.tOver }
    Glide { at: "dAt"; over: bp.dOver }
    component Window: Item {              // one line of text, cut off softly at the tile's text edges when it glides
        id: wi
        default property alias line: hold.data
        property real over: 0
        property real at: 0
        property color edge
        width: bp.textRoom; height: hold.childrenRect.height
        Item {
            y: -6; width: parent.width; height: parent.height + 12      // room for the lines' slide up and down
            clip: wi.over > 1
            Item { id: hold; y: 6; x: wi.over > 1 ? -wi.at * (wi.over + 2) : 0 }
            Rectangle {
                visible: wi.over > 1; opacity: wi.at
                y: 6; width: 14; height: wi.height
                gradient: Gradient { orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: wi.edge }
                    GradientStop { position: 1; color: Qt.rgba(wi.edge.r, wi.edge.g, wi.edge.b, 0) } }
            }
            Rectangle {
                visible: wi.over > 1; opacity: 1 - wi.at
                x: parent.width - 14; y: 6; width: 14; height: wi.height
                gradient: Gradient { orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Qt.rgba(wi.edge.r, wi.edge.g, wi.edge.b, 0) }
                    GradientStop { position: 1; color: wi.edge } }
            }
        }
    }

    // ---------------------------------------------------------------- drawing
    component TextRow: Item {           // icon | title over details; drawn twice (light / dark)
        id: tr
        property color iconCol
        property color bgCol                 // what's behind the text (for the strike's gap)
        property color titleCol
        property color detailCol
        property alias seg0: p0
        property alias seg1: p2
        property alias seg2: p4
        property alias dot0: p1
        property alias dot1: p3
        property alias titleW: titleRow.implicitWidth
        property alias detailW: detailsRow.implicitWidth
        function forceLayout() { detailsRow.forceLayout() }
        width: bp.barW; height: 56
        opacity: bp.textDimmed ? 0 : 1
        Behavior on opacity { NumberAnimation { duration: 180 * bp.ds; easing.type: Easing.InOutCubic } }
        Text {
            id: ic
            x: 16
            anchors.verticalCenter: parent.verticalCenter
            visible: !bp.icon.startsWith("bat:")
            text: bp.icon
            font.family: bp.menu ? bp.menu.iconFont : ""
            font.pixelSize: 18
            color: tr.iconCol
        }
        // "bat:<mode>:<level>": the shared battery drawing (BatteryGlyph) instead of a font icon
        BatteryGlyph {
            readonly property var spec: bp.icon.startsWith("bat:") ? bp.icon.split(":") : null
            visible: spec !== null
            x: 15; anchors.verticalCenter: parent.verticalCenter
            width: 20
            mode: spec ? spec[1] : "normal"
            level: spec ? Number(spec[2]) : 0
            color: tr.iconCol
            gapColor: tr.bgCol
            strokePx: 1.5
        }
        Column {
            x: bp.textX
            y: Math.ceil((parent.height - height) / 2)      // the same pixel as a tile's text
            opacity: bp.pulsing ? bp.pulseOp : 1
            Window {
                over: bp.tOver; at: bp.tAt; edge: tr.bgCol
                Row {
                    id: titleRow
                    scale: bp.tShrink; transformOrigin: Item.Left
                    opacity: bp.tOp
                    transform: Translate { y: bp.tY }
                    Text {
                        text: bp.say(bp.tCur)
                        font.family: bp.menu ? bp.menu.textFont : ""
                        font.pixelSize: 14; font.weight: Font.DemiBold
                        color: tr.titleCol
                    }
                    // the detail: widens from nothing, sliding in from the right and fading up
                    Item {
                        id: tailBox
                        visible: bp.tail !== "" && bp.tailE > 0.01 && !bp.compact
                        readonly property real fullW: tailRow.implicitWidth
                        width: fullW * bp.tailE; height: tailRow.implicitHeight
                        clip: bp.tailE < 0.999                  // only while sliding: the sheen may spill past the word
                        Row {
                            id: tailRow
                            x: 10 * (1 - bp.tailE)
                            opacity: bp.tailE
                            Text {
                                text: "  \u00B7  " + bp.say(bp.shimmerTail !== "" && bp.tail.endsWith(bp.shimmerTail)
                                                       ? bp.tail.slice(0, bp.tail.length - bp.shimmerTail.length).replace(/[\s\u00B7]+$/, "") : bp.tail)
                                      + (bp.shimmerTail !== "" && bp.tail.endsWith(bp.shimmerTail) && bp.tail !== bp.shimmerTail ? "  \u00B7  " : "")
                                font.family: bp.menu ? bp.menu.textFont : ""
                                font.pixelSize: 14; font.weight: Font.DemiBold
                                color: tr.titleCol
                            }
                            // the rating word, with the glint (a bell-shaped band of a blue copy moving across the
                            // letters) or, for slow charging, a breathing red glow
                            Item {
                                visible: bp.shimmerTail !== "" && bp.tail.endsWith(bp.shimmerTail)
                                width: tailText.implicitWidth; height: tailText.implicitHeight
                                Text {
                                    id: tailText
                                    text: bp.say(bp.shimmerTail)
                                    font.family: bp.menu ? bp.menu.textFont : ""
                                    font.pixelSize: 14; font.weight: Font.DemiBold
                                    color: bp.warnCol(tr.titleCol, bp.warnOp)
                                }
                                // the glint: light passing over the letters only (never the background around them):
                                // a white copy of the word shown through 20 thin slices whose strength follows a bell
                                // curve, so it reads as one soft band moving along the word
                                Repeater {
                                    model: 20
                                    Item {
                                        required property int index
                                        readonly property real u: Math.max(0, Math.min(1, (bp.glint + 0.4) / 1.8))
                                        readonly property real cx: -20 + (tailText.implicitWidth + 40) * u
                                        x: cx - 20 + index * 2; width: 2; height: tailText.implicitHeight
                                        clip: true
                                        visible: bp.glintOp > 0
                                        opacity: bp.glintOp * 0.38 * Math.exp(-Math.pow((index - 9.5) / 5, 2))
                                        Text {
                                            x: -parent.x
                                            text: bp.say(bp.shimmerTail)
                                            font: tailText.font
                                            color: "white"
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            Window {
                over: bp.dOver; at: bp.dAt; edge: tr.bgCol
                Row {
                    id: detailsRow
                    scale: bp.dShrink; transformOrigin: Item.Left
                    opacity: bp.pulseSub && !bp.pulsing ? bp.pulseOp : 1
                    Item {
                        id: p0
                        visible: bp.dCur[0] !== ""
                        width: Math.max(t0.implicitWidth, bp.hover === 0 ? bp.minW[0] : 0); height: t0.implicitHeight
                        Text { id: t0; text: bp.say(bp.dCur[0]); opacity: bp.s0op; x: bp.s0dx; y: bp.s0y
                               font.family: bp.menu ? bp.menu.textFont : ""; font.pixelSize: 12; font.weight: bp.plainSub ? Font.Normal : Font.DemiBold; color: tr.detailCol }
                    }
                    Item {
                        id: p1
                        visible: bp.dCur[1] !== ""
                        width: dt0.implicitWidth + 14; height: dt0.implicitHeight
                        Text { id: dt0; x: 7 + bp.d0dx; text: "\u00B7"; opacity: bp.d0op
                               font.family: bp.menu ? bp.menu.textFont : ""; font.pixelSize: 12; font.weight: bp.plainSub ? Font.Normal : Font.Medium; color: tr.detailCol }
                    }
                    Item {
                        id: p2
                        opacity: bp.pulseSecond && !bp.pulsing && !bp.pulseSub ? bp.pulseOp : 1
                        visible: bp.dCur[1] !== ""
                        width: Math.max(t1.implicitWidth, bp.hover === 1 ? bp.minW[1] : 0); height: t1.implicitHeight
                        Text { id: t1; text: bp.say(bp.dCur[1]); opacity: bp.s1op; x: bp.s1dx; y: bp.s1y
                               font.family: bp.menu ? bp.menu.textFont : ""; font.pixelSize: 12; font.weight: bp.plainSub ? Font.Normal : Font.Medium; color: bp.warnCol(tr.detailCol, bp.drainOp) }
                    }
                    Item {
                        id: p3
                        visible: bp.dCur[2] !== ""
                        width: dt1.implicitWidth + 14; height: dt1.implicitHeight
                        Text { id: dt1; x: 7 + bp.d1dx; text: "\u00B7"; opacity: bp.d1op
                               font.family: bp.menu ? bp.menu.textFont : ""; font.pixelSize: 12; font.weight: bp.plainSub ? Font.Normal : Font.Medium; color: tr.detailCol }
                    }
                    Item {
                        id: p4
                        visible: bp.dCur[2] !== ""
                        width: Math.max(t2.implicitWidth, bp.hover === 2 ? bp.minW[2] : 0); height: t2.implicitHeight
                        Text { id: t2; text: bp.say(bp.dCur[2]); opacity: bp.s2op; x: bp.s2dx; y: bp.s2y
                               font.family: bp.menu ? bp.menu.textFont : ""; font.pixelSize: 12; font.weight: bp.plainSub ? Font.Normal : Font.Medium; color: tr.detailCol }
                    }
                }
            }
        }
    }

    Item {
        id: layers
        anchors.fill: parent

        // the fill, revealed from the left
        Item {
            id: fillClip
            width: bp.fillVis; height: 56
            clip: true
            Rectangle {                        // the caps round its ends (the right one only near 100 %)
                width: bp.barW; height: 56
                radius: bp.plain ? 28 : 0
                color: bp.fillColor
                Behavior on color { ColorAnimation { duration: 350 * bp.ds; easing.type: Easing.InOutCubic } }
            }
            // the plug-in glint: a soft band of light across the filled part only (clipped by the fill),
            // travelling the fill's length
            Rectangle {
                visible: bp.pillGlint > -1
                width: 150; height: 56
                x: bp.fillVis * bp.pillGlint - 75
                opacity: Math.sin(Math.PI * Math.max(0, Math.min(1, (bp.pillGlint + 0.25) / 1.5)))
                gradient: Gradient { orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: Qt.rgba(1, 1, 1, 0) }
                    GradientStop { position: 0.5; color: Qt.rgba(1, 1, 1, 0.38) }
                    GradientStop { position: 1.0; color: Qt.rgba(1, 1, 1, 0) } }
            }
            // crosshatch past the limit, riding inside the fill
            Item {
                x: bp.overL
                width: Math.max(0, bp.overR - bp.overL); height: 56
                clip: true
                opacity: bp.decoOp
                visible: width > 0.5 && opacity > 0
                Canvas {
                    id: hatch
                    x: -parent.x
                    width: bp.barW; height: 56
                    onPaint: {
                        const g = getContext("2d")
                        g.reset()
                        g.strokeStyle = Qt.rgba(0xb5 / 255 * 0.55, 0xdc / 255 * 0.55, 0x5a / 255 * 0.55, 0.85)
                        g.lineWidth = 6 * 0.3 / Math.SQRT2 * 2
                        const P = 6 * Math.SQRT2
                        for (let s = -56; s < width + 56; s += P) {
                            g.beginPath(); g.moveTo(s, 0); g.lineTo(s + 56, 56); g.stroke()
                            g.beginPath(); g.moveTo(s, 56); g.lineTo(s + 56, 0); g.stroke()
                        }
                    }
                    Component.onCompleted: requestPaint()
                }
            }
            // dark copy of the text, trimmed by the fill's edge
            TextRow {
                visible: fillClip.width > 0.5
                iconCol: bp.lavender ? bp.menu.cTextOn : bp.menu.cInk
                bgCol: bp.fillColor
                titleCol: iconCol
                detailCol: Qt.rgba(iconCol.r, iconCol.g, iconCol.b, 0.9)
            }
        }
        // chevrons from the charge to the limit
        Item {
            x: bp.chevL
            // the opening front reveals them, with the fill
            width: Math.max(0, (bp.sweeping ? Math.min(bp.front, bp.chevR) : bp.chevR) - bp.chevL); height: 56
            clip: true
            opacity: bp.chevOp * bp.decoOp
            visible: opacity > 0 && width > 0.5
            Canvas {
                x: -parent.x + bp.chevShift - 32
                width: bp.barW + 64; height: 56
                onPaint: {
                    const g = getContext("2d")
                    g.reset()
                    g.fillStyle = Qt.rgba(bp.chevColor.r, bp.chevColor.g, bp.chevColor.b, 0.2)
                    for (let x = 0; x < width; x += 16) {
                        g.beginPath()
                        g.moveTo(x, 0); g.lineTo(x + 8, 0); g.lineTo(x + 22, 28); g.lineTo(x + 8, 56); g.lineTo(x, 56); g.lineTo(x + 14, 28)
                        g.closePath(); g.fill()
                    }
                }
                Component.onCompleted: requestPaint()
            }
        }
        // light text, starting at the fill's edge
        Item {
            x: bp.fillVis
            width: Math.max(0, bp.barW - bp.fillVis); height: 56
            clip: true
            TextRow {
                id: lightRow
                x: -parent.x
                // past the fill the text takes the fill's own colour (lime letters on the track, dark letters
                // on lime inside): the same word, inverted, rather than switching to white
                iconCol: bp.fillColor
                bgCol: bp.color
                titleCol: iconCol
                detailCol: Qt.rgba(bp.fillColor.r, bp.fillColor.g, bp.fillColor.b, 0.8)
            }
        }
    }

    // Corner caps in the card's colour: everything inside (hatch, chevrons) takes the pill's rounded ends
    // without a layer. Each covers the part of a 28 x 56 end box outside the half circle.
    Shape {
        anchors.fill: parent
        visible: !bp.plain
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            fillColor: bp.menu ? bp.menu.cCard : "#1c1b1f"; strokeColor: "transparent"
            startX: 28; startY: 0
            PathLine { x: 0; y: 0 }
            PathLine { x: 0; y: 56 }
            PathLine { x: 28; y: 56 }
            PathArc { x: 28; y: 0; radiusX: 28; radiusY: 28; direction: PathArc.Clockwise }
        }
        ShapePath {
            fillColor: bp.menu ? bp.menu.cCard : "#1c1b1f"; strokeColor: "transparent"
            startX: bp.width - 28; startY: 0
            PathLine { x: bp.width; y: 0 }
            PathLine { x: bp.width; y: 56 }
            PathLine { x: bp.width - 28; y: 56 }
            PathArc { x: bp.width - 28; y: 0; radiusX: 28; radiusY: 28; direction: PathArc.Counterclockwise }
        }
    }

    // ---------------------------------------------------------------- pointer
    function overPiece(i, px, py) {
        const it = [lightRow.seg0, lightRow.seg1, lightRow.seg2][i]
        if (!it.visible) return false
        const p = it.mapToItem(bp, 0, 0)
        return px >= p.x - 3 && px <= p.x + it.width + 3 && py >= p.y - 4 && py <= p.y + it.height + 4
    }
    function hoverAt(px, py) {
        let idx = -1
        if (px !== null)
            for (let i = 0; i < 3 && idx < 0; i++) if (hoverable[i] && overPiece(i, px, py)) idx = i
        if (idx === hover) return
        if (idx >= 0) { const m = minW.slice(); m[idx] = [lightRow.seg0, lightRow.seg1, lightRow.seg2][idx].width; minW = m }
        hover = idx
    }
    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onPositionChanged: mouse => { bp.hoverAt(mouse.x, mouse.y); if (pressed) bp.moved(mouse.x) }
        onExited: bp.hoverAt(null, null)
        onPressed: mouse => bp.pressed(mouse.x, mouse.y, bp.overPiece(1, mouse.x, mouse.y))
        onReleased: mouse => bp.released(mouse.x, mouse.y, bp.overPiece(1, mouse.x, mouse.y))
    }
}

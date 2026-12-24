import QtQuick
import QtQuick.Shapes

// The second page (port of setup/Tour.cs and the menu parts in setup/Menu.cs): the widget and its menu, played through.
// Five scenes, going down the menu: GPU mode, power profile, the tiles, the battery, then the whole menu opened from the
// widget. The parts can be clicked; the demo then waits, and goes on 6 s later. Same sizes, timings and easings as Windows.
Item {
    id: tour
    property var win                          // Main.qml: tr, palette, pad, the shared orbit
    property var orbit
    readonly property real cw: win ? win.cardW : 360
    readonly property real pad: win ? win.pad : 28
    readonly property real inner: cw - 2 * pad
    function tr(k) { return win ? win.tr(k) : k }
    function fmt(s, a, b) { return s.replace("{0}", a === undefined ? "" : a).replace("{1}", b === undefined ? "" : b) }
    function pct(n) { const c = win ? win.langCode : "en"; return c === "tr" ? "%" + n.replace(".", ",") : c === "en" ? n + " %" : (c === "ja" || c.indexOf("zh") === 0) ? n + "%" : n.replace(".", ",") + " %" }
    function modeName(m) { return tr("mode" + m) }
    function profileName(p) { return tr("profile" + p) }
    readonly property var modeC: ["#f2f4f7", "#f5d361", "#c9b3ff"]
    readonly property var profC: ["#b5dc5a", "#5fdcec", "#ff5c60"]
    readonly property color cInk: "#1b1b1f"
    readonly property color cAmber: "#d18a2c"

    // ---- where the widget is: large above the parts, its own size where the menu opens over it
    readonly property real kNear: 2.25
    readonly property real farK: 0.87
    readonly property bool whole: scene === 4
    readonly property real spotK: whole ? farK : kNear
    readonly property real spotX: whole ? (cw - 135 * farK) / 2 : pad - 1
    readonly property real spotY: whole ? 480 : 168
    signal moved()                            // the orbit follows (Main.placeOrbit)
    // where the widget is now, as it glides between the two
    readonly property real nowX: widget.x
    readonly property real nowY: widget.y
    readonly property real nowK: widget.scale

    // ---- state of the demo laptop
    property int scene: -1
    property int take: 0
    property int visit: 0
    property int running: 0
    property int target: -1
    property bool pending: false
    property int power0: 1
    property int wanted: -1
    property bool gpuBusy: false
    property bool profBusy: false
    property bool menuOpen: false
    property int limit: 100
    property int inForce: 100
    property bool slider: false
    property bool applying: false
    property string says: "c.eco"
    readonly property var lasts: [9200, 8000, 7600, 9800, 9600]
    readonly property real charge: 92
    readonly property int gpuShown: pending ? 2 : target >= 0 ? target : running

    // ---------------------------------------------------------------- the headline and the caption
    Moving { x: pad; y: 56; width: inner; height: 26
        FitText { id: lead; width: inner; size: 19; color: win ? win.cSub : "#cac4d0"; text: tour.scene >= 0 ? tour.tr("s" + tour.headN) : "" } }
    Moving { x: pad; y: 78; width: inner; height: 60
        FitText { id: head; width: inner; size: 45; weightValue: Font.Medium; color: "white"; text: tour.scene >= 0 ? tour.tr("s" + tour.headN + ".b") : "" } }
    property int headN: 0
    property real headOp: 1
    property real headY: 0
    // the words change as the widget's do: out upwards, in from below
    SequentialAnimation {
        id: headSwap
        property int to: 0
        ParallelAnimation {
            NumberAnimation { target: tour; property: "headOp"; to: 0; duration: 220; easing.type: Easing.InOutCubic }
            NumberAnimation { target: tour; property: "headY"; to: -10; duration: 220; easing.type: Easing.InOutCubic }
        }
        ScriptAction { script: { tour.headN = headSwap.to; tour.headY = 10 } }
        ParallelAnimation {
            NumberAnimation { target: tour; property: "headOp"; to: 1; duration: 260; easing.type: Easing.InOutCubic }
            NumberAnimation { target: tour; property: "headY"; to: 0; duration: 260; easing.type: Easing.InOutCubic }
        }
    }
    Binding { target: lead; property: "opacity"; value: tour.headOp }
    Binding { target: head; property: "opacity"; value: tour.headOp }
    Binding { target: lead; property: "y"; value: tour.headY * 0.6 }
    Binding { target: head; property: "y"; value: tour.headY }

    Moving { x: pad; y: 448; width: inner; height: 38
        Text { id: caption; width: inner; height: 38; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignRight; font.family: "Google Sans Flex"; font.pixelSize: 13
               color: win ? win.cSub : "#cac4d0"; text: tour.says ? tour.tr(tour.says) : "" } }
    function captionTo(key) {
        if (says === key) return
        capSwap.to = key; capSwap.restart()
    }
    SequentialAnimation {
        id: capSwap
        property string to: ""
        NumberAnimation { target: caption; property: "opacity"; to: 0; duration: 150; easing.type: Easing.InOutCubic }
        ScriptAction { script: tour.says = capSwap.to }
        NumberAnimation { target: caption; property: "opacity"; to: 1; duration: 170; easing.type: Easing.InOutCubic }
    }

    // how far it is, and the way to any scene
    Moving { x: cw - pad - 4 - 5 * 38 + 4; y: 22; width: 5 * 38; height: 24
        Repeater {
            model: 5
            Item {
                required property int index
                x: index * 38; width: 38; height: 24
                Rectangle { y: 10; width: 34; height: 4; radius: 2; color: win ? win.cTrack : "#49454f" }
                Rectangle { y: 10; height: 4; radius: 2; color: win ? win.cOn : "#d0bcff"
                            width: index < tour.scene ? 34 : index === tour.scene ? 34 * tour.storyT : 0
                            Behavior on width { enabled: index !== tour.scene; NumberAnimation { duration: 200; easing.type: Easing.InOutCubic } } }
                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: tour.play(index) }
            }
        }
    }
    property real storyT: 0
    NumberAnimation { id: story; target: tour; property: "storyT"; from: 0; to: 1; onFinished: if (tour.visible) tour.play((tour.scene + 1) % 5) }

    // ---------------------------------------------------------------- the menu
    readonly property var rows: [12, 84, 156, 220, 284, 348, 412]
    readonly property var shownRows: [[0], [1], [4, 5], [2, 3], [0, 1, 2, 3, 4, 5, 6]]
    Item {
        id: card
        width: 344; height: 480
        transformOrigin: Item.TopLeft
        property real k: 0.95
        property real rise: 0
        property real openK: 1
        scale: k
        Behavior on x { enabled: card.glide; NumberAnimation { duration: 620; easing.type: Easing.InOutCubic } }
        Behavior on y { enabled: card.glide; NumberAnimation { duration: 620; easing.type: Easing.InOutCubic } }
        property bool glide: false
        Item {
            anchors.fill: parent
            transform: [Scale { origin.x: 172; origin.y: 480; xScale: card.openK; yScale: card.openK }, Translate { y: card.rise }]
            Rectangle { id: plate; width: 344; height: 480; radius: 28; color: "#1c1b1f"; border.color: Qt.rgba(1, 1, 1, 0.19); opacity: 0 }
            Row0 { id: gpuRow; row: 0; x: 12
                BigPill { id: gpu
                    color: tour.modeC[tour.gpuShown]; title: tour.modeName(tour.gpuShown); idx: tour.gpuShown
                    sub: tour.tr(tour.target >= 0 ? "w.switching" : tour.pending ? "restart" : "gpu")
                    pulsing: tour.target >= 0
                    canPrev: tour.target < 0 && tour.gpuShown > 0; canNext: tour.target < 0 && tour.gpuShown < 2
                    onStep: d => { tour.touched(); tour.askGpu(tour.gpuShown + d) } } }
            Row0 { row: 1; x: 12
                BigPill { id: prof
                    readonly property int s: tour.wanted >= 0 ? tour.wanted : tour.power0
                    color: tour.profC[s]; title: tour.profileName(s); idx: s
                    sub: tour.tr(tour.wanted >= 0 ? "w.switching" : "profile")
                    canPrev: tour.wanted < 0 && s > 0; canNext: tour.wanted < 0 && s < 2
                    onStep: d => { tour.touched(); tour.askProfile(s + d) } } }
            Row0 { row: 2; x: 12
                BarPill { id: health; w: 320; icon: tour.slider || tour.applying ? "" : "favorite"
                    fillColor: tour.slider || tour.applying ? (win ? win.cOn : "#d0bcff") : tour.profC[2]; lavender: tour.slider || tour.applying
                    fillPct: tour.slider || tour.applying ? tour.limit : 96.8
                    pulsing: tour.applying
                    title: tour.tr(tour.slider || tour.applying ? "m.limit" : "m.health")
                    details: tour.slider || tour.applying
                             ? [tour.pct(String(tour.limit)), tour.applying ? tour.tr("w.applying") : tour.limit < 100 ? tour.tr("w.release") : tour.fmt(tour.tr("w.drag"), 80, 100)]
                             : [tour.pct("96.8"), tour.fmt(tour.tr("w.limit"), tour.pct(String(tour.inForce))), tour.tr("m.good")] } }
            Row0 { row: 3; x: 12
                BarPill { id: power; w: 320; icon: "power"; fillColor: tour.profC[0]; fillPct: tour.charge
                    hatchFrom: tour.inForce <= tour.charge ? tour.inForce : 100
                    chevrons: tour.inForce > tour.charge
                    title: tour.tr("w.ac") + "  \u00B7  " + tour.tr("w.best")
                    details: [tour.pct("92"), tour.inForce <= tour.charge ? "~14 W" : "+38 W",
                              tour.inForce <= tour.charge ? tour.tr("w.holding") : tour.fmt(tour.tr("w.min"), 12)] } }
            Row0 { row: 4; x: 12
                SmallTile { id: kb; label: tour.tr("t.kb"); icon: "keyboard"; onClicked: { tour.touched(); on = !on } } }
            Row0 { row: 4; x: 12 + 164
                SmallTile { id: flash; label: tour.tr("t.flash"); icon: "light_mode"; onClicked: { tour.touched(); on = !on } } }
            Row0 { row: 5; x: 12
                SmallTile { id: opt; label: tour.tr("t.opt"); icon: "bolt"; subOn: tour.tr("w.eco"); onClicked: { tour.touched(); tour.askOptimized() } } }
            Row0 { row: 5; x: 12 + 164
                SmallTile { id: fn; label: tour.tr("t.fn"); icon: on ? "lock" : "lock_open"
                    subBusy: tour.tr(on ? "w.toff" : "w.ton"); onClicked: { tour.touched(); tour.askFn() } } }
            Row0 { row: 6; x: 12
                BarPill { id: updates; w: 156; icon: "system_update_alt"; fillColor: tour.profC[1]; fillPct: 0
                    title: tour.tr("w.uptodate"); details: [tour.fmt(tour.tr("w.checked"), "9:41")] } }
            Row0 { row: 6; x: 12 + 164
                SmallTile { label: "G-Helper"; icon: "open_in_new"; subOff: tour.tr("w.open") } }
        }
    }
    // a row of the menu: comes in from 10 px below, 45 ms after the one below it
    component Row0: Item {
        id: r
        property int row: 0
        y: tour.rows[row] + ry
        property real ry: 10
        opacity: 0
        enabled: opacity > 0.5
        width: childrenRect.width; height: childrenRect.height
        function show(delay) {
            hideA.stop(); r.ry = 10; r.opacity = 0
            showA.delay = delay; showA.restart()
        }
        function hide(ms) { showA.stop(); hideA.ms = ms; hideA.restart() }
        SequentialAnimation {
            id: showA
            property int delay: 0
            PauseAnimation { duration: showA.delay }
            ParallelAnimation {
                NumberAnimation { target: r; property: "opacity"; to: 1; duration: 220; easing.type: Easing.InOutCubic }
                NumberAnimation { target: r; property: "ry"; to: 0; duration: 260; easing.type: Easing.InOutCubic }
            }
        }
        NumberAnimation { id: hideA; property int ms: 150; target: r; property: "opacity"; to: 0; duration: hideA.ms; easing.type: Easing.InOutCubic }
    }
    function rowItems() {
        const v = []
        const walk = it => { for (let i = 0; i < it.children.length; i++) { const c = it.children[i]; if (c.row !== undefined && c.show) v.push(c); } }
        walk(card.children[0])
        return v
    }
    function rowsIn(list, wait) {
        for (let k = 0; k < list.length; k++) {
            const delay = wait + 40 + 45 * (list.length - 1 - k)
            for (const it of rowItems()) if (it.row === list[k]) it.show(delay)
            if (list[k] === 2) health.sweep(delay)
            if (list[k] === 3) power.sweep(delay)
        }
    }
    function rowsOut(list, ms) { for (const it of rowItems()) if (list.indexOf(it.row) >= 0) it.hide(ms === undefined ? 150 : ms) }

    // ---------------------------------------------------------------- the widget
    Item {
        id: widget
        x: tour.spotX; y: tour.spotY
        width: 135; height: 38
        transformOrigin: Item.TopLeft
        scale: tour.spotK
        Behavior on x { enabled: widget.glide; NumberAnimation { duration: 760; easing.type: Easing.InOutCubic } }
        Behavior on y { enabled: widget.glide; NumberAnimation { duration: 760; easing.type: Easing.InOutCubic } }
        Behavior on scale { enabled: widget.glide; NumberAnimation { duration: 760; easing.type: Easing.InOutCubic } }
        property bool glide: false
        onXChanged: tour.moved()
        onYChanged: tour.moved()
        onScaleChanged: tour.moved()
        Item {
            x: 38; width: 78; height: 38; clip: true
            Text {
                id: label
                width: 78; horizontalAlignment: Text.AlignHCenter
                fontSizeMode: Text.HorizontalFit; minimumPixelSize: 10
                y: (38 - height) / 2 + 0.5 + label.dy
                property real dy: 0
                font.family: "Google Sans Flex"; font.pixelSize: 19; font.weight: Font.Medium; font.letterSpacing: 0.2
                color: tour.modeC[0]
            }
        }
        MouseArea {
            anchors.fill: parent; visible: tour.whole; cursorShape: Qt.PointingHandCursor
            onClicked: { tour.touched(); if (tour.menuOpen) tour.closeMenu(); else tour.openMenu() }
        }
    }
    // the steps of the widget's RunFull: opacity and height, one after the other
    property var steps: []
    property bool waiting: false
    property bool stepping: false
    ParallelAnimation {
        id: stepA
        property var s: null
        NumberAnimation { id: stepOp; target: label; property: "opacity" }
        NumberAnimation { id: stepY; target: label; property: "dy" }
        onFinished: tour.nextStep()
    }
    function nextStep() {
        stepping = true
        while (steps.length) {
            const s = steps.shift()
            if (s.act) { s.act(); continue }
            stepOp.to = s.op; stepOp.duration = s.ms; stepOp.easing.type = s.ease
            stepY.to = s.y === undefined ? label.dy : s.y; stepY.duration = s.ms; stepY.easing.type = s.ease
            stepA.restart()
            return
        }
        stepping = false
    }
    function setLabel(s, c) { label.text = s; label.color = c }
    function lOut() { steps.push({ ms: 220, ease: Easing.InOutCubic, op: 0, y: -8 }) }
    function lIn(s, c, ms) { steps.push({ act: () => { setLabel(s, c); label.dy = 8 } }); steps.push({ ms: ms, ease: Easing.InOutCubic, op: 1, y: 0 }) }
    function lPulse() { steps.push({ ms: 280, ease: Easing.InOutSine, op: 0.4 }); steps.push({ ms: 280, ease: Easing.InOutSine, op: 1 }) }
    function full(mid, c, pulses, end, endC, landed) {
        stepA.stop(); steps = []; waiting = false
        lOut(); lIn(mid, c, 240)
        for (let i = 0; i < pulses; i++) lPulse()
        lOut(); steps.push({ act: () => { if (landed) landed(); setLabel(end(), endC); label.dy = 8 } }); steps.push({ ms: 260, ease: Easing.InOutCubic, op: 1, y: 0 })
        nextStep()
    }
    function wait(mid) {
        stepA.stop(); steps = []; waiting = true
        lOut(); lIn(mid, cAmber, 240)
        const more = () => { if (!tour.waiting) return; lPulse(); steps.push({ act: more }) }
        steps.push({ act: more })
        nextStep()
    }
    function land(s, c) {
        waiting = false
        lPulse(); lOut(); steps.push({ act: () => { setLabel(s, c); label.dy = 8 } }); steps.push({ ms: 260, ease: Easing.InOutCubic, op: 1, y: 0 })
        if (!stepping) nextStep()
    }
    function turnTo(s, c) {
        if (label.text === s && !stepping) { setLabel(s, c); return }
        stepA.stop(); steps = []; waiting = false; lOut(); lIn(s, c, 260); nextStep()
    }
    function jump(s, c) { stepA.stop(); steps = []; waiting = stepping = false; label.opacity = 1; label.dy = 0; setLabel(s, c) }

    // ---------------------------------------------------------------- the pointer
    Item {
        id: pointer
        width: 12; height: 20; opacity: 0; z: 10
        Shape {
            preferredRendererType: Shape.CurveRenderer
            ShapePath { fillColor: "white"; strokeColor: "black"; strokeWidth: 1; joinStyle: ShapePath.RoundJoin
                PathSvg { path: "M0,0 L0,16.6 L3.9,12.9 L6.6,19.2 L9.2,18.1 L6.5,11.9 L11.8,11.9 Z" } }
        }
        Behavior on opacity { NumberAnimation { duration: 200; easing.type: Easing.InOutCubic } }
        ParallelAnimation {
            id: pointerGo
            NumberAnimation { id: pgx; target: pointer; property: "x"; easing.type: Easing.InOutCubic }
            NumberAnimation { id: pgy; target: pointer; property: "y"; easing.type: Easing.InOutCubic }
        }
        function to(p, ms) {
            if (opacity < 0.05) { x = p.x + 34; y = p.y + 60 }
            pgx.to = p.x; pgy.to = p.y; pgx.duration = pgy.duration = ms === undefined ? 700 : ms
            pointerGo.restart(); opacity = 1
        }
        function hide() { opacity = 0 }
    }

    // ---------------------------------------------------------------- timing: a script from before a click is void
    function later(ms, f) {
        const mine = visit
        const t = Qt.createQmlObject('import QtQuick; Timer { }', tour)
        t.interval = ms; t.triggered.connect(() => { t.destroy(); if (mine === tour.visit && tour.visible) f() }); t.start()
    }
    function at(ms, f) {
        const mine = take
        const t = Qt.createQmlObject('import QtQuick; Timer { }', tour)
        t.interval = ms; t.triggered.connect(() => { t.destroy(); if (mine === tour.take && tour.visible) f() }); t.start()
    }
    // moves the pointer onto something, clicks it a moment later, and lets it know as a mouse would
    function click(ms, item, px, py, over, f) {
        at(ms, () => pointer.to(item.mapToItem(tour, px, py)))
        at(ms + 640, () => { if (over) over(true) })
        at(ms + 900, f)
        at(ms + 1500, () => { if (over) over(false) })
    }
    function touched() {
        if (!visible) return
        take++; pointer.hide(); story.stop()
        const n = scene
        at(6000, () => play((n + 1) % 5))
    }

    // ---------------------------------------------------------------- what a click does (shortened from a laptop's times)
    function askGpu(to) {
        if (gpuBusy || to < 0 || to > 2) return
        if (to === 2) {          // the MUX: at the next start
            pending = true
            full(modeName(2), modeC[2], 2, () => modeName(running), modeC[running])
            captionTo("c.ultimate")
            return
        }
        if (pending) {
            pending = false
            full(tr("cancelled"), cAmber, 1, () => modeName(running), modeC[running])
            captionTo(running === 0 ? "c.eco" : "c.hybrid")
            return
        }
        gpuBusy = true; target = to
        wait(tr("switching")); if (orbit) orbit.turn()
        captionTo(to === 0 ? "c.eco" : "c.hybrid")
        later(2300, () => {
            running = to; target = -1; gpuBusy = false
            if (orbit) orbit.mode(to, 0)
            land(modeName(to), modeC[to])
        })
    }
    function askProfile(to) {
        if (profBusy || to < 0 || to > 2) return
        profBusy = true; wanted = to
        if (orbit) orbit.busy(true)
        later(1500, () => { power0 = to; wanted = -1; profBusy = false; if (orbit) { orbit.busy(false); orbit.profile(to) } })
    }
    function askFn() {
        fn.busy = true
        later(1800, () => {
            fn.busy = false; fn.on = !fn.on
            if (fn.on) full("Fn Lk", modeC[0], 1, () => modeName(running), modeC[running])
        })
    }
    function askOptimized() {
        opt.on = !opt.on
        full(tr(opt.on ? "t.opt" : "w.manual"), modeC[running], 1, () => modeName(running), modeC[running])
    }
    function setLimit(v) {
        slider = false; applying = true
        wait(tr("switching"))
        later(2000, () => {
            applying = false; inForce = v
            full(pct(String(v)), profC[0], 2, () => modeName(running), modeC[running])
        })
    }

    // ---------------------------------------------------------------- opening and closing
    NumberAnimation { id: menuFade; target: card; property: "opacity"; easing.type: Easing.InOutCubic }
    ParallelAnimation {
        id: menuAt
        NumberAnimation { id: maRise; target: card; property: "rise"; easing.type: Easing.InOutCubic }
        NumberAnimation { id: maK; target: card; property: "openK"; easing.type: Easing.InOutCubic }
    }
    function openMenu() {
        menuOpen = true
        menuFade.to = 1; menuFade.duration = 180; menuFade.restart()
        card.rise = 18; card.openK = 0.94
        maRise.to = 0; maK.to = 1; maRise.duration = maK.duration = 320; menuAt.restart()
        plate.opacity = 1
        rowsIn(shownRows[4], 0)
    }
    function closeMenu() {
        menuOpen = false
        menuFade.to = 0; menuFade.duration = 150; menuFade.restart()
        maRise.to = 12; maK.to = 0.96; maRise.duration = maK.duration = 160; menuAt.restart()
    }

    // ---------------------------------------------------------------- the demo
    function start() { scene = -1; play(0) }
    function stop() { take++; visit++; pointer.hide(); story.stop(); stepA.stop(); steps = []; waiting = false }
    function play(n) {
        const from = scene
        take++; visit++; scene = n
        pointer.hide()
        story.stop(); storyT = 0; story.duration = lasts[n]; story.start()
        if (from < 0) headN = n
        else { headSwap.to = n; headSwap.restart() }
        begin(n, from)
        look(n, from)
        if (n === 0) gpuScene(); else if (n === 1) powerScene(); else if (n === 2) tileScene(); else if (n === 3) batteryScene(); else menuScene()
    }
    // what was still on its way in the last scene is there now; the first one starts from Eco again
    function begin(n, from) {
        fn.busy = false; gpuBusy = profBusy = slider = applying = false; target = wanted = -1; pending = false
        if (orbit) orbit.busy(false)
        const mode = n === 0 ? 0 : Math.max(1, running)
        if (n === 0) { limit = inForce = 100; fn.on = false; kb.on = true; flash.on = opt.on = false; power0 = 1; if (orbit) orbit.profile(1) }
        if (n === 3) limit = inForce = 100
        running = mode
        if (orbit) orbit.mode(mode, 0)
        if (from < 0) jump(modeName(mode), modeC[mode]); else turnTo(modeName(mode), modeC[mode])
    }
    // goes along the menu to a scene's rows
    function look(n, from) {
        const all = [0, 1, 2, 3, 4, 5, 6]
        const k = whole ? 0.68 : 0.95, top = n < 2 ? 326 : 298
        const x = whole ? (cw - 344 * 0.68) / 2 : pad - 12 * 0.95
        const y = whole ? 144 : top - rows[Math.min.apply(null, shownRows[n])] * 0.95
        widget.glide = from >= 0
        if (from === 4 || whole || from < 0) {
            // between the close-ups and the whole menu it closes first
            const open = menuOpen; menuOpen = false
            rowsOut(all)
            if (open) closeMenu()
            later(from < 0 ? 1 : 165, () => {
                card.glide = false
                card.k = k; card.x = x; card.y = y; plate.opacity = 0; card.rise = 0; card.openK = 1
                card.opacity = whole ? 0 : 1
                if (!whole) rowsIn(shownRows[n], from < 0 ? 260 : 420)
            })
        } else {
            card.opacity = 1
            rowsOut(all.filter(r => shownRows[n].indexOf(r) < 0))
            card.glide = true; card.x = x; card.y = y
            rowsIn(shownRows[n], 240)
        }
    }
    function gpuScene() {
        captionTo("c.eco")
        click(900, gpu.next, 20, 22, on => gpu.over(1, on), () => askGpu(1))
        click(5200, gpu.next, 20, 22, on => gpu.over(1, on), () => askGpu(2))
        at(7000, pointer.hide)
    }
    function powerScene() {
        captionTo("c.profile")
        click(900, prof.next, 20, 22, on => prof.over(1, on), () => askProfile(2))
        click(4300, prof.prev, 20, 22, on => prof.over(0, on), () => askProfile(1))
        at(6100, pointer.hide)
    }
    function tileScene() {
        captionTo("c.settings")
        click(900, fn, 70, 34, on => fn.hover = on, () => { askFn(); captionTo("c.fn") })
        click(5300, flash, 70, 34, on => flash.hover = on, () => { flash.on = !flash.on })
        at(6700, pointer.hide)
    }
    function batteryScene() {
        captionTo("c.health")
        click(1700, health, 130, 38, null, () => { slider = true; limit = 100; captionTo("c.limit") })
        // the handle at 100 % is taken to 80: it goes over at the halfway point, as in the menu
        at(3300, () => pointer.to(health.mapToItem(tour, 300, 34), 500))
        at(3950, () => pointer.to(health.mapToItem(tour, 256, 34), 700))
        at(4300, () => { if (slider) limit = 80 })
        at(5000, () => { if (slider) setLimit(80) })
        at(5500, pointer.hide)
    }
    function menuScene() {
        captionTo("")                         // the menu needs the room
        click(700, widget, 60, 20, null, () => { if (!menuOpen) openMenu() })
        click(3300, prof.next, 20, 22, on => prof.over(1, on), () => askProfile(2))
        click(5400, kb, 70, 34, on => kb.hover = on, () => { kb.on = !kb.on })
        click(7000, widget, 60, 20, null, () => { if (menuOpen) closeMenu() })
        at(8300, pointer.hide)
    }

    // ---------------------------------------------------------------- the menu's parts (Menu.cs)
    // MakePill: a big pill with its two arrows; the words slide out against the arrow, in from its side
    component BigPill: Rectangle {
        id: bp
        property string title: ""
        property string sub: ""
        property int idx: 0
        property bool canPrev: true
        property bool canNext: true
        property bool pulsing: false
        property alias prev: a0
        property alias next: a1
        signal step(int d)
        width: 320; height: 64; radius: 32
        // sideways over the pill (Main.sideways): "stepped", "busy" while it changes, "end" at its last choice
        readonly property bool pointed: hh.hovered
        HoverHandler { id: hh }
        function sideStep(d) {
            if (!canPrev && !canNext) return "busy"
            if (d < 0 ? !canPrev : !canNext) return "end"
            step(d); return "stepped"
        }
        Behavior on color { ColorAnimation { duration: 350; easing.type: Easing.InOutCubic } }
        property string curT: ""
        property string curS: ""
        property int dir: 1
        property int lastIdx: 0
        property real mx: 0
        property real mo: 1
        onTitleChanged: slideIn()
        onSubChanged: slideIn()
        onIdxChanged: { dir = idx > lastIdx ? 1 : -1; lastIdx = idx }
        Component.onCompleted: { curT = title; curS = sub; lastIdx = idx }
        function slideIn() { if (!slideA.running && (title !== curT || sub !== curS)) slideA.restart() }
        SequentialAnimation {
            id: slideA
            ParallelAnimation {
                NumberAnimation { target: bp; property: "mo"; to: 0; duration: 220; easing.type: Easing.InOutCubic }
                NumberAnimation { target: bp; property: "mx"; to: -18 * bp.dir; duration: 220; easing.type: Easing.InOutCubic }
            }
            ScriptAction { script: { bp.curT = bp.title; bp.curS = bp.sub; bp.mx = 18 * bp.dir } }
            ParallelAnimation {
                NumberAnimation { target: bp; property: "mo"; to: 1; duration: 240; easing.type: Easing.InOutCubic }
                NumberAnimation { target: bp; property: "mx"; to: 0; duration: 240; easing.type: Easing.InOutCubic }
            }
            onFinished: bp.slideIn()
        }
        Item {
            x: 56 + bp.mx; width: 208; height: 64; opacity: bp.mo
            FitText { y: 9; width: 208; size: 20; weightValue: Font.DemiBold; color: tour.cInk; horizontalAlignment: Text.AlignHCenter; text: bp.curT
                      opacity: bp.pulsing ? pulseOp.v : 1 }
            FitText { y: 36; width: 208; size: 12; weightValue: Font.Medium; color: Qt.rgba(0.106, 0.106, 0.122, 0.72); horizontalAlignment: Text.AlignHCenter; text: bp.curS }
        }
        Arrow { id: a0; x: 12; y: 12; glyph: "chevron_left"; can: bp.canPrev; onHit: bp.step(-1) }
        Arrow { id: a1; x: 320 - 52; y: 12; glyph: "chevron_right"; can: bp.canNext; onHit: bp.step(1) }
        function over(i, on) { (i === 0 ? a0 : a1).hot = on }
    }
    component Arrow: Rectangle {
        id: ar
        property string glyph: ""
        property bool can: true
        property bool hot: false
        signal hit()
        width: 40; height: 40; radius: 20
        color: Qt.rgba(0, 0, 0, (hot || am.containsMouse) && can ? 0x38 / 255 : 0x1f / 255)
        Behavior on color { ColorAnimation { duration: 140 } }
        opacity: can ? 1 : 0.25
        Text { anchors.centerIn: parent; text: ar.glyph; font.family: "Material Symbols Rounded"; font.pixelSize: 20; color: tour.cInk }
        MouseArea { id: am; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: if (ar.can) ar.hit() }
    }
    // MakeTile / SetTile
    component SmallTile: Rectangle {
        id: st
        property string label: ""
        property string icon: ""
        property bool on: false
        property bool busy: false
        property bool hover: false
        property string subOn: ""
        property string subOff: ""
        property string subBusy: ""
        signal clicked()
        width: 156; height: 56; radius: 28
        color: on ? (tour.win ? tour.win.cOn : "#d0bcff") : (tour.win ? tour.win.cTile : "#2b2930")
        Behavior on color { ColorAnimation { duration: 350; easing.type: Easing.InOutCubic } }
        opacity: hover || stm.containsMouse ? 0.86 : 1
        Behavior on opacity { NumberAnimation { duration: 140 } }
        readonly property color ink: on ? "#381e72" : "#e6e1e5"
        Text { x: 16; y: 19; text: st.icon; font.family: "Material Symbols Rounded"; font.pixelSize: 18; color: st.ink }
        Item {
            x: 46; width: 156 - 58; height: 56
            opacity: st.busy ? pulseOp.v : 1
            FitText { y: 10; width: parent.width; size: 14; weightValue: Font.DemiBold; color: st.ink; text: st.label; horizontalAlignment: Text.AlignLeft }
            FitText { y: 28; width: parent.width; size: 12; horizontalAlignment: Text.AlignLeft; color: st.on ? Qt.rgba(0.22, 0.118, 0.447, 0.8) : "#cac4d0"
                      text: st.busy && st.subBusy ? st.subBusy : st.subOff ? st.subOff : st.on ? (st.subOn || tour.tr("on")) : tour.tr("off") }
        }
        MouseArea { id: stm; anchors.fill: parent; hoverEnabled: true; cursorShape: st.subOff ? Qt.ArrowCursor : Qt.PointingHandCursor
                    onClicked: if (!st.busy && !st.subOff) st.clicked() }
    }
    // MakeBarPill: a tile whose fill is a value; what the fill covers is written in dark, the rest in its colour
    component BarPill: Item {
        id: bar
        property real w: 320
        property string icon: ""
        property color fillColor: "#b5dc5a"
        property bool lavender: false
        property real fillPct: 50
        property real shownPct: fillPct
        property real hatchFrom: 100
        property bool chevrons: false
        property bool pulsing: false
        property string title: ""
        property var details: []
        width: w; height: 56
        Behavior on shownPct { enabled: !sweepA.running; NumberAnimation { duration: 300; easing.type: Easing.InOutCubic } }
        function sweep(delay) { sweepA.delay = delay; shownPct = 0; sweepA.restart() }
        SequentialAnimation {
            id: sweepA
            property int delay: 0
            PauseAnimation { duration: sweepA.delay + 60 }
            NumberAnimation { target: bar; property: "shownPct"; to: bar.fillPct; duration: 480; easing.type: Easing.InOutCubic }
        }
        // the track, and the fill: a whole rounded bar cut at the value, so its left end is round and its right end straight
        Rectangle { anchors.fill: parent; radius: 28; color: tour.win ? tour.win.cTile : "#2b2930" }
        Item { width: bar.w * bar.shownPct / 100; height: 56; clip: true
            Rectangle { width: bar.w; height: 56; radius: 28; color: bar.fillColor
                        Behavior on color { ColorAnimation { duration: 350; easing.type: Easing.InOutCubic } } } }
        // the hatch over the charge past the limit, and the chevrons past the charge while charging: painted only
        // inside the bar's rounded outline
        Canvas {
            id: marks
            anchors.fill: parent
            property real drift: chevT.v
            property real fillTo: bar.shownPct
            onDriftChanged: if (bar.chevrons) requestPaint()
            onFillToChanged: requestPaint()
            Connections { target: bar; function onChevronsChanged() { marks.requestPaint() } function onHatchFromChanged() { marks.requestPaint() } function onFillColorChanged() { marks.requestPaint() } }
            onPaint: {
                const g = getContext("2d"), w = width, h = 56, r = 28
                g.reset()
                g.beginPath(); g.roundedRect(0, 0, w, h, r, r); g.clip()
                const at = w * bar.shownPct / 100
                if (bar.hatchFrom < bar.shownPct) {
                    const a = w * bar.hatchFrom / 100
                    g.save(); g.beginPath(); g.rect(a, 0, at - a, h); g.clip()
                    g.strokeStyle = Qt.rgba(0.39, 0.48, 0.2, 0.85); g.lineWidth = 1.8
                    for (let x = a - h; x < at + h; x += 6) { g.beginPath(); g.moveTo(x, h); g.lineTo(x + h, 0); g.stroke() }
                    g.restore()
                }
                if (bar.chevrons && at < w) {
                    g.save(); g.beginPath(); g.rect(at, 0, w - at, h); g.clip()
                    const c = bar.fillColor
                    g.fillStyle = Qt.rgba(c.r, c.g, c.b, 0.2)
                    for (let x = -32 + drift * 16; x < w + 16; x += 16) {
                        g.beginPath(); g.moveTo(x, 0); g.lineTo(x + 8, 0); g.lineTo(x + 22, 28); g.lineTo(x + 8, 56); g.lineTo(x, 56); g.lineTo(x + 14, 28); g.closePath(); g.fill()
                    }
                    g.restore()
                }
            }
        }
        // the words twice: in the fill's own colour outside it, in dark over it
        Repeater {
            model: 2
            Item {
                required property int index
                readonly property bool dark: index === 1
                x: dark ? 0 : bar.w * bar.shownPct / 100
                width: dark ? bar.w * bar.shownPct / 100 : bar.w - bar.w * bar.shownPct / 100
                height: 56; clip: true
                Item {
                    x: -parent.x; width: bar.w; height: 56
                    readonly property color main: dark ? (bar.lavender ? "#381e72" : tour.cInk) : bar.fillColor
                    readonly property color small: dark ? main : Qt.rgba(bar.fillColor.r * 0.8 + 0.169 * 0.2, bar.fillColor.g * 0.8 + 0.161 * 0.2, bar.fillColor.b * 0.8 + 0.188 * 0.2, 1)      // M.Lerp(c, Tile, 0.2)
                    Text { x: 16; y: 19; text: bar.icon; font.family: "Material Symbols Rounded"; font.pixelSize: 18; color: parent.main }
                    Item { x: 46; width: bar.w - 60; height: 56; opacity: bar.pulsing ? pulseOp.v : 1
                        FitText { y: 10; width: parent.width; size: 14; weightValue: Font.DemiBold; color: parent.parent.main; text: bar.title; horizontalAlignment: Text.AlignLeft }
                        FitText { y: 28; width: parent.width; size: 12; weightValue: Font.Medium; horizontalAlignment: Text.AlignLeft; color: parent.parent.small
                                  text: bar.details.filter(s => s !== "").join("  \u00B7  ") } }
                }
            }
        }
    }
    QtObject { id: pulseOp; property real v: 1 }
    SequentialAnimation {
        loops: Animation.Infinite; running: tour.visible
        NumberAnimation { target: pulseOp; property: "v"; from: 1; to: 0.4; duration: 280; easing.type: Easing.InOutSine }
        NumberAnimation { target: pulseOp; property: "v"; from: 0.4; to: 1; duration: 280; easing.type: Easing.InOutSine }
    }
    QtObject { id: chevT; property real v: 0 }
    NumberAnimation { target: chevT; property: "v"; from: 0; to: 1; duration: 800; loops: Animation.Infinite; running: tour.visible }
}

import QtQuick

// The orbit, as the widget and the Windows setup draw it (setup/Parts.cs Orbit): 38 x 38 units, ring radius 13, stroke 2.8,
// three 108° arcs from -84°, a core of radius 4.8 + 2.1 * mode. Colours mix in gamma 2.2, like the keyboard fades.
Canvas {
    id: o
    property real fill: 2                 // lit arcs, 0..3
    property real core: 1                 // mode, 0..2
    property real hollow: 0               // 1: the dGPU sleeps (fill alpha 0.15)
    property real spin: 0
    property color ring: "#5fdcec"
    property color dot: "#f5d361"
    readonly property var modeColors: ["#f2f4f7", "#f5d361", "#c9b3ff"]
    readonly property var profileColors: ["#b5dc5a", "#5fdcec", "#ff5c60"]

    function mix(a, b, t) {
        a = Qt.tint(a, "transparent"); b = Qt.tint(b, "transparent")     // names ("#5fdcec") to colours
        function f(x, y) { return Math.pow(Math.pow(x, 2.2) * (1 - t) + Math.pow(y, 2.2) * t, 1 / 2.2) }
        return Qt.rgba(f(a.r, b.r), f(a.g, b.g), f(a.b, b.b), a.a + (b.a - a.a) * t)
    }
    function sine(t) { return 0.5 - 0.5 * Math.cos(Math.PI * t) }
    function inOut(t) { return t < 0.5 ? 4 * t * t * t : 1 - Math.pow(-2 * t + 2, 3) / 2 }
    function out(t) { return 1 - Math.pow(1 - t, 3) }

    // one tween per kind: a newer one starts from where the last one is
    property var _r: ({ f0: 2, f1: 2, c0: "#5fdcec", c1: "#5fdcec", ease: 0 })
    property var _m: ({ k0: 1, k1: 1, c0: "#f5d361", c1: "#f5d361", h0: 0, h1: 0 })
    property real rt: 1
    property real mt: 1
    NumberAnimation { id: ra; target: o; property: "rt"; from: 0; to: 1 }
    NumberAnimation { id: ma; target: o; property: "mt"; from: 0; to: 1 }
    NumberAnimation { id: sa; target: o; property: "spin"; from: 0; to: 360; duration: 1600; easing.type: Easing.InOutCubic }
    NumberAnimation { id: busyA; target: o; property: "spin"; from: 0; to: 360; duration: 2600; loops: Animation.Infinite }
    onRtChanged: {
        const e = _r.ease === 0 ? sine(rt) : _r.ease === 1 ? inOut(rt) : out(rt)
        fill = _r.f0 + (_r.f1 - _r.f0) * e
        ring = mix(_r.c0, _r.c1, e)
    }
    onMtChanged: {
        const e = inOut(mt)
        core = _m.k0 + (_m.k1 - _m.k0) * e
        dot = mix(_m.c0, _m.c1, e)
        hollow = _m.h0 + (_m.h1 - _m.h0) * e
    }
    function filled(f, c, ms, ease) {
        ra.stop(); _r = { f0: fill, f1: f, c0: ring, c1: c, ease: ease === undefined ? 0 : ease }
        ra.duration = Math.max(1, ms); rt = 0; ra.start()
    }
    function profile(p, ms) { filled(p + 1, profileColors[p], ms === undefined ? 1300 : ms, 0) }
    function mode(m, h, ms) {
        ma.stop(); _m = { k0: core, k1: m, c0: dot, c1: modeColors[m], h0: hollow, h1: h === undefined ? (m === 0 ? 1 : 0) : h }
        ma.duration = ms === undefined ? 1200 : ms; mt = 0; ma.start()
    }
    function turn() { if (!busyA.running) sa.restart() }
    function busy(on) { if (on) { sa.stop(); busyA.start() } else { busyA.stop(); turn() } }

    onFillChanged: requestPaint()
    onCoreChanged: requestPaint()
    onHollowChanged: requestPaint()
    onSpinChanged: requestPaint()
    onWidthChanged: requestPaint()
    antialiasing: true
    renderTarget: Canvas.FramebufferObject

    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        const k = width / 38
        ctx.scale(k, k)
        ctx.translate(19, 19); ctx.rotate(spin * Math.PI / 180); ctx.translate(-19, -19)
        ctx.lineCap = "round"
        const cap = 2.8 / 13 * 180 / Math.PI
        function arc(from, sweep, c, thick) {
            ctx.beginPath()
            ctx.lineWidth = thick || 2.8
            ctx.strokeStyle = c
            ctx.arc(19, 19, 13, from * Math.PI / 180, (from + sweep) * Math.PI / 180, false)
            ctx.stroke()
        }
        for (let i = 0; i < 3; i++) {
            const from = -84 + 120 * i
            const seen = Math.max(0, Math.min(1, fill - i)) * (108 + cap)
            const a = Math.min(1, seen / cap)
            arc(from, 108, Qt.rgba(1, 1, 1, 0.09))
            const c = Qt.rgba(ring.r, ring.g, ring.b, ring.a * a)
            if (seen >= cap) arc(from, Math.max(0.1, seen - cap), c)
            else if (seen > 0) arc(from - cap / 2 + seen / 2 - 0.05, 0.1, c, seen * Math.PI / 180 * 13)
        }
        const r = 4.8 + 2.1 * core
        ctx.beginPath()
        ctx.arc(19, 19, r, 0, 2 * Math.PI)
        ctx.fillStyle = Qt.rgba(dot.r, dot.g, dot.b, 1 - 0.85 * hollow)
        ctx.fill()
        ctx.lineWidth = 1.5
        ctx.strokeStyle = dot
        ctx.stroke()
    }
}

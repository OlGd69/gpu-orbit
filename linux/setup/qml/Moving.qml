import QtQuick

// One part of a page. Pages turn part by part, as in the Windows setup (Setup.Go): out 200 ms InCubic, 36 units the other
// way; in 560 ms OutQuint from 56 units, 45 ms after the part before it.
Item {
    id: m
    property real dx: 0
    transform: Translate { x: m.dx }
    function enter(dir, delay) {
        out.stop(); inn.stop()
        dx = 56 * dir; opacity = 0
        wait.duration = Math.max(0, delay)
        inn.start()
    }
    function leave(dir) {
        inn.stop()
        outX.to = dx - 36 * dir
        out.start()
    }
    function nudge(on) { nud.stop(); nudA.to = on ? -12 : 12; nud.start() }
    SequentialAnimation {
        id: inn
        PauseAnimation { id: wait }
        ParallelAnimation {
            NumberAnimation { target: m; property: "dx"; to: 0; duration: 560; easing.type: Easing.OutQuint }
            NumberAnimation { target: m; property: "opacity"; to: 1; duration: 560; easing.type: Easing.OutQuint }
        }
    }
    ParallelAnimation {
        id: out
        NumberAnimation { id: outX; target: m; property: "dx"; duration: 200; easing.type: Easing.InCubic }
        NumberAnimation { target: m; property: "opacity"; to: 0; duration: 200; easing.type: Easing.InCubic }
    }
    SequentialAnimation {
        id: nud
        NumberAnimation { id: nudA; target: m; property: "dx"; duration: 170; easing.type: Easing.OutSine }
        NumberAnimation { target: m; property: "dx"; to: 0; duration: 170; easing.type: Easing.InSine }
    }
}

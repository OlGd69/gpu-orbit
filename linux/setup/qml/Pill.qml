import QtQuick

// A button as the Windows setup has it (setup/Parts.cs Pill): a rounded tile that lights on hover (140 ms in, 180 ms out),
// shrinks to 96.5 % while pressed, and shows a white frame only when reached by the keyboard.
Rectangle {
    id: p
    property color rest: "#2b2930"
    property color over: "#37343d"
    property bool hand: true
    property string says: ""
    signal clicked()
    radius: height / 2
    color: rest
    border.width: activeFocus && keyFocus ? 2 : 0
    border.color: "white"
    property bool keyFocus: false
    activeFocusOnTab: hand
    Accessible.role: Accessible.Button
    Accessible.name: says
    Accessible.onPressAction: if (p.enabled) p.clicked()
    scale: ma.pressed && hand ? 0.965 : 1
    Behavior on scale { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
    function paintTo(c, ms) { ca.stop(); ca.to = c; ca.duration = ms; ca.start() }
    ColorAnimation { id: ca; target: p; property: "color"; easing.type: Easing.InOutSine }
    onRestChanged: paintTo(ma.containsMouse ? over : rest, 300)
    onOverChanged: paintTo(ma.containsMouse ? over : rest, 300)
    MouseArea {
        id: ma
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: p.hand ? Qt.PointingHandCursor : Qt.ArrowCursor
        onEntered: p.paintTo(p.over, 140)
        onExited: p.paintTo(p.rest, 180)
        onClicked: { p.keyFocus = false; if (p.enabled) p.clicked() }
    }
    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Space || e.key === Qt.Key_Return || e.key === Qt.Key_Enter) { if (p.enabled) p.clicked(); e.accepted = true }
    }
    onActiveFocusChanged: if (activeFocus) keyFocus = true
}

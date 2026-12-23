import QtQuick

// A line of text read once (a description, a name): it fits as it is, or gets a little smaller if that is enough (to 88 %),
// or scrolls to its end and back while `running`, with soft edges where it is cut (Windows' rule for long texts).
// Numbers, titles and states don't use this: they shrink.
Item {
    id: r
    property string text: ""
    property alias color: t.color
    property alias font: t.font
    property color edgeColor: "#2b2930"
    property bool running: true
    readonly property real shrink: t.implicitWidth > width && width > 0 && t.implicitWidth * 0.88 <= width ? width / t.implicitWidth : 1
    readonly property real overflow: t.implicitWidth * shrink - width
    readonly property real at: overflow > 1 ? Math.max(0, Math.min(1, -t.x / (overflow + 2))) : 0
    implicitHeight: t.implicitHeight
    implicitWidth: t.implicitWidth
    clip: true
    Text {
        id: t
        text: r.text
        elide: Text.ElideNone
        scale: r.shrink; transformOrigin: Item.Left
        anchors.verticalCenter: parent.verticalCenter
        onTextChanged: x = 0
    }
    SequentialAnimation {
        running: r.running && r.visible && r.overflow > 1
        loops: Animation.Infinite
        onRunningChanged: if (!running) t.x = 0
        PauseAnimation { duration: 1400 }
        NumberAnimation { target: t; property: "x"; to: -(r.overflow + 2); duration: Math.max(800, (r.overflow + 2) / 28 * 1000); easing.type: Easing.InOutSine }
        PauseAnimation { duration: 1400 }
        NumberAnimation { target: t; property: "x"; to: 0; duration: Math.max(800, (r.overflow + 2) / 28 * 1000); easing.type: Easing.InOutSine }
    }
    Rectangle {
        visible: r.overflow > 1
        anchors.left: parent.left; height: parent.height; width: 14; opacity: r.at
        gradient: Gradient { orientation: Gradient.Horizontal
            GradientStop { position: 0; color: r.edgeColor }
            GradientStop { position: 1; color: Qt.rgba(r.edgeColor.r, r.edgeColor.g, r.edgeColor.b, 0) } }
    }
    Rectangle {
        visible: r.overflow > 1
        anchors.right: parent.right; height: parent.height; width: 14; opacity: 1 - r.at
        gradient: Gradient { orientation: Gradient.Horizontal
            GradientStop { position: 0; color: Qt.rgba(r.edgeColor.r, r.edgeColor.g, r.edgeColor.b, 0) }
            GradientStop { position: 1; color: r.edgeColor } }
    }
}

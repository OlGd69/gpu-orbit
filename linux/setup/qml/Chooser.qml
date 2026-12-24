import QtQuick

// A pill to pick one of a few: a small label over the choice, arrows either side. The choice slides out the way
// the arrow points and the new one comes in from the other side (as the pages do, shorter).
Rectangle {
    id: ch
    property string label: ""
    property var names: []                  // what each choice is called
    property int index: 0
    property string icons: "Material Symbols Rounded"
    property color cText: "#e6e1e5"
    property color cSub: "#cac4d0"
    signal picked(int n)
    height: 56; radius: 28; color: "#2b2930"

    property string shown: names[index] || ""
    property real dx: 0
    property int dir: 1
    property int was: index
    onIndexChanged: {
        dir = index > was ? 1 : -1
        was = index
        swap.restart()
    }
    // another list (another panel's places, another language): slide to it if what it shows changes
    onNamesChanged: if (!swap.running && shown !== (names[index] || "")) { if (shown === "") shown = names[index] || ""; else swap.restart() }
    // sideways over it (Main.sideways), as the tour's pills
    readonly property bool pointed: hh.hovered
    HoverHandler { id: hh }
    function sideStep(by) {
        if (names.length < 2) return ""
        if (index + by < 0 || index + by >= names.length) return "end"
        step(by); return "stepped"
    }
    function step(by) {
        const n = Math.max(0, Math.min(names.length - 1, index + by))
        if (n !== index) picked(n)
    }
    SequentialAnimation {
        id: swap
        ParallelAnimation {
            NumberAnimation { target: ch; property: "dx"; to: -18 * ch.dir; duration: 140; easing.type: Easing.InCubic }
            NumberAnimation { target: value; property: "opacity"; to: 0; duration: 140; easing.type: Easing.InCubic }
        }
        ScriptAction { script: { ch.shown = ch.names[Math.min(ch.index, ch.names.length - 1)] || ""; ch.dx = 18 * ch.dir } }
        ParallelAnimation {
            NumberAnimation { target: ch; property: "dx"; to: 0; duration: 260; easing.type: Easing.OutCubic }
            NumberAnimation { target: value; property: "opacity"; to: 1; duration: 260; easing.type: Easing.OutCubic }
        }
    }
    Repeater {
        model: ch.names.length > 1 ? 2 : 0
        Pill {
            required property int index
            x: index === 0 ? 8 : ch.width - 48; y: 8; width: 40; height: 40
            rest: Qt.rgba(1, 1, 1, 0.06); over: Qt.rgba(1, 1, 1, 0.14)
            says: ch.label
            opacity: (index === 0 ? ch.index > 0 : ch.index < ch.names.length - 1) ? 1 : 0.3
            Behavior on opacity { NumberAnimation { duration: 200; easing.type: Easing.InOutSine } }
            onClicked: ch.step(index === 0 ? -1 : 1)
            Text { anchors.centerIn: parent; text: index === 0 ? "chevron_left" : "chevron_right"; font.family: ch.icons; font.pixelSize: 20; color: ch.cText }
        }
    }
    FitText { x: 56; y: 9; width: ch.width - 112; size: 11; color: ch.cSub; horizontalAlignment: Text.AlignHCenter; text: ch.label }
    Item {
        x: 56; y: 24; width: ch.width - 112; height: 24; clip: true
        FitText { id: value; x: ch.dx; width: parent.width; size: 15; weightValue: Font.DemiBold; color: ch.cText
                  horizontalAlignment: Text.AlignHCenter; text: ch.shown }
    }
}

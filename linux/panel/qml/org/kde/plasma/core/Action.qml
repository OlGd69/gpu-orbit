// Stand-in for PlasmaCore.Action outside Plasma: enough for the widget's right-click actions (orbit-panel lists them).
import QtQuick
QtObject {
    id: a
    component Icon: QtObject { property string name; property string source }
    property string text
    readonly property Icon icon: Icon {}
    property bool checkable: false
    property bool checked: false
    property bool enabled: true
    property bool visible: true
    property bool isSeparator: false
    property var menu: null
    signal triggered()
    function trigger() { if (a.checkable) a.checked = !a.checked; a.triggered() }
}

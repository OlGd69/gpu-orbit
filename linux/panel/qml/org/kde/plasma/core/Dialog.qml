// Stand-in for PlasmaCore.Dialog outside Plasma (orbit-panel): a frameless, see-through window that opens next to
// visualParent the way Plasma's does (centred on it, on the far side of the panel's edge, kept on the screen).
// Positions only take effect where windows may place themselves (orbit-panel runs on X11/XWayland for that).
import QtQuick
import QtQuick.Window
Window {
    id: w
    enum Type { Normal = 0, Dock = 1, DialogWindow = 2, PopupMenu = 3, Tooltip = 4, Notification = 5 }
    enum BackgroundHints { NoBackground = 0, StandardBackground = 1, SolidBackground = 2 }
    property Item mainItem: null
    property Item visualParent: null
    property int location: 4
    property int type: 0
    property int backgroundHints: 1
    property bool hideOnWindowDeactivate: false
    property bool outputOnly: false
    // no transient parent: the widget's own window stays hidden in the tray and GNOME routes, and Qt holds back a child
    // window until its parent shows
    transientParent: null
    color: "transparent"
    flags: Qt.Tool | Qt.FramelessWindowHint
    // Plasma's Dialog is borderless whatever flags its user sets; a user's own flags replace the line above, so put them back
    Component.onCompleted: flags = flags | Qt.Tool | Qt.FramelessWindowHint
    width: mainItem ? Math.max(1, mainItem.width) : 1
    height: mainItem ? Math.max(1, mainItem.height) : 1
    onMainItemChanged: if (mainItem) mainItem.parent = w.contentItem
    function hostPlace() {       // not "place": the widget's own dialogs have a place() of their own
        if (!visualParent || !visualParent.Window.window) return
        const p = visualParent.mapToGlobal(0, 0)
        // the button's own screen; the window goes there first, since positions are counted by its screen (scales differ)
        const at = visualParent.Screen, s = Qt.application.screens.find(k => k.virtualX === at.virtualX && k.virtualY === at.virtualY) || at
        if (s !== at && (w.screen.virtualX !== s.virtualX || w.screen.virtualY !== s.virtualY)) w.screen = s
        const sx = s.virtualX, sy = s.virtualY, sw = s.width, sh = s.height
        let x, y
        if (location === 5 || location === 6) {          // left or right edge: beside it, bottoms level
            x = location === 5 ? p.x + visualParent.width : p.x - width
            y = p.y + visualParent.height - height
        } else {                                          // top or bottom edge: centred on it
            x = p.x + visualParent.width / 2 - width / 2
            y = location === 3 ? p.y + visualParent.height : p.y - height
        }
        w.x = Math.round(Math.max(sx, Math.min(x, sx + sw - width)))
        w.y = Math.round(Math.max(sy, Math.min(y, sy + sh - height)))
    }
    onVisibleChanged: if (visible) hostPlace()
    onVisualParentChanged: if (visible) hostPlace()
    onWidthChanged: if (visible) hostPlace()
    onHeightChanged: if (visible) hostPlace()
    onActiveChanged: if (!active && hideOnWindowDeactivate) visible = false
}

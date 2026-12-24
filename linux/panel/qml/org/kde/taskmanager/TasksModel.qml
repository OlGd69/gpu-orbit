// Stand-in for TaskManager.TasksModel outside Plasma (orbit-panel): no windows listed, so the widget never steps aside
// for a full-screen window (it has only one copy there).
import QtQuick
QtObject {
    enum GroupMode { GroupDisabled = 0, GroupApplications = 1 }
    property bool filterByVirtualDesktop
    property var virtualDesktop
    property bool filterByScreen
    property bool filterByActivity
    property int groupMode
    readonly property int count: 0
    function index(r, c) { return null }
    function data(i, role) { return null }
}

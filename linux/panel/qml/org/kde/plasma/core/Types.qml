// Stand-in for Plasma's PlasmaCore.Types outside Plasma (orbit-panel): the values Plasma uses.
import QtQuick
QtObject {
    enum Location { Floating = 0, Desktop = 1, FullScreen = 2, TopEdge = 3, BottomEdge = 4, LeftEdge = 5, RightEdge = 6 }
    enum FormFactor { Planar = 0, MediaCenter = 1, Horizontal = 2, Vertical = 3 }
    enum BackgroundHints { NoBackground = 0, StandardBackground = 1, TranslucentBackground = 2 }
    enum ItemStatus { UnknownStatus = 0, PassiveStatus = 1, ActiveStatus = 2, NeedsAttentionStatus = 3, RequiresAttentionStatus = 4, AcceptingInputStatus = 5, HiddenStatus = 6 }
}

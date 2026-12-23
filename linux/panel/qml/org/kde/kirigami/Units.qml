// Stand-in for Kirigami.Units outside Plasma (orbit-panel): the two values the widget reads.
pragma Singleton
import QtQuick
QtObject {
    readonly property int longDuration: 200
    readonly property int shortDuration: 100
    readonly property QtObject iconSizes: QtObject { readonly property int small: 16; readonly property int medium: 32; readonly property int large: 48 }
}

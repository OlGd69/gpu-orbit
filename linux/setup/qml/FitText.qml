import QtQuick

// A text that is never cut: on one line it gets smaller to fit its width (as Ui.Fit in the Windows setup), aligned right.
Text {
    property real size: 14
    property int weightValue: Font.Normal
    font.family: "Google Sans Flex"
    font.pixelSize: size
    font.weight: weightValue
    fontSizeMode: wrapMode === Text.NoWrap ? Text.HorizontalFit : Text.Fit
    minimumPixelSize: Math.max(8, size * 0.5)
    horizontalAlignment: Text.AlignRight
    elide: Text.ElideNone
    renderType: Text.NativeRendering
}

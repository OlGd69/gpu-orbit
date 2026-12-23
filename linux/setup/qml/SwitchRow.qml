import QtQuick

// A row with a switch on the left, or "Needed" where there is no choice (Setup.Switch in the Windows setup).
Pill {
    id: r
    property string name: ""
    property string how: ""
    property bool choice: true
    property bool on: false
    property string neededText: "Needed"
    property real inner: 304
    signal toggled(bool v)
    width: inner; height: 66
    rest: "#2b2930"; over: choice ? "#37343d" : "#2b2930"
    hand: choice
    says: name
    onClicked: if (choice) toggled(!on)
    FitText {
        x: 74; y: 13; width: r.inner - 100; size: 14; weightValue: Font.DemiBold; color: "#e6e1e5"; text: r.name
    }
    FitText {
        x: 74; y: 33; width: r.inner - 100; size: 11; color: "#cac4d0"; text: r.how
    }
    FitText {
        visible: !r.choice; x: 20; y: 24; width: 48; size: 11; weightValue: Font.DemiBold; color: "#d0bcff"
        horizontalAlignment: Text.AlignLeft; text: r.neededText
    }
    Rectangle {
        id: track
        visible: r.choice
        x: 18; y: 19; width: 42; height: 24; radius: 12
        color: r.on ? "#d0bcff" : "#49454f"
        Behavior on color { ColorAnimation { duration: 200; easing.type: Easing.InOutSine } }
    }
    Rectangle {
        visible: r.choice
        x: r.on ? 40 : 22; y: 23; width: 16; height: 16; radius: 8
        color: r.on ? "#381e72" : "#cac4d0"
        Behavior on x { NumberAnimation { duration: 200; easing.type: Easing.InOutSine } }
        Behavior on color { ColorAnimation { duration: 200; easing.type: Easing.InOutSine } }
    }
}

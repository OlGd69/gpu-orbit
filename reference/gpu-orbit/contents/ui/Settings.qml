// The settings card (port of the Windows mod's "Settings window"): the edit pad's twin, beside the card, opened by the
// gear on the card's top-right corner. Rows that drop down one at a time (Font, Position, Services, Features), the
// language chip across from the caption, build info and "Copy diagnostics" at the bottom. 260 ms, InOutCubic.
// What is chosen here: the font in the widget's own config; the language and the switches by the helper (laptop.py),
// which the setup reads and writes too. Everything is said through the menu's tr() (Lang.js).

import QtQuick
import QtQuick.Dialogs

Item {
    id: set
    property var menu                   // OrbitMenu: palette, fonts, ds, tr
    property var orbit                  // main.qml: device, font choices, hubSet
    property bool on: false
    property int openIdx: -1            // 0 Font, 1 Position, 2 Services, 3 Features, 4 Language; -1 none
    property string note: ""            // a font that couldn't be used: said in red in Font's line
    property string copyText: "Copy diagnostics"

    readonly property real innerW: width - 24
    readonly property real headH: 50
    readonly property real infoH: 4 * 18 + 10 + 34
    readonly property var dev: orbit && orbit.device ? orbit.device : ({})
    readonly property var prefs: dev.prefs || ({})
    readonly property bool connected: orbit ? orbit.hubOk : false
    function tr(s) { return menu ? menu.tr(s) : s }
    function c(name, fallback) { return menu ? menu[name] : fallback }

    // as tall as it gets with the tallest section open, so the window never changes size
    readonly property real fullH: 12 + 30 + langBody.implicitHeight + 8 + 4 * (headH + 8)
                                  + Math.max(fontBody.implicitHeight, placeBody.implicitHeight, servBody.implicitHeight, featBody.implicitHeight) + 8
                                  + 4 + infoH + 20
    readonly property real plateH: 12 + 30 + langWrap.height + 4 * (headH + 8) + wrap0.height + wrap1.height + wrap2.height + wrap3.height
                                   + 4 + infoH + 20
    property bool fromTop: menu ? menu.fromTop : false

    function toggle(i) { note = ""; openIdx = openIdx === i ? -1 : i }
    function reset() { openIdx = -1; note = ""; copyText = "Copy diagnostics" }

    // ---------------------------------------------------------------- the plate
    Rectangle {
        id: plate
        width: parent.width
        height: Math.max(set.plateH, menu ? menu.cardH : 0)
        y: set.fromTop ? 0 : set.height - height
        radius: 28
        color: set.c("cCard", "#1c1b1f")
        border.width: 1
        border.color: "#18ffffff"
        MouseArea { anchors.fill: parent }

        Text {
            x: 20; y: 14
            opacity: 0.8
            text: set.tr("Settings")
            font.family: set.c("textFont", ""); font.pixelSize: 12
            color: set.c("cSubOff", "#cac4d0")
        }
        // the language, across from the caption: its list opens right below
        Rectangle {
            id: chip
            anchors.right: parent.right; anchors.rightMargin: 12
            y: 9; height: 22; radius: 11
            width: chipRow.implicitWidth + 19
            color: chipM.containsMouse ? "#35323b" : set.c("cTileOff", "#2b2930")
            Behavior on color { ColorAnimation { duration: 140 * (set.menu ? set.menu.ds : 1) } }
            Row {
                id: chipRow
                x: 10; anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                Text { text: "language"; font.family: set.c("iconFont", ""); font.pixelSize: 13; color: set.c("cSubOff", "#cac4d0"); anchors.verticalCenter: parent.verticalCenter }
                Text {
                    text: set.orbit ? set.langName(set.orbit.lang) : "English"
                    font.family: set.c("textFont", ""); font.pixelSize: 12; font.weight: Font.Medium
                    color: set.c("cTextOff", "#e6e1e5"); anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: "expand_more"; font.family: set.c("iconFont", ""); font.pixelSize: 14
                    color: set.c("cSubOff", "#cac4d0"); anchors.verticalCenter: parent.verticalCenter
                    rotation: 180 * langWrap.e
                }
            }
            MouseArea { id: chipM; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: set.toggle(4) }
        }

        Column {
            id: rows
            x: 12; y: 12 + 30
            width: set.innerW
            DropDown { id: langWrap; idx: 4; body: langBody }
            Head { idx: 0; icon: "text_fields"; title: "Font"; sub: set.note !== "" ? set.note : set.fontLine(); bad: set.note !== "" }
            DropDown { id: wrap0; idx: 0; body: fontBody }
            Head { idx: 1; icon: "dock_to_bottom"; title: "Position"; sub: "In the panel" }
            DropDown { id: wrap1; idx: 1; body: placeBody }
            Head { idx: 2; icon: "apps"; title: "Services"; sub: set.servLine(); bad: set.servBad() }
            DropDown { id: wrap2; idx: 2; body: servBody }
            Head { idx: 3; icon: "checklist"; title: "Features"; sub: set.featLine() }
            DropDown { id: wrap3; idx: 3; body: featBody }
        }

        // build info and Copy diagnostics, at the bottom
        Column {
            x: 12; width: set.innerW
            y: plate.height - 20 - set.infoH
            Repeater {
                model: [[set.buildLabel(), set.dev.helper ? set.buildValue() : "\u2013"],
                        ["Helper", set.connected ? set.tr(set.dev.helper || "\u2013") : "\u2013"],
                        [set.dev.sim ? "Simulated" : "Laptop", set.dev.model || "\u2013"],
                        ["Linux", set.dev.os || "\u2013"]]
                Item {
                    required property var modelData
                    required property int index
                    width: parent.width; height: 18
                    Text { x: 8; opacity: 0.7; text: set.tr(modelData[0]); font.family: set.c("textFont", ""); font.pixelSize: 12; color: set.c("cSubOff", "#cac4d0") }
                    Text { x: 84; width: parent.width - 92; elide: Text.ElideRight; text: modelData[1]
                           font.family: set.c("textFont", ""); font.pixelSize: 12; color: set.c("cSubOff", "#cac4d0") }
                    // five clicks on the build line within 3 s: the orrery on the widget (as on Windows)
                    MouseArea {
                        enabled: index === 0
                        anchors.fill: parent
                        property double first: 0
                        property int n: 0
                        onClicked: {
                            const now = Date.now()
                            if (now - first > 3000) { first = now; n = 0 }
                            if (++n >= 5 && set.orbit) { n = 0; set.orbit.orrery() }
                        }
                    }
                }
            }
            Item { width: 1; height: 10 }
            Row {
                spacing: 8
                Rectangle {
                    width: (set.innerW - 8) / 2; height: 34; radius: 17
                    color: copyM.containsMouse ? "#35323b" : set.c("cTileOff", "#2b2930")
                    opacity: set.connected ? 1 : 0.38
                    Text { anchors.centerIn: parent; width: parent.width - 20; horizontalAlignment: Text.AlignHCenter; fontSizeMode: Text.HorizontalFit; minimumPixelSize: 9
                           text: set.tr(set.copyText); font.family: set.c("textFont", ""); font.pixelSize: 13; font.weight: Font.DemiBold; color: set.c("cTextOff", "#e6e1e5") }
                    MouseArea { id: copyM; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: set.copyDiagnostics() }
                }
                // Orbit is removed here, not from the app menu: Setup's Remove page asks, then takes it out with its package
                Rectangle {
                    width: (set.innerW - 8) / 2; height: 34; radius: 17
                    color: removeM.containsMouse ? "#35323b" : set.c("cTileOff", "#2b2930")
                    Text { anchors.centerIn: parent; width: parent.width - 20; horizontalAlignment: Text.AlignHCenter; fontSizeMode: Text.HorizontalFit; minimumPixelSize: 9
                           text: set.tr("Remove Orbit"); font.family: set.c("textFont", ""); font.pixelSize: 13; font.weight: Font.DemiBold
                           color: set.orbit ? set.orbit.cRed : "#ff453a" }
                    MouseArea { id: removeM; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                onClicked: { set.orbit.openSetup("--remove"); set.menu.close() } }
                }
            }
        }
    }

    // ---------------------------------------------------------------- the sections' insides
    // Language: each in its own language, two beside each other
    Grid {
        id: langBody
        parent: langWrap.inner
        width: set.innerW - 8
        columns: 2
        Repeater {
            model: 10
            Option {
                required property int index
                width: (set.innerW - 8) / 2; height: 32
                key: index === 0 ? "" : set.langCodes()[index - 1]
                label: index === 0 ? set.tr("Same as the system") : set.langNames()[index - 1]
                chosen: (set.prefs.language || "") === key
                onPicked: { set.orbit.langPick = key; set.orbit.hubSet("language", key) }
            }
        }
    }
    // Font: installed ones, each drawn in itself; four weights; another installed one, or a file
    Column {
        id: fontBody
        parent: wrap0.inner
        width: set.innerW - 8
        Repeater {
            model: set.fontChoices()
            Option {
                required property string modelData
                width: parent.width; height: 32
                key: modelData; label: modelData; family: modelData
                chosen: set.orbit && set.orbit.uiFont === modelData
                onPicked: set.orbit.setFont(modelData, -1)
            }
        }
        Row {
            topPadding: 4
            Repeater {
                model: [[400, "Regular"], [500, "Medium"], [600, "Semi"], [700, "Bold"]]
                Option {
                    required property var modelData
                    width: (set.innerW - 8) / 4; height: 32; centre: true
                    key: String(modelData[0]); label: set.tr(modelData[1]); weight: modelData[0]
                    chosen: set.orbit && set.orbit.uiWeight === modelData[0]
                    onPicked: set.orbit.setFont("", modelData[0])
                }
            }
        }
        Row {
            topPadding: 6; spacing: 6
            Action { width: (set.innerW - 14) / 2; text: "Choose installed"; onClicked: fontDialog.open() }
            Action { width: (set.innerW - 14) / 2; text: "Import a file"; enabled: set.connected && !set.dev.sim; onClicked: fileDialog.open() }
        }
    }
    // Position: Plasma's own panel edit mode moves it
    Column {
        id: placeBody
        parent: wrap1.inner
        width: set.innerW - 8
        Item {
            width: parent.width; height: 46
            Text { x: 14; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 120; wrapMode: Text.Wrap
                   text: set.tr("Move it in the panel\u2019s edit mode"); font.family: set.c("textFont", ""); font.pixelSize: 12; color: set.c("cSubOff", "#cac4d0") }
            Action { anchors.right: parent.right; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter
                     width: 96; height: 26; text: "Edit panel"; onClicked: { set.orbit.panelEditMode(); set.menu.close() } }
        }
    }
    // Services: the two programs behind the widget, then the background switches
    Column {
        id: servBody
        parent: wrap2.inner
        width: set.innerW - 8
        Service {
            name: "G-Helper"
            how: !set.connected ? -1 : set.ghMissing() ? 0 : set.ghStopped() ? 0 : 1
            desc: !set.connected ? "Can\u2019t tell without the helper" : set.ghMissing() ? "G-Helper isn\u2019t installed"
                  : set.ghStopped() ? "Not running" : "Running"
            act: !set.connected ? "" : set.ghMissing() ? "Get" : set.ghStopped() ? "Start" : "Open"
            onActed: { if (set.ghMissing()) Qt.openUrlExternally("https://github.com/utajum/g-helper-linux"); else set.orbit.openHelper(); set.menu.close() }
        }
        Service {
            name: "GPU Orbit Helper"
            how: set.connected ? 1 : 0
            desc: set.connected ? (set.dev.sim ? "Running \u00B7 simulating" : "Running" + (set.dev.helper ? " \u00B7 " + set.dev.helper : "")) : "Stopped"
            act: set.connected ? "" : "Start"
            onActed: set.orbit.startHelper()
        }
        // Dual boot: set up in the setup, now or later; once both sides are set up, a switch for sharing with Windows
        Service {
            id: dualRow
            readonly property var d: set.orbit && set.orbit.dual ? set.orbit.dual : ({})
            readonly property bool here: d.state === "installed"
            readonly property bool there: d.windows === "installed"
            readonly property bool both: here && there
            visible: !both
            name: set.tr("Dual boot")
            how: -1
            desc: here && d.wants ? "Install Orbit on Windows next" : there ? "Begun on Windows: finish it here" : "Not set up"
            act: here && d.wants ? "" : "Set up"
            onActed: { set.orbit.openSetup("--only dual"); set.menu.close() }
        }
        Switch {
            visible: dualRow.both
            key: "dual"
            title: "Dual boot"
            desc: dualRow.d.wants ? "Connected to Windows" : "Sharing with Windows is off"
            on: !!dualRow.d.wants
            onFlipped: v => set.orbit.setDual(v)
        }
        Repeater {
            model: set.switches()
            Switch {
                required property var modelData
                key: modelData[0]; title: modelData[1]; desc: modelData[2]
            }
        }
    }
    // Features: what this laptop can and can't do
    Grid {
        id: featBody
        parent: wrap3.inner
        width: set.innerW - 8
        columns: 2
        Repeater {
            model: set.features()
            Item {
                required property var modelData
                width: (set.innerW - 8) / 2; height: 36
                Text { x: 12; anchors.verticalCenter: parent.verticalCenter
                       text: modelData[1] > 0 ? "check" : modelData[1] === 0 ? "close" : "help"
                       font.family: set.c("iconFont", ""); font.pixelSize: 14
                       color: modelData[1] > 0 ? (set.orbit ? set.orbit.cSilent : "#b5dc5a") : set.c("cSubOff", "#cac4d0") }
                Column {
                    x: 32; width: parent.width - 34; anchors.verticalCenter: parent.verticalCenter
                    Text { width: parent.width; fontSizeMode: Text.HorizontalFit; minimumPixelSize: 8; text: set.tr(modelData[0]); font.family: set.c("textFont", ""); font.pixelSize: 12; font.weight: Font.DemiBold; color: set.c("cTextOff", "#e6e1e5") }
                    RollText { width: parent.width; running: set.on; edgeColor: set.c("cTileOff", "#2b2930"); text: set.tr(modelData[2]); font.family: set.c("textFont", ""); font.pixelSize: 11; color: set.c("cSubOff", "#cac4d0") }
                }
            }
        }
    }

    FontDialog {
        id: fontDialog
        currentFont.family: set.orbit ? set.orbit.uiFont : ""
        onAccepted: set.orbit.setFont(selectedFont.family, selectedFont.weight >= 100 ? Math.round(selectedFont.weight / 100) * 100 : -1)
    }
    FileDialog {
        id: fileDialog
        nameFilters: ["Fonts (*.ttf *.otf *.ttc *.otc)"]
        onAccepted: set.orbit.importFont(selectedFile.toString(), err => { set.note = err; if (!err) set.openIdx = 0 })
    }
    TextEdit { id: clip; visible: false }

    // ---------------------------------------------------------------- what the rows say
    function langCodes() { return orbit ? orbit.langCodes : [] }
    function langNames() { return orbit ? orbit.langNames : [] }
    function langName(n) { const v = langNames(); return v[n] || "English" }
    function fontLine() {
        if (!orbit) return ""
        const w = { 400: "Regular", 500: "Medium", 600: "Semibold", 700: "Bold" }[orbit.uiWeight]
        return orbit.uiFont + (w ? " \u00B7 " + tr(w) : "")
    }
    function fontChoices() {
        const have = Qt.fontFamilies(), v = []
        const add = f => { if (v.length < 5 && v.indexOf(f) < 0 && (have.indexOf(f) >= 0 || f === (orbit ? orbit.uiFont : ""))) v.push(f) }
        if (orbit) add(orbit.uiFont)
        for (const f of ["Google Sans Flex", "Product Sans", "Inter", "Roboto", "Noto Sans", "Cantarell", "Ubuntu", "Open Sans"]) add(f)
        return v.sort()
    }
    function ghMissing() { return dev.ghInstalled === false }
    function ghStopped() { return !!(orbit && orbit.failing && orbit.failing.ghelper) }
    function servBad() { return !connected || ghMissing() || ghStopped() }
    function servLine() {
        return !connected ? "The helper has stopped" : ghMissing() ? "G-Helper isn\u2019t installed"
             : ghStopped() ? "G-Helper isn\u2019t running" : "All running"
    }
    function switches() {
        const v = []
        if (dev.channel && dev.channel !== "dev") v.push(["orbitUpdates", "Orbit updates", "Checks GitHub once a day"])
        v.push(["appUpdates", "App updates", "Checks dnf and Flatpak every hour"])
        return v
    }
    function features() {
        const no = "Not on this laptop", b = orbit ? orbit.battery || {} : {}, k = dev.keyboard || ""
        const l = dev.limits || [], battery = dev.battery !== false
        const limits = !battery ? "No battery" : dev.noLimit ? "Not supported"
                     : l.length === 2 ? "Standard, " + pct(l[0] + "/" + l[1]) : "Enhanced, " + pct(l[0] + "\u2013" + l[l.length - 1])
        const noMeter = dev.meter === 0
        return [
            ["dGPU", dev.dgpu ? 1 : 0, !dev.dgpu ? no : dev.gpu || "Found"],
            ["Key animations", dev.lights ? 1 : 0, k === "keys" ? "Enhanced, per key" : dev.lights ? "Standard" : k === "white" ? "Single-colour keys"
                                                   : k === "firmware" ? "Set by firmware" : "No key lights"],
            ["Eco", dev.eco ? 1 : 0, dev.eco ? "Switches live" : no],
            ["Charge limit", battery && !dev.noLimit ? 1 : 0, limits],
            ["Ultimate", dev.mux ? 1 : 0, dev.mux ? "After reboot" : no],
            ["Charger type", dev.charger > 0 ? 1 : dev.charger === 0 ? 0 : -1, dev.charger > 0 ? "Adapter or USB-C" : dev.charger === 0 ? "Not reported" : "Plug in to find out"],
            ["Fn Lock", dev.fnLock ? 1 : 0, dev.fnLock ? "Available" : "Not found"],
            ["Power draw", dev.meter > 0 ? 1 : noMeter ? 0 : -1, dev.meter > 0 ? "Measured" : noMeter ? "No power meter" : "Not read yet"],
        ]
    }
    function pct(v) { return orbit ? orbit.pct(v) : v + " %" }
    function featLine() {
        const f = features()
        return tr("{0} of {1} on this laptop").replace("{0}", f.filter(x => x[1] > 0).length).replace("{1}", f.length)
    }
    function buildLabel() { return dev.channel === "dev" ? "Orbit Dev" : dev.channel === "beta" ? "Orbit Beta" : "Orbit" }
    function buildValue() { return tr(dev.helper || "") }
    function copyDiagnostics() {
        if (!connected) return
        const x = new XMLHttpRequest()
        x.onreadystatechange = function () {
            if (x.readyState !== XMLHttpRequest.DONE) return
            let ok = false
            try {
                clip.text = JSON.parse(x.responseText).text
                clip.selectAll(); clip.copy(); clip.deselect()
                ok = true
            } catch (e) {}
            set.copyText = ok ? "Copied" : "Couldn\u2019t copy, try again"
            copyBack.restart()
        }
        x.open("GET", orbit.hubUrl + "/diagnostics")
        x.send()
    }
    Timer { id: copyBack; interval: 2200; onTriggered: set.copyText = "Copy diagnostics" }

    // ---------------------------------------------------------------- parts
    component Head: Rectangle {
        id: hd
        property int idx: 0
        property string icon: ""
        property string title: ""
        property string sub: ""
        property bool bad: false
        width: set.innerW; height: set.headH + 8
        color: "transparent"
        Rectangle {
            width: parent.width; height: set.headH; radius: 25
            color: hm.containsMouse ? "#35323b" : set.c("cTileOff", "#2b2930")
            Behavior on color { ColorAnimation { duration: 140 * (set.menu ? set.menu.ds : 1) } }
            Text { x: 16; anchors.verticalCenter: parent.verticalCenter; text: hd.icon; font.family: set.c("iconFont", ""); font.pixelSize: 18; color: set.c("cTextOff", "#e6e1e5") }
            Column {
                x: 46; width: parent.width - 46 - 44; anchors.verticalCenter: parent.verticalCenter
                Text { text: set.tr(hd.title); font.family: set.c("textFont", ""); font.pixelSize: 14; font.weight: Font.DemiBold; color: set.c("cTextOff", "#e6e1e5") }
                Text { width: parent.width; elide: Text.ElideRight; text: set.tr(hd.sub); font.family: set.c("textFont", ""); font.pixelSize: 12
                       color: hd.bad ? (set.orbit ? set.orbit.cRed : "#ff453a") : set.c("cSubOff", "#cac4d0") }
            }
            Text { anchors.right: parent.right; anchors.rightMargin: 16; anchors.verticalCenter: parent.verticalCenter
                   text: "expand_more"; font.family: set.c("iconFont", ""); font.pixelSize: 18; color: set.c("cSubOff", "#cac4d0")
                   rotation: 180 * (set.openIdx === hd.idx ? 1 : 0)
                   Behavior on rotation { NumberAnimation { duration: 260 * (set.menu ? set.menu.ds : 1); easing.type: Easing.InOutCubic } } }
            MouseArea { id: hm; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: set.toggle(hd.idx) }
        }
    }
    // the drop-down under a head: a rounded card that the clip uncovers
    component DropDown: Item {
        id: dd
        property int idx: 0
        property Item body
        property alias inner: innerItem
        property real e: set.openIdx === idx ? 1 : 0
        Behavior on e { NumberAnimation { duration: 260 * (set.menu ? set.menu.ds : 1); easing.type: Easing.InOutCubic } }
        readonly property real full: (body ? body.implicitHeight : 0) + 8 + 8
        width: set.innerW
        height: e * full
        clip: true
        opacity: e
        enabled: e > 0.99
        Rectangle {
            width: parent.width; height: dd.full - 8; radius: 22
            color: set.c("cTileOff", "#2b2930")
            Item { id: innerItem; x: 4; y: 4; width: parent.width - 8; height: parent.height - 8 }
        }
    }
    component Option: Rectangle {
        id: op
        property string key: ""
        property string label: ""
        property string family: ""
        property int weight: 500
        property bool chosen: false
        property bool centre: false
        signal picked()
        radius: height / 2
        color: chosen ? set.c("cTileOn", "#d0bcff") : om.containsMouse ? "#14ffffff" : "transparent"
        Behavior on color { ColorAnimation { duration: 200 * (set.menu ? set.menu.ds : 1) } }
        Text {
            x: op.centre ? (parent.width - width) / 2 : 14
            width: op.centre ? implicitWidth : parent.width - 28
            elide: Text.ElideRight
            anchors.verticalCenter: parent.verticalCenter
            text: op.label
            font.family: op.family || set.c("textFont", ""); font.pixelSize: 13; font.weight: op.weight
            color: op.chosen ? set.c("cTextOn", "#381e72") : set.c("cTextOff", "#e6e1e5")
            Behavior on color { ColorAnimation { duration: 200 * (set.menu ? set.menu.ds : 1) } }
        }
        MouseArea { id: om; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: op.picked() }
    }
    component Action: Rectangle {
        id: ac
        property string text: ""
        signal clicked()
        height: 32; radius: height / 2
        opacity: enabled ? 1 : 0.38
        color: am.containsMouse ? "#4c4854" : "#3a3740"
        Behavior on color { ColorAnimation { duration: 140 * (set.menu ? set.menu.ds : 1) } }
        Text { anchors.centerIn: parent; text: set.tr(ac.text); font.family: set.c("textFont", ""); font.pixelSize: 12; font.weight: Font.DemiBold; color: set.c("cTextOff", "#e6e1e5") }
        MouseArea { id: am; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; enabled: ac.enabled; onClicked: ac.clicked() }
    }
    component Service: Item {
        id: sv
        property string name: ""
        property int how: 1                 // 1 fine, 0 not, -1 can't tell
        property string desc: ""
        property string act: ""
        signal acted()
        width: set.innerW - 8; height: 46
        Rectangle { x: 14; width: 8; height: 8; radius: 4; anchors.verticalCenter: parent.verticalCenter
                    color: sv.how > 0 ? (set.orbit ? set.orbit.cSilent : "#b5dc5a") : sv.how === 0 ? (set.orbit ? set.orbit.cRed : "#ff453a") : set.c("cSubOff", "#cac4d0") }
        Column {
            x: 32; width: parent.width - 32 - 76; anchors.verticalCenter: parent.verticalCenter
            Text { text: sv.name; font.family: set.c("textFont", ""); font.pixelSize: 13; font.weight: Font.DemiBold; color: set.c("cTextOff", "#e6e1e5") }
            RollText { width: parent.width; running: set.on; edgeColor: set.c("cTileOff", "#2b2930"); text: set.tr(sv.desc); font.family: set.c("textFont", ""); font.pixelSize: 11; color: set.c("cSubOff", "#cac4d0") }
        }
        Action { visible: sv.act !== ""; text: sv.act; width: 58; height: 26
                 anchors.right: parent.right; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter
                 onClicked: sv.acted() }
    }
    component Switch: Item {
        id: sw
        property string key: ""
        property string title: ""
        property string desc: ""
        property var on: undefined              // given: its own state (then flipped() says what was asked), else a choice in prefs
        signal flipped(bool v)
        readonly property bool isOn: on !== undefined ? !!on : set.prefs[key] !== false
        width: set.innerW - 8; height: 46
        opacity: set.connected ? 1 : 0.38
        Column {
            x: 14; width: parent.width - 14 - 60; anchors.verticalCenter: parent.verticalCenter
            Text { text: set.tr(sw.title); font.family: set.c("textFont", ""); font.pixelSize: 13; font.weight: Font.DemiBold; color: set.c("cTextOff", "#e6e1e5") }
            RollText { width: parent.width; running: set.on; edgeColor: set.c("cTileOff", "#2b2930"); text: set.tr(sw.desc); font.family: set.c("textFont", ""); font.pixelSize: 11; color: set.c("cSubOff", "#cac4d0") }
        }
        Rectangle {
            anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter
            width: 42; height: 24; radius: 12
            color: sw.isOn ? set.c("cTileOn", "#d0bcff") : "#49454f"
            Behavior on color { ColorAnimation { duration: 200 * (set.menu ? set.menu.ds : 1) } }
            Rectangle {
                x: 4 + (sw.isOn ? 18 : 0); anchors.verticalCenter: parent.verticalCenter
                width: 16; height: 16; radius: 8
                color: sw.isOn ? set.c("cTextOn", "#381e72") : set.c("cSubOff", "#cac4d0")
                Behavior on x { NumberAnimation { duration: 200 * (set.menu ? set.menu.ds : 1); easing.type: Easing.InOutQuad } }
                Behavior on color { ColorAnimation { duration: 200 * (set.menu ? set.menu.ds : 1) } }
            }
        }
        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; enabled: set.connected
                    onClicked: { if (sw.on !== undefined) sw.flipped(!sw.isOn); else set.orbit.hubSet(sw.key, sw.isOn ? "0" : "1") } }
    }
}

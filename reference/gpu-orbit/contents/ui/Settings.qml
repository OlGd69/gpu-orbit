// The settings card (port of the Windows mod's "Settings window"): the edit pad's twin, beside the card, opened by the
// gear on the card's top-right corner. Rows that drop down one at a time (Appearance, Position, Services, Features), the
// language chip across from the caption, build info and "Copy diagnostics" at the bottom. 260 ms, InOutCubic.
// What is chosen here: the colours and the font in the widget's own config; the language and the switches by the helper (laptop.py),
// which the setup reads and writes too. Everything is said through the menu's tr() (Lang.js).

import QtQuick
import QtQuick.Dialogs

Item {
    id: set
    property var menu                   // OrbitMenu: palette, fonts, ds, tr
    property var orbit                  // main.qml: device, font choices, hubSet
    property bool on: false
    property int openIdx: -1            // 0 Appearance, 1 Position, 2 Services, 3 Features, 4 Language; -1 none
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
    readonly property real fullH: 12 + 30 + headN * (headH + 8)
                                  + Math.max(langBody.implicitHeight, fontBody.implicitHeight, placeBody.implicitHeight, servBody.implicitHeight, featBody.implicitHeight) + 16
                                  + 4 + infoH + 20
    readonly property real plateH: 12 + 30 + langWrap.height + headN * (headH + 8) + wrap0.height + wrap1.height + wrap2.height + wrap3.height
                                   + 4 + infoH + 20
    // Position: Plasma's edit mode, or the places in GNOME's top bar; a tray icon stays where the desktop puts it
    readonly property string desk: orbit && orbit.inPlasma ? "plasma" : dev.desktop === "gnome" ? "gnome" : "other"
    readonly property bool canPlace: desk === "plasma" || desk === "gnome"
    readonly property int headN: canPlace ? 4 : 3
    readonly property var spots: [["start", "At the left"], ["clock", "Left of the clock"], ["tray", "Left of the tray icons"], ["end", "At the right"]]
    // Plasma's panels: [key, name] for what this laptop has (no choice with a single panel)
    readonly property var panelInfo: orbit ? orbit.panelInfo : ({})
    readonly property string panelsNow: orbit ? orbit.panelsPick || (orbit.smart ? orbit.panelsMode : panelInfo.now || "") : ""
    readonly property var panelModes: {
        if (!panelInfo.edges || panelInfo.n < 2) return []
        const e = { top: "All top panels", bottom: "All bottom panels", left: "All left panels", right: "All right panels" }
        const v = []
        if (panelInfo.edges.length > 1) for (const k of panelInfo.edges) v.push([k, e[k]])
        v.push(["all", "All panels"])
        return v
    }
    // the choice by its name; one copy: its panel; copies in no pattern: Manual
    readonly property var edgeNames: ({ top: "Top panel", bottom: "Bottom panel", left: "Left panel", right: "Right panel" })
    readonly property string placeName: {
        const m = panelModes.find(m => m[0] === panelsNow)
        return m ? m[1] : panelsNow === "manual" ? "Manual" : (orbit && edgeNames[orbit.edge]) || "In the panel"
    }
    function panelsLine() { return smart ? "Smart" : panelModes.length > 0 ? placeName : "In the panel" }
    readonly property var placeNames: {
        const side = orbit && (orbit.edge === "left" || orbit.edge === "right")
        const n = side ? { start: "At the top", clock: "Above the clock", middle: "In the middle", tray: "Above the tray icons", end: "At the bottom" }
                       : { start: "At the left", clock: "Left of the clock", middle: "In the middle", tray: "Left of the tray icons", end: "At the right" }
        return orbit ? orbit.spot.places.map(k => [k, n[k]]) : []
    }
    // Smart's own two: the edge its panel is at, and the screen it lives on ([connector, name])
    readonly property bool smart: panelsNow.split("-")[0] === "smart"
    readonly property var smartEdges: (panelInfo.edges || []).map(e => [e, edgeNames[e]])
    readonly property string smartEdge: panelsNow.slice(6) || (orbit ? orbit.edge : "")
    readonly property var screens: {
        const v = Array.from(Qt.application.screens).map(s => [s.name, /^(eDP|LVDS|DSI)/.test(s.name) ? "Built-in" : s.model || s.name])
        return v.map(s => [s[0], v.filter(o => o[1] === s[1]).length > 1 ? s[0] : s[1]])        // two alike: by connector
    }
    property string screenPick: ""       // shown at once, until the helper says it back
    Connections { target: set.orbit; function onPrimaryChanged() { set.screenPick = "" } }
    readonly property string screenNow: {
        if (screenPick !== "") return screenPick
        if (!orbit) return ""
        if (orbit.primary !== "") return orbit.primary
        const c = ((orbit.copies && orbit.copies.all) || []).find(c => c[1] === 0)               // Plasma's own
        return c && c[3] ? c[3] : screens.length ? screens[0][0] : ""
    }
    onOnChanged: if (on && orbit) orbit.readPanels()
    property bool fromTop: menu ? menu.fromTop : false

    // the user's own colour: picked where the font is, seen everywhere at once, kept as the pointer lets go
    property bool picking: false
    property real pickE: picking ? 1 : 0
    Behavior on pickE { NumberAnimation { duration: 260 * (set.menu ? set.menu.ds : 1); easing.type: Easing.InOutCubic } }
    readonly property bool ownColor: !!orbit && orbit.schemePick !== "" && orbit.schemes.indexOf(orbit.schemePick) < 0
    function pick(on) { if (on) picker.from(orbit.scheme.on); picking = on }
    function toggle(i) { picking = false; note = ""; openIdx = openIdx === i ? -1 : i }
    function reset() { openIdx = -1; picking = false; note = ""; copyText = "Copy diagnostics" }

    // ---------------------------------------------------------------- the plate
    Rectangle {
        id: plate
        width: parent.width
        height: Math.max(set.plateH, menu ? menu.cardShownH : 0)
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
            Head { idx: 0; icon: "palette"; title: "Appearance"; sub: set.note !== "" ? set.note : set.fontLine(); bad: set.note !== "" }
            DropDown { id: wrap0; idx: 0; body: fontBody }
            Head { idx: 1; icon: "dock_to_bottom"; title: "Position"; visible: set.canPlace
                   sub: set.desk === "gnome" ? (set.spots.find(s => s[0] === set.orbit.topBarPlace) || set.spots[2])[1] : set.panelsLine() }
            DropDown { id: wrap1; idx: 1; visible: set.canPlace; body: placeBody }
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
                    RollText { x: 84; width: parent.width - 92; running: set.on; edgeColor: set.c("cCard", "#1c1b1f"); text: modelData[1]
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
                    Swap { anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10; want: set.copyText }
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
        Label { text: set.tr("Color scheme") }
        Option {
            width: parent.width; height: 32
            key: ""; label: set.tr("Same as the system")
            chosen: !!set.orbit && set.orbit.schemePick === "" && !set.picking
            onPicked: { set.picking = false; set.orbit.setScheme("") }
        }
        // eight, and the user's own
        Row {
            topPadding: 4
            Repeater {
                model: set.orbit ? set.orbit.schemes.concat(["own"]) : []
                Item {
                    id: dot
                    required property string modelData
                    readonly property bool own: modelData === "own"
                    readonly property bool chosen: own ? set.picking || set.ownColor : !set.picking && set.orbit.schemePick === modelData
                    width: (set.innerW - 8) / 9; height: 32
                    Rectangle { anchors.centerIn: parent; width: 30; height: 30; radius: 15; color: "transparent"; border.width: 2; border.color: dot.chosen ? set.c("cTextOff", "#e6e1e5") : "transparent" }
                    Item {
                        anchors.centerIn: parent; width: 20; height: 20
                        scale: dotM.containsMouse && !dot.chosen ? 1.12 : 1
                        Behavior on scale { NumberAnimation { duration: 140 * (set.menu ? set.menu.ds : 1); easing.type: Easing.InOutCubic } }
                        Rectangle { visible: !dot.own; anchors.fill: parent; radius: 10; color: dot.own ? "transparent" : dot.modelData }
                        Canvas {
                            visible: dot.own; anchors.fill: parent; renderStrategy: Canvas.Immediate
                            onPaint: {
                                const g = getContext("2d"), w = g.createConicalGradient(width / 2, height / 2, 0)
                                g.reset()
                                for (let i = 0; i <= 12; i++) w.addColorStop(i / 12, Qt.hsva((i % 12) / 12, 0.62, 1, 1).toString())
                                g.fillStyle = w; g.beginPath(); g.arc(width / 2, height / 2, width / 2, 0, 2 * Math.PI); g.fill()
                            }
                            Component.onCompleted: requestPaint()
                        }
                        Rectangle { visible: dot.own && set.ownColor; anchors.centerIn: parent; width: 12; height: 12; radius: 6; color: set.ownColor ? set.orbit.schemePick : "transparent"; border.width: 1.5; border.color: "#2b2930" }
                    }
                    MouseArea { id: dotM; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                onClicked: { if (dot.own) set.pick(!set.picking); else { set.picking = false; set.orbit.setScheme(dot.modelData) } } }
                }
            }
        }
        // under them the font, or in its place the picker: the pane stays as tall as it is
        Item {
        width: parent.width; height: fontPart.height
        Picker { id: picker; width: parent.width; height: parent.height; opacity: set.pickE; visible: opacity > 0.01; enabled: set.picking }
        Column {
        id: fontPart
        width: parent.width
        opacity: 1 - set.pickE; visible: opacity > 0.01 || !set.picking; enabled: !set.picking
        Label { text: set.tr("Font") }
        Grid {
            columns: 2
            Repeater {
                model: set.fontChoices()
                Option {
                    required property string modelData
                    width: (set.innerW - 8) / 2; height: 32
                    key: modelData; label: modelData; family: modelData
                    chosen: set.orbit && set.orbit.uiFont === modelData
                    onPicked: set.orbit.setFont(modelData, -1)
                }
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
        }
    }
    // Position: Plasma's own panel edit mode moves it; in GNOME's top bar it goes where it is told
    Column {
        id: placeBody
        parent: wrap1.inner
        width: set.innerW - 8
        Repeater {
            model: set.desk === "gnome" ? set.spots : []
            Option {
                required property var modelData
                width: parent.width; height: 32
                key: modelData[0]; label: set.tr(modelData[1])
                chosen: set.orbit && set.orbit.topBarPlace === key
                onPicked: set.orbit.setTopBarPlace(key)
            }
        }
        // one copy on show, on the primary screen or the next one free; off: which panels, when there is more than one
        Switch {
            visible: set.desk === "plasma" && (set.smart || set.panelInfo.screens > 1)
            title: "Smart"
            on: set.smart
            onFlipped: v => set.orbit.setSmart(v)
        }
        SmartRow {
            on: !set.smart && set.panelModes.length > 0
            sub: set.orbit && set.orbit.panelsPick !== "" ? "Applying\u2026" : "Panels"
            choices: set.panelModes; now: set.panelsNow; other: set.placeName
            onPicked: k => set.orbit.pickPanels(k)
        }
        SmartRow {
            on: set.smart && set.smartEdges.length > 1
            sub: "Panel"
            choices: set.smartEdges; now: set.smartEdge
            onPicked: k => set.orbit.pickPanels("smart-" + k)
        }
        SmartRow {
            on: set.smart && set.screens.length > 1
            sub: "Primary screen"
            choices: set.screens; now: set.screenNow
            onPicked: k => { set.screenPick = k; set.orbit.hubSet("screen", k) }
        }
        // where in the panel, with Smart or without
        SmartRow {
            on: set.placeNames.length > 1
            sub: set.orbit && set.orbit.placePick !== "" ? "Applying\u2026" : "Placement"
            choices: set.placeNames; now: set.orbit ? set.orbit.placePick || set.orbit.spot.now : ""; other: "Manual"
            onPicked: k => set.orbit.pickPlace(k)
        }
        Item {
            visible: set.desk === "plasma"
            width: parent.width; height: 46
            Action { x: 4; anchors.verticalCenter: parent.verticalCenter
                     width: parent.width - 8; height: 34; text: "Edit manually"; onClicked: { set.orbit.panelEditMode(); set.menu.close() } }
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
            desc: !dualRow.d.wants ? "Sharing with Windows is off" : dualRow.d.windowsOff ? "Sharing was switched off on Windows" : "Connected to Windows"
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
        if (dev.updates === undefined || dev.updates.length)
            v.push(["appUpdates", "App updates", tr("Checks {0} every hour").replace("{0}", (dev.updates || ["dnf", "Flatpak"]).join(" \u00B7 "))])
        if (dev.manyDesktops) v.push(["syncDesktops", "Sync menus between desktops", dev.desktops.join(" \u00B7 ")])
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
    // a text that changes as the others do: the old one out upwards, the new one in from below
    component Swap: Item {
        id: sw
        property string want: ""
        property string cur: ""
        readonly property real ds: set.menu ? set.menu.ds : 1
        clip: true
        Component.onCompleted: cur = want
        onWantChanged: go()
        function go() {
            if (swapA.running || cur === want) return
            if (ds === 0 || !set.on) cur = want; else swapA.start()
        }
        Text {
            id: swT
            property real off: 0
            y: off; width: parent.width; height: parent.height
            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
            fontSizeMode: Text.HorizontalFit; minimumPixelSize: 9
            text: set.tr(sw.cur); font.family: set.c("textFont", ""); font.pixelSize: 13; font.weight: Font.DemiBold; color: set.c("cTextOff", "#e6e1e5")
        }
        SequentialAnimation {
            id: swapA
            onFinished: sw.go()
            ParallelAnimation {
                NumberAnimation { target: swT; property: "off"; to: -8; duration: 220 * sw.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: swT; property: "opacity"; to: 0; duration: 220 * sw.ds; easing.type: Easing.InOutCubic }
            }
            ScriptAction { script: { sw.cur = sw.want; swT.off = 8 } }
            ParallelAnimation {
                NumberAnimation { target: swT; property: "off"; to: 0; duration: 240 * sw.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: swT; property: "opacity"; to: 1; duration: 240 * sw.ds; easing.type: Easing.InOutCubic }
            }
        }
    }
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
                RollText { width: parent.width; running: set.on; edgeColor: hm.containsMouse ? "#35323b" : set.c("cTileOff", "#2b2930"); text: set.tr(hd.sub); font.family: set.c("textFont", ""); font.pixelSize: 12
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
    component Picker: Item {
        id: pk
        property real hue: 0
        property real sat: 0.5
        property real val: 1
        readonly property real low: 0.4       // the darkest: darker ones would only be made lighter again
        readonly property string now: Qt.hsva(hue, sat, val, 1).toString()
        function from(c) {
            c = Qt.color(c)
            if (c.hsvHue >= 0) hue = Math.min(0.9999, c.hsvHue)
            sat = c.hsvSaturation; val = Math.max(low, c.hsvValue)
            hex.text = c.toString().toUpperCase()
        }
        function show() { hex.text = now.toUpperCase(); set.orbit.schemeTry = now }
        function keep() { if (set.orbit.schemeTry === "") return; set.orbit.setScheme(set.orbit.schemeTry); set.orbit.schemeTry = "" }
        onEnabledChanged: if (!enabled && set.orbit) keep()
        Rectangle {
            id: field
            x: 6; y: 12; width: parent.width - 12; height: parent.height - 12 - 12 - 22 - 12 - 32
            radius: 14; color: Qt.hsva(pk.hue, 1, 1, 1)
            Rectangle { anchors.fill: parent; radius: 14; gradient: Gradient { orientation: Gradient.Horizontal
                GradientStop { position: 0; color: "#ffffffff" } GradientStop { position: 1; color: "#00ffffff" } } }
            Rectangle { anchors.fill: parent; radius: 14; gradient: Gradient {
                GradientStop { position: 0; color: "#00000000" } GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 1 - pk.low) } } }
            Rectangle {
                x: 2 + pk.sat * (field.width - 24); y: 2 + (1 - pk.val) / (1 - pk.low) * (field.height - 24)
                width: 20; height: 20; radius: 10; color: pk.now; border.width: 2.5; border.color: "#1b1b1f"
            }
            MouseArea {
                anchors.fill: parent; preventStealing: true; cursorShape: Qt.PointingHandCursor
                function at(m) {
                    pk.sat = Math.max(0, Math.min(1, (m.x - 12) / (field.width - 24)))
                    pk.val = 1 - (1 - pk.low) * Math.max(0, Math.min(1, (m.y - 12) / (field.height - 24)))
                    pk.show()
                }
                onPressed: m => at(m)
                onPositionChanged: m => at(m)
                onReleased: pk.keep()
                onCanceled: pk.keep()
            }
        }
        Rectangle {
            id: strip
            x: 6; anchors.top: field.bottom; anchors.topMargin: 12; width: field.width; height: 22; radius: 11
            gradient: Gradient { orientation: Gradient.Horizontal
                GradientStop { position: 0 / 6; color: "#ff0000" } GradientStop { position: 1 / 6; color: "#ffff00" } GradientStop { position: 2 / 6; color: "#00ff00" }
                GradientStop { position: 3 / 6; color: "#00ffff" } GradientStop { position: 4 / 6; color: "#0000ff" } GradientStop { position: 5 / 6; color: "#ff00ff" }
                GradientStop { position: 1; color: "#ff0000" } }
            Rectangle { x: 1 + pk.hue * (strip.width - 22); y: 1; width: 20; height: 20; radius: 10; color: Qt.hsva(pk.hue, 1, 1, 1); border.width: 2.5; border.color: "#1b1b1f" }
            MouseArea {
                anchors.fill: parent; preventStealing: true; cursorShape: Qt.PointingHandCursor
                function at(m) { pk.hue = Math.max(0, Math.min(0.9999, (m.x - 11) / (strip.width - 22))); if (pk.sat < 0.02) pk.sat = 0.6; pk.show() }
                onPressed: m => at(m)
                onPositionChanged: m => at(m)
                onReleased: pk.keep()
                onCanceled: pk.keep()
            }
        }
        Row {
            anchors.bottom: parent.bottom; spacing: 6
            Rectangle {
                width: (set.innerW - 14) / 2; height: 32; radius: 16; color: "#1c1b1f"
                TextInput {
                    id: hex
                    anchors.fill: parent; anchors.leftMargin: 14; anchors.rightMargin: 14
                    verticalAlignment: TextInput.AlignVCenter; clip: true; maximumLength: 7; selectByMouse: true
                    validator: RegularExpressionValidator { regularExpression: /#?[0-9A-Fa-f]{0,6}/ }
                    font.family: set.c("textFont", ""); font.pixelSize: 13; font.weight: Font.Medium
                    color: set.c("cTextOff", "#e6e1e5"); selectionColor: "#6f5aa8"
                    onTextEdited: {
                        const t = text.replace("#", "")
                        if (t.length !== 6) return
                        const c = Qt.color("#" + t)
                        if (c.hsvHue >= 0) pk.hue = Math.min(0.9999, c.hsvHue)
                        pk.sat = c.hsvSaturation; pk.val = Math.max(pk.low, c.hsvValue)
                        set.orbit.setScheme(("#" + t).toLowerCase())
                    }
                    onAccepted: set.picking = false
                }
            }
            Action { width: (set.innerW - 14) / 2; text: "Done"; onClicked: set.picking = false }
        }
    }
    component Label: Text {
        leftPadding: 14; topPadding: 8; bottomPadding: 6
        font.family: set.c("textFont", ""); font.pixelSize: 12; color: set.c("cSubOff", "#cac4d0")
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
    // a choice with arrows either side; a swipe over it steps too, once per gesture (as the menu's pills)
    component Stepper: Rectangle {
        id: st
        property string title: ""
        property string sub: ""
        property bool canPrev: true
        property bool canNext: true
        signal step(int d)
        function go(d) { if (d < 0 ? canPrev : canNext) step(d) }
        height: 52; radius: 26
        color: "#3a3740"
        Repeater {
            model: 2
            Rectangle {
                required property int index
                readonly property bool can: index === 0 ? st.canPrev : st.canNext
                x: index === 0 ? 8 : st.width - 44; y: 8; width: 36; height: 36; radius: 18
                scale: arrowM.pressed && can ? 0.92 : 1
                Behavior on scale { NumberAnimation { duration: 140 * (set.menu ? set.menu.ds : 1); easing.type: Easing.InOutCubic } }
                Behavior on color { ColorAnimation { duration: 140 * (set.menu ? set.menu.ds : 1) } }
                color: arrowM.containsMouse && can ? "#24ffffff" : "#10ffffff"
                opacity: can ? 1 : 0.3
                Behavior on opacity { NumberAnimation { duration: 200 * (set.menu ? set.menu.ds : 1) } }
                Text { anchors.centerIn: parent; text: index === 0 ? "chevron_left" : "chevron_right"; font.family: set.c("iconFont", ""); font.pixelSize: 18; color: set.c("cTextOff", "#e6e1e5") }
                MouseArea { id: arrowM; anchors.fill: parent; hoverEnabled: true; cursorShape: parent.can ? Qt.PointingHandCursor : Qt.ArrowCursor; onClicked: st.go(index === 0 ? -1 : 1) }
            }
        }
        // the words slide out the way the arrow points and the new ones come in from the other side (the menu's pills)
        property int idx: 0
        property int lastIdx: 0
        property int dir: 1
        property string shownTitle: ""
        property string shownSub: ""
        property real mx: 0
        property real mo: 1
        onIdxChanged: { dir = idx >= lastIdx ? 1 : -1; lastIdx = idx }
        onTitleChanged: Qt.callLater(slide)      // once idx has followed too: it gives the direction
        onSubChanged: if (!slideA.running && shownTitle === title) subA.restart()
        Component.onCompleted: { shownTitle = title; shownSub = sub; lastIdx = idx }
        function slide() { if (set.on && set.openIdx === 1) { if (!slideA.running) slideA.restart() } else { shownTitle = title; shownSub = sub } }
        SequentialAnimation {
            id: slideA
            readonly property real ds: set.menu ? set.menu.ds : 1
            ParallelAnimation {
                NumberAnimation { target: st; property: "mo"; to: 0; duration: 220 * slideA.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: st; property: "mx"; to: -18 * st.dir; duration: 220 * slideA.ds; easing.type: Easing.InOutCubic }
            }
            ScriptAction { script: { st.shownTitle = st.title; st.shownSub = st.sub; st.mx = 18 * st.dir } }
            ParallelAnimation {
                NumberAnimation { target: st; property: "mo"; to: 1; duration: 240 * slideA.ds; easing.type: Easing.InOutCubic }
                NumberAnimation { target: st; property: "mx"; to: 0; duration: 240 * slideA.ds; easing.type: Easing.InOutCubic }
            }
            onFinished: if (st.shownTitle !== st.title) slideA.restart(); else if (st.shownSub !== st.sub) subA.restart()
        }
        SequentialAnimation {
            id: subA
            NumberAnimation { target: subT; property: "opacity"; to: 0; duration: 160 * slideA.ds; easing.type: Easing.InOutCubic }
            ScriptAction { script: st.shownSub = st.sub }
            NumberAnimation { target: subT; property: "opacity"; to: 1; duration: 200 * slideA.ds; easing.type: Easing.InOutCubic }
        }
        Item {
            x: 52 + st.mx; width: parent.width - 104; height: parent.height; opacity: st.mo
            Text { y: 8; width: parent.width; horizontalAlignment: Text.AlignHCenter; fontSizeMode: Text.HorizontalFit; minimumPixelSize: 9
                   text: set.tr(st.shownTitle); font.family: set.c("textFont", ""); font.pixelSize: 14; font.weight: Font.DemiBold; color: set.c("cTextOff", "#e6e1e5") }
            Text { id: subT; y: 28; width: parent.width; horizontalAlignment: Text.AlignHCenter; fontSizeMode: Text.HorizontalFit; minimumPixelSize: 8
                   text: set.tr(st.shownSub); font.family: set.c("textFont", ""); font.pixelSize: 11; color: set.c("cSubOff", "#cac4d0") }
        }
        WheelHandler {
            id: swipe
            property real sum: 0
            property bool spent: false
            orientation: Qt.Horizontal
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: ev => {
                quiet.restart()
                if (spent || Math.abs(ev.angleDelta.y) > Math.abs(ev.angleDelta.x)) return
                sum += ev.angleDelta.x * (ev.inverted ? -1 : 1)
                if (Math.abs(sum) >= 90) { st.go(sum > 0 ? -1 : 1); spent = true; sum = 0 }
            }
            readonly property Timer quiet: Timer { interval: 200; onTriggered: { swipe.spent = false; swipe.sum = 0 } }
        }
    }
    // one of Position's pills: folds open when it applies
    component SmartRow: Item {
        id: sr
        property bool on: false
        property string sub: ""
        property var choices: []
        property string now: ""
        property string other: ""           // what to call a choice that isn't in the list
        signal picked(string k)
        readonly property int at: choices.findIndex(c => c[0] === now)
        property real e: on ? 1 : 0
        Behavior on e { NumberAnimation { duration: 260 * (set.menu ? set.menu.ds : 1); easing.type: Easing.InOutCubic } }
        visible: set.desk === "plasma" && e > 0
        width: set.innerW - 8; height: 56 * e; opacity: e; clip: true
        Stepper {
            x: 4; y: 0; width: parent.width - 8
            title: sr.choices[sr.at] ? sr.choices[sr.at][1] : sr.other
            sub: sr.sub; idx: sr.at
            canPrev: sr.at > 0
            canNext: sr.at < sr.choices.length - 1
            onStep: d => sr.picked(sr.choices[sr.at + d][0])
        }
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
            Text { width: parent.width; fontSizeMode: Text.HorizontalFit; minimumPixelSize: 9; text: set.tr(sw.title); font.family: set.c("textFont", ""); font.pixelSize: 13; font.weight: Font.DemiBold; color: set.c("cTextOff", "#e6e1e5") }
            RollText { visible: sw.desc !== ""; width: parent.width; running: set.on; edgeColor: set.c("cTileOff", "#2b2930"); text: set.tr(sw.desc); font.family: set.c("textFont", ""); font.pixelSize: 11; color: set.c("cSubOff", "#cac4d0") }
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

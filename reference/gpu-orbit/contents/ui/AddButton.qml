import QtQuick
import QtQuick.Dialogs

// "Add your own": a pill at the foot of the pad that grows into a form of two pages, inside the pad: what the button is like, then
// its script. The pad keeps its size; the hidden items above scroll in what is left (OrbitMenu follows boxH). Scripts are picked,
// read, kept and run by the helper (scripts.py). While one of the user's own buttons is dragged, or for 6 s after a right click on
// it in the pad, the pill is a trash can.
Item {
    id: add
    property var menu
    readonly property var orbit: menu ? menu.orbit : null
    readonly property real ds: menu ? menu.ds : 1
    readonly property var own: orbit && orbit.scripts ? orbit.scripts : null         // {most, items, icons}; null: no helper
    readonly property bool can: !!own && own.items.length < own.most

    // ---- what is being made
    property bool open: false
    property string phase: ""            // "" | pick (a file window is open) | approve (the system asks) | done
    property int step: 0
    property string bid: ""              // "" a new one
    property string icon: "terminal"
    property string tone: ""
    property bool admin: false
    property bool ask: false
    property bool look: false            // icons and colours are out
    property bool sure: false
    property string file: ""
    property string script: ""
    property string error: ""
    property bool refused: false         // the system said no: the button says so for a while,
    property bool again: false           // then offers another try
    property string iconError: ""
    readonly property bool form: open && phase !== "approve" && phase !== "done"
    readonly property bool said: phase === "approve" || phase === "done"

    readonly property var signs: ["terminal", "close", "language", "bolt", "play_arrow", "refresh", "delete", "folder",
                                  "sports_esports", "videocam", "music_note", "volume_up", "power_settings_new", "wifi", "bluetooth", "desktop_windows"]
    readonly property var tones: ["", "none", "#d0bcff", "#f2f4f7", "#f5d361", "#b5dc5a", "#5fdcec", "#ff5c60"]
    readonly property var pics: own ? Object.keys(own.icons) : []
    readonly property color ink: menu ? menu.cInk : "#1b1b1f"
    readonly property color cBtn: "#3a3740"
    readonly property color cBtnOver: "#4c4854"
    function tr(s) { return menu ? menu.tr(s) : s }
    function picOf(k, tint) { const p = own && own.icons[k]; return p ? p[tint] : "" }
    function send(q, done) { orbit.scriptAsk(q, a => { if (add && done) done(a) }) }

    // ---- one movement (320 ms) for everything: the box, the page, the icons, and the list above as far as it has to make way. Targets
    // that change together start together. What is inside goes in whole pixels of the screen, or what stands still would tremble
    readonly property real lookH: 10 + Math.ceil((signs.length + pics.length + 1) / 8) * 38 + 46 + 24
    readonly property real pad: 10
    readonly property real tContent: Math.min(room, 2 * pad + (step === 0 ? oneTop.height + oneRest.height + (look ? lookH : 0) + oneFoot.height : two.height))
    readonly property real tBox: form ? tContent : 32
    readonly property real room: menu ? menu.padRoom : 400                                     // the tallest it may be
    readonly property real baseH: 2 * pad + oneTop.height + 104 + oneFoot.height               // as it opens (the two switches: 104)
    readonly property real mostH: Math.max(baseH + lookH + 26, 380)                            // with everything out
    property var from: ({ box: 32, content: 32, turn: 0, look: 0, e: 0 })
    property var to: from
    property real mv: 1
    function at(k) { return from[k] + (to[k] - from[k]) * mv }
    function whole(v) { const r = Screen.devicePixelRatio || 1; return Math.round(v * r) / r }
    readonly property real boxH: at("box")
    readonly property real contentH: whole(at("content"))
    readonly property real turn: at("turn")
    readonly property real lookE: at("look")
    readonly property real e: at("e")
    // by the clock, from the first frame on: with two screens of different speeds Qt's own animations catch up in a jump half-way
    FrameAnimation {
        id: mover
        property real t0: 0
        onTriggered: {
            const now = Date.now()
            if (!t0) t0 = now
            const u = Math.min(1, (now - t0) / 320)
            add.mv = u < 0.5 ? 2 * u * u : 1 - 2 * (1 - u) * (1 - u)
            if (u === 1) stop()
        }
    }
    readonly property alias moving: mover.running
    property var list: [0, 0]            // where the list is scrolled to, before and after
    onMvChanged: if (moving) menu.padScroll = list[0] + (list[1] - list[0]) * mv
    function glide() {
        const now = { box: at("box"), content: at("content"), turn: at("turn"), look: at("look"), e: at("e") }
        const next = { box: tBox, content: tContent, turn: step, look: look ? 1 : 0, e: form ? 1 : 0 }
        if (!form) { next.content = now.content; next.turn = now.turn; next.look = now.look }          // closing, it keeps its page and just fades
        else if (now.e === 0) { now.content = next.content; now.turn = next.turn; now.look = next.look }     // opening, it is there already
        if (["box", "content", "turn", "look", "e"].every(k => next[k] === to[k])) return
        mover.stop()
        const still = ds === 0 || !menu || !menu.editing || !menu.visible
        from = still ? next : now; to = next
        menu.padGoal = Math.min(menu.padGoal, menu.padMaxAt(next.box))
        list = [menu.padScroll, menu.padGoal]
        mv = still ? 1 : 0
        if (!still) { mover.t0 = 0; mover.start() }
    }
    onTBoxChanged: Qt.callLater(glide)
    onTContentChanged: Qt.callLater(glide)
    onStepChanged: Qt.callLater(glide)
    onLookChanged: Qt.callLater(glide)
    onFormChanged: Qt.callLater(glide)
    // drawn once, unseen, as soon as edit mode has come to rest: the first opening doesn't wait for it then
    property bool warm: false
    Timer { interval: 500; running: !!add.menu && add.menu.editing && !add.warm; onTriggered: add.warm = true }

    function close() { open = false; phase = ""; sure = false; doneT.stop() }      // (what was in it stays till the next one: it fades out)
    function reset() {
        open = false; phase = ""; step = 0; bid = ""; icon = "terminal"; tone = ""; admin = false; ask = false
        look = false; sure = false; file = ""; script = ""; error = ""; iconError = ""; nameIn.text = ""
        refused = false; again = false; refusedT.stop(); doneT.stop()
    }
    function start(id) {
        if (phase === "approve" || !own) return
        reset()
        if (id) {
            const b = own.items.find(x => x.id === id)
            if (!b) return
            bid = id; icon = b.icon; tone = b.color; admin = b.admin; ask = b.ask; nameIn.text = b.name
            send({ "do": "load", id: id }, a => { if (add.bid === id) add.took(a) })
        } else if (!can) return
        trash = ""
        open = true
        nameIn.forceActiveFocus()
    }
    function took(a) { error = a.error || ""; if (!a.error) { file = a.file; script = a.text } }
    function go(n) { if (open && phase === "") { look = false; sure = false; iconError = ""; step = n; if (n === 0) nameIn.forceActiveFocus(); else two.forceActiveFocus() } }
    // The menu closes for a file window or the system's question (they take the focus) and comes back with the answer
    function back() {
        menu.comeBack()
    }
    function browse(picture) {
        if (phase !== "" || !orbit) return
        if (orbit.device && orbit.device.sim) {            // a simulated laptop has a script of its own
            if (!picture) send({ "do": "pick", file: "", admin: admin }, took)
            return
        }
        phase = "pick"
        const d = picture ? iconDialog : fileDialog
        d.open()
        menu.close()
    }
    function save() {
        if (phase !== "" || file === "") return
        error = ""; refused = false; refusedT.stop()
        if (admin) { phase = "approve"; menu.stayTill = Date.now() + 1500; orbit.askingAdmin() }      // long enough to read how to sign in
        send({ "do": "save", id: bid, icon: icon, color: tone, admin: admin, ask: ask, name: nameIn.text }, a => {
            const no = a.error === "Authentication failed"
            add.error = no ? "" : a.error || ""
            add.refused = no; add.again = no
            if (no) refusedT.restart()
            add.phase = a.error ? "" : "done"
            add.step = 1
            if (add.admin || !menu.visible) add.back()
            if (!a.error) doneT.restart()
        })
    }
    // what the pill says: it keeps saying it while it fades
    property string saying: ""
    property string sayingIcon: ""
    onPhaseChanged: {
        if (phase === "approve") { const w = menu.signIn(); sayingIcon = w[0]; saying = w[1] }
        else if (phase === "done") { sayingIcon = "check"; saying = bid === "" ? "Added" : "Saved" }
    }
    Binding { target: add.orbit; property: "adminAuth"; value: add.phase === "approve"; when: !!add.orbit }
    Timer { id: refusedT; interval: 3000; onTriggered: add.refused = false }
    Timer { id: doneT; interval: 1400; onTriggered: add.close() }
    FileDialog {
        id: fileDialog
        title: add.tr("Choose a script")
        nameFilters: add.admin ? ["*.sh *.bash *.py (*.sh *.bash *.py)", "* (*)"] : ["*.sh *.bash *.py *.desktop *.AppImage (*.sh *.bash *.py *.desktop *.AppImage)", "* (*)"]
        onAccepted: add.send({ "do": "pick", file: selectedFile.toString(), admin: add.admin }, a => { add.phase = ""; add.step = 1; add.took(a); add.back() })
        onRejected: { add.phase = ""; add.step = 1; add.back() }
    }
    FileDialog {
        id: iconDialog
        nameFilters: ["*.png *.svg *.jpg *.webp *.ico (*.png *.svg *.jpg *.jpeg *.webp *.ico *.bmp *.gif)"]
        onAccepted: add.send({ "do": "icon", file: selectedFile.toString() }, a => {
            add.phase = ""; add.step = 0; add.look = true; add.iconError = a.error || ""
            if (a.icon) add.icon = a.icon
            add.back()
        })
        onRejected: { add.phase = ""; add.back() }
    }

    // ---- the trash can
    property string trash: ""            // the button that a right click offered
    property bool dragOver: false        // one is held over the pill
    readonly property bool dragging: !!menu && menu.dragKey !== "" && canTrash(menu.dragKey)
    readonly property bool bin: !form && phase === "" && (dragging || trash !== "")
    function canTrash(key) {
        const b = key.indexOf("s:") === 0 && own ? own.items.find(x => "s:" + x.id === key) : null
        return !!b && b.phase !== "run"
    }
    function arm(key) { trash = canTrash(key) && !form ? key : ""; if (trash) trashT.restart() }
    function remove(key) {
        if (!canTrash(key)) return
        trash = ""
        send({ "do": "remove", id: key.slice(2) })
        menu.dropKey(key)
    }
    Timer { id: trashT; interval: 6000; onTriggered: add.trash = "" }

    Keys.onEscapePressed: { if (form) { if (step === 1) go(0); else close() } else if (menu) menu.setEditing(false) }

    // ---------------------------------------------------------------- the pill
    Rectangle {
        id: pill
        anchors.bottom: parent.bottom
        width: parent.width; height: add.boxH; radius: 16 + 6 * add.e
        border.width: 1; border.color: Qt.rgba(1, 1, 1, 0.14 * add.e)
        clip: true
        MouseArea { anchors.fill: parent; enabled: add.form; hoverEnabled: true; onClicked: add.sure = false; onWheel: w => w.accepted = true }
        readonly property bool hot: add.dragging ? add.dragOver : pillM.containsMouse
        color: add.form ? add.menu.cTileOff : add.phase === "approve" ? add.orbit.cBurnt : add.phase === "done" ? add.orbit.cSilent
             : add.bin ? (hot ? "#ff5c60" : "#55333a") : pillM.containsMouse && add.can ? add.cBtn : add.menu.cTileOff
        Behavior on color { ColorAnimation { duration: 160 * add.ds } }
        Item {
          width: parent.width; height: 32; anchors.bottom: parent.bottom
          opacity: Math.max(0, 1 - add.e / 0.45)
          visible: opacity > 0
        Item {
            anchors.fill: parent
            opacity: add.said || add.bin ? 0 : add.can ? 1 : 0.38
            Behavior on opacity { NumberAnimation { duration: 180 * add.ds } }
            Text { x: 13; anchors.verticalCenter: parent.verticalCenter; text: "add"; font.family: add.menu.iconFont; font.pixelSize: 17; color: add.menu.cTextOff }
            Text { x: 38; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 72; elide: Text.ElideRight; text: add.tr("Add your own")
                   font.family: add.menu.textFont; font.pixelSize: 13; font.weight: Font.DemiBold; color: add.menu.cTextOff }
            Text { anchors.right: parent.right; anchors.rightMargin: 13; anchors.verticalCenter: parent.verticalCenter; text: "keyboard_arrow_up"; font.family: add.menu.iconFont; font.pixelSize: 16; color: add.menu.cSubOff }
        }
        Row {
            anchors.centerIn: parent; spacing: 8
            opacity: add.bin ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 180 * add.ds } }
            Text { text: "delete"; anchors.verticalCenter: parent.verticalCenter; font.family: add.menu.iconFont; font.pixelSize: 16; color: pill.hot ? add.ink : "#ff8a83" }
            Text { text: add.tr("Remove"); anchors.verticalCenter: parent.verticalCenter; font.family: add.menu.textFont; font.pixelSize: 13; font.weight: Font.DemiBold; color: pill.hot ? add.ink : "#ff8a83" }
        }
        Row {
            anchors.centerIn: parent; spacing: 8
            opacity: add.said ? sayOp : 0
            property real sayOp: 1
            Text { text: add.sayingIcon; anchors.verticalCenter: parent.verticalCenter; font.family: add.menu.iconFont; font.pixelSize: 17; color: add.ink }
            Text { text: add.tr(add.saying); anchors.verticalCenter: parent.verticalCenter; font.family: add.menu.textFont; font.pixelSize: 13; font.weight: Font.DemiBold; color: add.ink }
            SequentialAnimation on sayOp {
                running: add.phase === "approve" && add.ds > 0; loops: Animation.Infinite
                NumberAnimation { to: 0.4; duration: 560; easing.type: Easing.InOutSine }
                NumberAnimation { to: 1; duration: 560; easing.type: Easing.InOutSine }
            }
        }
        }
        MouseArea {
            id: pillM
            anchors.bottom: parent.bottom; width: parent.width; height: 32; hoverEnabled: true
            enabled: !add.said && !add.form; visible: enabled
            cursorShape: add.can || add.bin ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: { if (add.bin) add.remove(add.trash); else add.start("") }
        }
        // ---- the form, standing at the foot of the box while the box grows round it
        Item {
            id: box
            anchors.bottom: parent.bottom
            width: parent.width; height: add.contentH
            visible: add.e > 0 || add.warm
            enabled: add.form
            opacity: Math.max(0.004, Math.min(1, (add.e - 0.4) / 0.6))
            // ---- what it is like: name and switches, with the icons and colours opening between them. Too much for the pad: that part scrolls
            Item {
                id: one
                x: add.pad - add.width * add.turn; y: add.pad
                width: add.width - 2 * add.pad; height: parent.height - 2 * add.pad
                readonly property real w: width
                opacity: Math.max(0.004, 1 - 1.7 * add.turn); enabled: add.step === 0
                Column {
                    id: oneTop
                    width: parent.width
                Item {
                    width: one.w; height: 38
                    Text { x: 6; y: 4; width: parent.width - 44; elide: Text.ElideRight; text: add.bid === "" ? add.tr("Add your own") : nameIn.text
                           font.family: add.menu.textFont; font.pixelSize: 15; font.weight: Font.DemiBold; color: add.menu.cTextOff }
                    Btn { anchors.right: parent.right; width: 28; height: 28; sign: "close"; size: 16; onTapped: add.close() }
                }
                Item {
                    width: one.w; height: 44
                    Rectangle {
                        width: 44; height: 44; radius: 22
                        color: add.tone === "" ? add.menu.cTileOn : add.tone === "none" ? add.cBtn : add.tone
                        opacity: roundM.containsMouse ? 0.86 : 1
                        Behavior on opacity { NumberAnimation { duration: 140 * add.ds } }
                        Sign { anchors.fill: parent; icon: add.icon; tint: add.tone === "" ? "on" : add.tone === "none" ? "off" : "ink"; size: 20 }
                        MouseArea { id: roundM; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: { add.look = !add.look; add.iconError = "" } }
                    }
                    Rectangle {
                        x: 52; width: parent.width - 52; height: 44; radius: 22; color: "#1c1b1f"
                        TextInput {
                            id: nameIn
                            anchors.fill: parent; anchors.leftMargin: 16; anchors.rightMargin: 16
                            verticalAlignment: TextInput.AlignVCenter; clip: true; maximumLength: 24; selectByMouse: true
                            font.family: add.menu.textFont; font.pixelSize: 14; font.weight: Font.Medium
                            color: add.menu.cTextOff; selectionColor: "#6f5aa8"
                            onAccepted: add.go(1)
                            Text { anchors.fill: parent; verticalAlignment: Text.AlignVCenter; visible: nameIn.text === ""; text: add.tr("Name"); font: nameIn.font; color: "#8d8892" }
                        }
                    }
                }
                }
                Flickable {
                    id: mid
                    y: oneTop.height; width: parent.width; height: Math.max(0, parent.height - oneTop.height - oneFoot.height)
                    clip: true; boundsBehavior: Flickable.StopAtBounds
                    contentHeight: lookBox.height + oneRest.height
                    interactive: contentHeight > height + 1
                    Item {
                        id: lookBox
                        width: parent.width; height: add.whole(add.lookE * add.lookH)
                        clip: true; enabled: add.look
                        opacity: Math.max(0.004, add.lookE)
                    Column {
                        y: 10; width: parent.width
                        Grid {
                            columns: 8
                            Repeater {
                                model: add.signs.concat(add.pics, ["+"])
                                Item {
                                    id: cell
                                    required property string modelData
                                    readonly property bool on: modelData === add.icon
                                    readonly property bool mine: add.pics.indexOf(modelData) >= 0
                                    width: one.w / 8; height: 38
                                    Rectangle {
                                        anchors.centerIn: parent; width: 36; height: 36; radius: 18
                                        color: cell.on ? add.menu.cTileOn : cell.modelData === "+" ? add.cBtn : cellM.containsMouse ? add.cBtn : "transparent"
                                        Sign { anchors.fill: parent; icon: cell.modelData === "+" ? "add" : cell.modelData; tint: cell.on ? "on" : "off"; size: 18 }
                                        MouseArea { id: cellM; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                                    onClicked: { add.iconError = ""; if (cell.modelData === "+") add.browse(true); else add.icon = cell.modelData } }
                                    }
                                    Rectangle {          // on the picked one, if it is the user's and no button has it: away with it
                                        visible: cell.on && cell.mine && !add.own.items.some(b => b.icon === cell.modelData)
                                        x: parent.width / 2 + 6; y: -1; width: 16; height: 16; radius: 8; color: add.cBtnOver
                                        Text { anchors.centerIn: parent; text: "close"; font.family: add.menu.iconFont; font.pixelSize: 11; color: add.menu.cTextOff }
                                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                                    onClicked: { const k = cell.modelData; add.icon = "terminal"; add.send({ "do": "unicon", id: k }) } }
                                    }
                                }
                            }
                        }
                        Item {
                            width: parent.width; height: 46
                            Row {
                                y: 6
                                Repeater {
                                    model: add.tones
                                    Item {
                                        id: dot
                                        required property string modelData
                                        width: one.w / 8; height: 32
                                        Rectangle { anchors.centerIn: parent; width: 32; height: 32; radius: 16; color: "transparent"; border.width: 2; border.color: dot.modelData === add.tone ? add.menu.cTextOff : "transparent" }
                                        Rectangle { anchors.centerIn: parent; width: 22; height: 22; radius: 11; color: dot.modelData === "" ? add.menu.cTileOn : dot.modelData === "none" ? add.cBtnOver : dot.modelData }
                                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: add.tone = dot.modelData }
                                    }
                                }
                            }
                        }
                        Rectangle {
                            id: hue
                            width: parent.width; height: 24; radius: 12
                            readonly property real at: add.pastelAt(add.tone)
                            gradient: Gradient {
                                orientation: Gradient.Horizontal
                                GradientStop { position: 0 / 6; color: add.pastel(0) }
                                GradientStop { position: 1 / 6; color: add.pastel(1 / 6) }
                                GradientStop { position: 2 / 6; color: add.pastel(2 / 6) }
                                GradientStop { position: 3 / 6; color: add.pastel(3 / 6) }
                                GradientStop { position: 4 / 6; color: add.pastel(4 / 6) }
                                GradientStop { position: 5 / 6; color: add.pastel(5 / 6) }
                                GradientStop { position: 1; color: add.pastel(0.999) }
                            }
                            Rectangle { visible: hue.at >= 0; x: 2 + hue.at * (hue.width - 24); y: 2; width: 20; height: 20; radius: 10; color: hue.at >= 0 ? add.tone : "white"; border.width: 2.5; border.color: add.ink }
                            MouseArea {
                                anchors.fill: parent; preventStealing: true; cursorShape: Qt.PointingHandCursor
                                function pick(x) { add.tone = add.pastel(Math.max(0, Math.min(0.996, (x - 12) / (hue.width - 24)))).toString() }
                                onPressed: m => pick(m.x)
                                onPositionChanged: m => pick(m.x)
                            }
                        }
                    }
                    }
                    Column {
                        id: oneRest
                        y: lookBox.height; width: parent.width
                Text { visible: add.iconError !== ""; leftPadding: 6; topPadding: 10; text: add.tr(add.iconError); font.family: add.menu.textFont; font.pixelSize: 12; font.weight: Font.Medium; color: "#ff7a72" }
                Item { width: 1; height: 6 }
                Flip { width: one.w; text: "Run as admin"; on: add.admin; onFlipped: add.admin = !add.admin }
                Flip { width: one.w; text: "Ask before running"; on: add.ask; onFlipped: add.ask = !add.ask }
                Item { width: 1; height: 8 }
                    }
                }
                Rectangle {
                    visible: mid.interactive
                    x: parent.width + 3; width: 3; radius: 1.5; color: "#5a5560"
                    y: mid.y + mid.visibleArea.yPosition * mid.height; height: Math.max(16, mid.visibleArea.heightRatio * mid.height)
                }
                Item {
                    id: oneFoot
                    anchors.bottom: parent.bottom
                    width: parent.width; height: 40
                Row {
                    width: one.w; spacing: 8
                    Btn { id: rm; visible: add.bid !== ""; text: add.sure ? "Confirm?" : "Remove"; live: add.canTrash("s:" + add.bid)
                          onTapped: { if (!add.sure) add.sure = true; else { const k = "s:" + add.bid; add.close(); add.remove(k) } } }
                    Btn { width: one.w - (rm.visible ? rm.width + 8 : 0); main: true; text: add.bid === "" && add.file === "" ? "Choose a script" : "Next"; onTapped: add.go(1) }
                }
                }
            }
            // ---- the script: to be picked, or here to be read
            Column {
                id: two
                x: add.pad + add.width * (1 - add.turn); y: parent.height - add.pad - height
                width: add.width - 2 * add.pad
                readonly property real w: width
                opacity: Math.max(0.004, 1 - 1.7 * (1 - add.turn)); enabled: add.step === 1
                Item {
                    width: two.w; height: 38
                    Btn { width: 28; height: 28; sign: "chevron_left"; size: 18; onTapped: add.go(0) }
                    Text { x: 38; y: 4; width: parent.width - 44; elide: Text.ElideRight; text: nameIn.text || (add.bid === "" ? add.tr("Add your own") : add.file)
                           font.family: add.menu.textFont; font.pixelSize: 15; font.weight: Font.DemiBold; color: add.menu.cTextOff }
                }
                Rectangle {
                    visible: add.file === ""
                    width: two.w; height: 104; radius: 20
                    color: dropM.containsMouse ? add.cBtn : "#1c1b1f"
                    Behavior on color { ColorAnimation { duration: 140 * add.ds } }
                    Column {
                        anchors.centerIn: parent; spacing: 4
                        Text { anchors.horizontalCenter: parent.horizontalCenter; text: "folder_open"; font.family: add.menu.iconFont; font.pixelSize: 22; color: add.menu.cTextOff }
                        Text { anchors.horizontalCenter: parent.horizontalCenter; text: add.tr("Browse"); font.family: add.menu.textFont; font.pixelSize: 13; font.weight: Font.DemiBold; color: add.menu.cTextOff }
                        Text { anchors.horizontalCenter: parent.horizontalCenter; text: add.admin ? ".sh  .py" : ".sh  .py  .desktop  .AppImage"; font.family: add.menu.textFont; font.pixelSize: 12; color: add.menu.cSubOff }
                    }
                    MouseArea { id: dropM; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: add.browse(false) }
                }
                Item {
                    visible: add.file !== ""
                    width: two.w; height: 36
                    Text { x: 6; y: 5; width: parent.width - change.width - 16; elide: Text.ElideMiddle; text: add.file; font.family: add.menu.textFont; font.pixelSize: 13; font.weight: Font.Medium; color: add.menu.cTextOff }
                    Btn { id: change; anchors.right: parent.right; height: 28; size: 12; width: implicitWidth - 12; text: "Change"; onTapped: add.browse(false) }
                }
                Rectangle {
                    visible: add.file !== ""
                    width: two.w; radius: 16; color: "#121114"
                    height: Math.min(190, code.implicitHeight + 20, Math.max(36, add.room - 2 * add.pad - 126 - (add.admin ? 28 : 0) - (add.error !== "" ? 26 : 0)))
                    Flickable {
                        id: read
                        anchors.fill: parent; anchors.margins: 10; anchors.leftMargin: 14; anchors.rightMargin: 14
                        clip: true; contentHeight: code.implicitHeight; boundsBehavior: Flickable.StopAtBounds
                        Text { id: code; width: read.width; text: add.script; textFormat: Text.PlainText; wrapMode: Text.WrapAnywhere; font.family: "monospace"; font.pixelSize: 12; lineHeight: 17; lineHeightMode: Text.FixedHeight; color: "#d9d4dc"
                               onTextChanged: read.contentY = 0 }
                    }
                    Rectangle {
                        visible: read.contentHeight > read.height + 1
                        anchors.right: parent.right; anchors.rightMargin: 5
                        y: 10 + read.visibleArea.yPosition * read.height; width: 3; radius: 1.5
                        height: Math.max(16, read.visibleArea.heightRatio * read.height); color: "#5a5560"
                    }
                }
                Row {
                    visible: add.file !== "" && add.admin
                    leftPadding: 6; topPadding: 10; spacing: 8
                    Text { text: "warning"; font.family: add.menu.iconFont; font.pixelSize: 15; color: "#f0b46a" }
                    Text { text: add.tr("Full access to this PC"); font.family: add.menu.textFont; font.pixelSize: 12; font.weight: Font.Medium; color: "#f0b46a" }
                }
                Text { visible: add.error !== ""; width: two.w; leftPadding: 6; topPadding: 10; wrapMode: Text.WordWrap; text: add.tr(add.error); font.family: add.menu.textFont; font.pixelSize: 12; font.weight: Font.Medium; color: "#ff7a72" }
                Item { visible: save.visible; width: 1; height: 12 }
                Btn { id: save; visible: add.file !== ""; width: two.w; main: true; bad: add.refused
                      text: add.refused ? "Authentication failed" : add.again ? "Try again" : add.bid === "" ? "Add" : "Save"; onTapped: add.save() }
            }
        }
    }

    // ---------------------------------------------------------------- the form
    component Btn: Rectangle {
        id: b
        property string text: ""
        property string sign: ""
        property real size: 13
        property bool main: false
        property bool live: true
        property bool bad: false         // red like a failed action's bar, with its two pulses
        signal tapped()
        height: 40; radius: height / 2
        implicitWidth: label.implicitWidth + 40
        opacity: live ? 1 : 0.38
        color: bad ? (bm.containsMouse ? Qt.lighter("#ff453a", 1.1) : "#ff453a") : main ? (bm.containsMouse ? Qt.lighter(add.menu.cTileOn, 1.06) : add.menu.cTileOn) : bm.containsMouse ? add.cBtnOver : add.cBtn
        Behavior on color { ColorAnimation { duration: (b.shownBad !== b.bad ? 260 : 140) * add.ds } }
        // the main button's words change as an action bar's do: out up, in from below
        property string shownText: ""
        property bool shownBad: false
        property real warnOp: 1
        property real tOp: 1
        property real tY: 0
        Component.onCompleted: { shownText = text; shownBad = bad }
        onTextChanged: Qt.callLater(b.roll)
        onBadChanged: Qt.callLater(b.roll)
        function roll() {
            if (shownText === text && shownBad === bad || rollA.running) return
            if (!main || add.ds === 0 || !(bad || shownBad)) { shownText = text; shownBad = bad; return }
            rollA.start()
        }
        SequentialAnimation {
            id: rollA
            onFinished: { if (b.shownBad) warnA.restart(); b.roll() }
            PauseAnimation { duration: b.bad ? 260 : 0 }
            ParallelAnimation {
                NumberAnimation { target: b; property: "tOp"; to: 0; duration: 150; easing.type: Easing.InCubic }
                NumberAnimation { target: b; property: "tY"; to: -6; duration: 150; easing.type: Easing.InCubic }
            }
            ScriptAction { script: { b.shownText = b.text; b.shownBad = b.bad; b.tY = 6 } }
            ParallelAnimation {
                NumberAnimation { target: b; property: "tOp"; to: 1; duration: 170; easing.type: Easing.OutCubic }
                NumberAnimation { target: b; property: "tY"; to: 0; duration: 170; easing.type: Easing.OutCubic }
            }
        }
        SequentialAnimation {
            id: warnA
            loops: 2
            NumberAnimation { target: b; property: "warnOp"; to: 0.4; duration: 280; easing.type: Easing.InOutSine }
            NumberAnimation { target: b; property: "warnOp"; to: 1; duration: 280; easing.type: Easing.InOutSine }
            onStopped: b.warnOp = 1
        }
        Text {
            visible: b.shownBad
            anchors.right: label.left; anchors.rightMargin: 8
            y: (parent.height - height) / 2 + b.tY; opacity: b.tOp * b.warnOp
            text: "warning"; font.family: add.menu.iconFont; font.pixelSize: 16; color: add.ink
        }
        Text {
            id: label
            anchors.horizontalCenter: parent.horizontalCenter; anchors.horizontalCenterOffset: b.shownBad ? 12 : 0
            y: (parent.height - height) / 2 + b.tY; opacity: b.tOp
            width: b.sign ? undefined : Math.min(implicitWidth, b.width - (b.shownBad ? 56 : 16))
            elide: Text.ElideRight
            text: b.sign || add.tr(b.shownText)
            font.family: b.sign ? add.menu.iconFont : add.menu.textFont; font.pixelSize: b.size; font.weight: b.sign ? Font.Normal : Font.DemiBold
            color: b.shownBad ? add.ink : b.main ? add.menu.cTextOn : add.menu.cTextOff
        }
        MouseArea { id: bm; anchors.fill: parent; hoverEnabled: true; enabled: b.live && add.phase === ""; cursorShape: Qt.PointingHandCursor; onClicked: b.tapped() }
    }
    component Flip: Item {
        id: fl
        property string text: ""
        property bool on: false
        signal flipped()
        width: parent ? parent.width : 0; height: 42
        Text { x: 6; width: parent.width - 60; elide: Text.ElideRight; anchors.verticalCenter: parent.verticalCenter; text: add.tr(fl.text)
               font.family: add.menu.textFont; font.pixelSize: 13; font.weight: Font.DemiBold; color: add.menu.cTextOff }
        Rectangle {
            anchors.right: parent.right; anchors.rightMargin: 4; anchors.verticalCenter: parent.verticalCenter
            width: 42; height: 24; radius: 12
            color: fl.on ? add.menu.cTileOn : "#49454f"
            Behavior on color { ColorAnimation { duration: 200 * add.ds } }
            Rectangle { x: fl.on ? 22 : 4; anchors.verticalCenter: parent.verticalCenter; width: 16; height: 16; radius: 8; color: fl.on ? add.menu.cTextOn : add.menu.cSubOff
                        Behavior on x { NumberAnimation { duration: 200 * add.ds; easing.type: Easing.InOutQuad } } }
        }
        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: fl.flipped() }
    }
    component Sign: Item {               // a sign of the icon font, or a picture the user brought
        id: sg
        property string icon: ""
        property string tint: "off"      // off | on | ink
        property real size: 18
        readonly property string pic: add.picOf(icon, tint === "off" ? "off" : "ink")
        Image { anchors.centerIn: parent; width: sg.size + 4; height: width; visible: sg.pic !== ""; source: sg.pic; fillMode: Image.PreserveAspectFit; smooth: true; mipmap: true }
        Text { anchors.centerIn: parent; visible: sg.pic === ""; text: /^i[0-9a-f]{8}$/.test(sg.icon) ? "terminal" : sg.icon; font.family: add.menu.iconFont; font.pixelSize: sg.size
               color: sg.tint === "on" ? add.menu.cTextOn : sg.tint === "ink" ? add.ink : add.menu.cTextOff }
    }
    // a light colour for each point of the strip (0..1), and back (-1: not one of them)
    function pastel(at) {
        const ch = n => { const k = (n + at * 12) % 12, l = 0.77, a = 0.85 * (1 - l); return l - a * Math.max(-1, Math.min(1, Math.min(k - 3, 9 - k))) }
        return Qt.rgba(ch(0), ch(8), ch(4), 1)
    }
    function pastelAt(c) {
        if (!c || tones.indexOf(c) >= 0) return -1
        const w = Qt.color(c)
        let best = 9, at = -1
        for (let i = 0; i < 240; i++) {
            const p = pastel(i / 240), d = Math.abs(p.r - w.r) + Math.abs(p.g - w.g) + Math.abs(p.b - w.b)
            if (d < best) { best = d; at = i / 240 }
        }
        return best < 0.03 ? at : -1
    }
}

import QtQuick
import QtQuick.Window

// Orbit Setup for Linux. Same card, pages, words and motion as the Windows setup (setup/Setup.cs, Dual.cs); sizes in its units.
Window {
    id: win
    readonly property real cardW: 360
    readonly property real cardH: 600
    readonly property real pad: 28
    readonly property real inner: cardW - 2 * pad
    width: cardW; height: cardH
    flags: Qt.FramelessWindowHint | Qt.Window
    color: "transparent"
    visible: true
    title: "Orbit Setup"

    // colours (setup/Parts.cs C)
    readonly property color cCard: "#1c1b1f"
    readonly property color cTile: "#2b2930"
    readonly property color cTileOver: "#37343d"
    readonly property color cOn: "#d0bcff"
    readonly property color cOnOver: "#dccdff"
    readonly property color cOnInk: "#381e72"
    readonly property color cText: "#e6e1e5"
    readonly property color cSub: "#cac4d0"
    readonly property color cTrack: "#49454f"
    readonly property color cAmber: "#d18a2c"
    readonly property color cFail: "#ff453a"
    readonly property string icons: "Material Symbols Rounded"

    function tr(k) { setup.lang; return setup.t(k) }
    readonly property string langCode: setup.langCode
    function fmt(s, a) { return s.replace("{0}", a === undefined ? "" : a) }

    // ---------------- state
    property var pageNames: setup.removing ? ["remove"] : onlyPage === "dual" ? ["dual", "act"] : onlyPage === "here" ? ["here"]
                            : (setup.dual.windows ? ["welcome", "tour", "perm", "dual", "act"] : ["welcome", "tour", "perm", "act"])
    property int page: -1
    property string phase: ""            // "" | busy | done | failed
    property bool leaving: false
    property bool langOpen: false
    onLangOpenChanged: if (!langOpen) langLeaving.restart()
    property bool apps: onlyPage !== "" && setup.savedApps     // --only keeps the choice made at install
    property int panelN: 0               // which of setup.panels gets the widget (the likeliest is first)
    onPanelNChanged: placeN = Math.max(0, placesOf(setup.panels[panelN]).indexOf(likeliestPlace(setup.panels[panelN])))
    // where in that panel: what it holds decides what can be offered, in the order it reads (left to right, top down)
    readonly property var places: placesOf(setup.panels[panelN])
    property int placeN: 0
    function placesOf(p) {
        if (!p) return []
        if (p.places) return p.places           // GNOME's top bar
        const r = ["start"]
        if (p.spacers > 0 || !p.stretch) r.push("middle")
        if (p.tray) r.push("tray")
        if (p.clock) r.push("clock")
        r.push("end")
        return r
    }
    function likeliestPlace(p) {
        if (!p || p.places) return "tray"
        return p.spacers >= 2 ? "middle" : p.tray ? "tray" : "end"
    }
    function placeName(k) {
        const side = setup.panels[panelN] && (setup.panels[panelN].loc === "left" || setup.panels[panelN].loc === "right")
        return tr("l.place." + k + (k === "middle" ? "" : side ? ".v" : ".h"))
    }
    // the panels arrive a moment after the page (Plasma is asked in the background): they come in as the rows do
    Connections {
        target: setup
        function onChanged() {
            if (win.panelsSeen || setup.panels.length === 0) return
            win.panelsSeen = true
            win.placeN = Math.max(0, win.places.indexOf(win.likeliestPlace(setup.panels[win.panelN])))
            if (cur === "perm") { panelRow.enter(1, 0); placeRow.enter(1, 45) }
            if (arriving) { herePanel.enter(1, 0); herePlace.enter(1, 45) }
        }
    }
    property bool panelsSeen: setup.panels.length > 0
    function panelName(p) {
        if (!p) return ""
        return tr("l.at." + p.loc) + " \u00B7 " + (p.screen === 0 ? tr("l.screen.main") : fmt(tr("l.screen.n"), p.screen + 1))
    }
    property bool keep: true
    property bool linuxToo: setup.dual.wants === true || onlyPage === "dual"
    property bool shutDown: false            // BitLocker: you say Windows was fully shut down (its drive can't be checked)
    property bool connected: setup.dual.mine === "installed" && setup.dual.other === "installed"
    property bool same: true                 // the first-login page: the same menu as on the other desktop
    readonly property bool arriving: cur === "here"
    property string bigText: ""
    property string smallText: ""
    property var partState: ({})
    property int landed: 0
    readonly property string cur: page >= 0 ? pageNames[page] : ""
    readonly property bool finishing: cur === "dual" && setup.dual.other !== "" && setup.dual.mine === "" && !connected
    readonly property bool wordy: cur === "act" || cur === "remove" || finishing || arriving
    readonly property bool canAct: setup.asus

    function pageItem(n) { return { welcome: welcome, tour: tourPage, perm: perm, dual: dualPage, here: herePage, act: act, remove: removePage }[n] }

    function go(to) {
        const dir = to > page ? 1 : -1, from = page
        page = to
        if (from >= 0) {
            const o = pageItem(pageNames[from])
            o.enabled = false
            for (let i = 0; i < o.children.length; i++) if (o.children[i].leave) o.children[i].leave(dir)
            hideLater.target = o; hideLater.restart()
        }
        const p = pageItem(pageNames[to])
        p.visible = true; p.enabled = true
        let n = 0
        for (let i = 0; i < p.children.length; i++) if (p.children[i].enter) p.children[i].enter(dir, (from < 0 ? 240 : 130) + 45 * n++)
        if (cur === "tour") tourPage.start(); else tourPage.stop()
        placeOrbit(from < 0)
        if (from >= 0) orbit.turn()
        if (cur === "welcome") idle.restart()
        else if (cur === "tour") idle.stop()
        else if (cur !== "act" || phase === "") { idle.stop(); orbit.profile(1, 700); orbit.mode(1, 0, 700) }
        if (cur === "act" && phase === "") lookAgain()
    }
    Timer { id: hideLater; property var target: null; interval: 220; onTriggered: if (target && pageItem(cur) !== target) target.visible = false }

    function next() {
        if (leaving || phase === "busy") return
        if (finishing) { connect(); return }
        if (arriving) {
            setup.arrive({ panel: setup.panels.length ? setup.panels[panelN].id : -1, place: places[placeN] || "tray",
                           sync: same, from: setup.here.from, asked: setup.here.from !== "" })
            phase = "done"; leave(); return
        }
        if (cur !== "act" && cur !== "remove") { go(page + 1); return }
        if (phase === "done") leave()
        else doAct()
    }
    function back() { if (page > 0 && phase === "" && !leaving) go(page - 1) }
    // the pill with arrows under the pointer, if there is one on this page
    function pointedAt(it) {
        if (!it.visible || !it.enabled || it.opacity < 0.5) return null
        if (it.sideStep && it.pointed) return it
        for (let i = it.children.length - 1; i >= 0; i--) { const r = pointedAt(it.children[i]); if (r) return r }
        return null
    }
    // Over a pill with arrows, sideways is that pill's own (as in the menu); anywhere else it turns the page. A swipe
    // stops at the pill's last choice; a key goes on to the page, so a pointer left lying there doesn't hold it up.
    function sideways(on, swipe) {
        if (leaving || phase !== "" || page < 0) return
        const over = pointedAt(pageItem(cur)), did = over ? over.sideStep(on ? 1 : -1) : ""
        if (did === "stepped" || did === "busy" || (did === "end" && swipe)) return
        if (on && page + 1 < pageNames.length && !finishing) go(page + 1)
        else if (!on && page > 0) go(page - 1)
        else { const p = pageItem(cur); for (let i = 0; i < p.children.length; i++) if (p.children[i].nudge) p.children[i].nudge(on) }
    }

    // the one orbit goes from page to page: the O of the name, then a small mark, then the progress
    readonly property real big: 104
    readonly property real nameY: 118
    function placeOrbit(now) {
        let x, y, s
        if (cur === "act" || cur === "remove") { s = 116; x = pad - 8; y = 116 }
        else if (cur === "tour") { s = 38 * (now ? tourPage.nowK : tourPage.spotK); x = now ? tourPage.nowX : tourPage.spotX; y = now ? tourPage.nowY : tourPage.spotY }
        else if (cur === "welcome") { s = big * 0.735 * 38 / 28.8; x = rbit.x - big * 0.735 - 5 - 4.6 * s / 38; y = nameY + big * 0.735 / 2 - s / 2 }
        else { s = 58; x = pad - 6; y = 62 }
        if (now) { orbit.width = orbit.height = s; orbit.x = x; orbit.y = y; return }
        oa.stop()
        oaX.to = x; oaY.to = y; oaS.to = s; oaS2.to = s
        oa.start()
    }
    ParallelAnimation {
        id: oa
        NumberAnimation { id: oaX; target: orbit; property: "x"; duration: 760; easing.type: Easing.InOutCubic }
        NumberAnimation { id: oaY; target: orbit; property: "y"; duration: 760; easing.type: Easing.InOutCubic }
        NumberAnimation { id: oaS; target: orbit; property: "width"; duration: 760; easing.type: Easing.InOutCubic }
        NumberAnimation { id: oaS2; target: orbit; property: "height"; duration: 760; easing.type: Easing.InOutCubic }
    }
    // on the first page the O goes through the modes by itself
    property int idleN: 1
    Timer {
        id: idle; interval: 2600; repeat: true; triggeredOnStart: true
        onTriggered: { const p = [1, 2, 1, 0], m = [1, 2, 1, 0]; orbit.profile(p[idleN % 4]); orbit.mode(m[idleN % 4], 0); idleN++ }
    }

    // ---------------- dual boot
    function connect() {
        connected = true; linuxToo = true
        lineA.restart()
        dualWords.restart()
    }

    // ---------------- installing
    function lookAgain() {
        bigText = ""
        smallText = !setup.asus ? tr("err.asus")
                  : setup.parts.some(p => p.state === "get") ? tr("working") : tr("ready")
        partState = ({})
    }
    function doAct() {
        if (!setup.removing && !canAct) return
        phase = "busy"; landed = 0
        const z = {}; for (const p of setup.parts) z[p.key] = "wait"; partState = z
        bigText = setup.removing ? tr("removing") : "Orbit"
        smallText = setup.removing ? "" : tr("working")
        orbit.filled(0.15, orbit.profileColors[1], 700, 1)
        orbit.busy(true)
        if (setup.removing) setup.remove(keep)
        else setup.install({ apps: apps, linuxToo: linuxToo && setup.dual.windows, confirmed: shutDown, panel: setup.panels.length ? setup.panels[panelN].id : -1, place: places[placeN] || "tray" })
    }
    Connections {
        target: setup
        function onTold(key, s) {
            if (win.phase !== "busy") return
            const z = Object.assign({}, partState)
            const part = setup.parts.find(p => p.key === key)
            const was = z[key]              // "run" comes twice where root is asked: before the password, and once it's in
            if (s === "ok" && z[key] !== "ok" && z[key] !== "here") landed++
            z[key] = s === "ok" && part && (part.state === "here" || part.state === "l.asusctl.direct") ? part.state : s
            partState = z
            if (s === "run" && part) { bigText = part.name; smallText = key === "orbit" || was === "run" || z.ghelper === "ok" ? tr("run") : tr("l.approve") }
            const n = Math.max(1, setup.parts.length)
            if (s === "ok") orbit.filled(3 * landed / n, orbit.profileColors[1], 700, 2)
            else if (s === "run") orbit.filled(3 * (landed + 0.85) / n, orbit.profileColors[1], 14000, 2)
        }
        function onEnded(err, arg) {
            win.phase = err === "" ? "done" : "failed"
            orbit.busy(false)
            bigText = ""
            if (err === "") {
                smallText = setup.removing ? tr("l.remove.sub")
                          : setup.addWidgetYourself ? tr("l.add.widget")
                          : setup.reloginGhelper ? tr("l.ghelper.relogin")
                          : setup.relogin ? tr("l.gnome.relogin")
                          : linuxToo && setup.dual.windows && setup.dual.other !== "installed" ? fmt(tr("db.next"), setup.dual.name) : tr("l.done.sub")
                orbit.filled(setup.removing ? 0 : 3, orbit.profileColors[0], 900, 1)
            } else {
                smallText = fmt(tr(err), arg)
                orbit.filled(Math.max(1, orbit.fill), cFail, 500, 2)
            }
        }
    }

    // ---------------- opening and closing, like the menu it will become
    function leave() {
        if (leaving || phase === "busy") return
        leaving = true
        closeA.small = phase === "done" ? 0.12 : 0.88
        closeA.duration = phase === "done" ? 460 : 240
        closeA.start()
    }

    Item {
        id: root
        width: win.cardW; height: win.cardH
        property real k: 0
        opacity: Math.min(1, k * 1.4)
        scale: 0.86 + 0.14 * k
        transform: Translate { y: 40 * (1 - root.k) + closeA.shift }
        NumberAnimation on k { from: 0; to: 1; duration: 520; easing.type: Easing.OutQuint; running: true }
        NumberAnimation {
            id: closeA; target: root; property: "k2"; from: 0; to: 1; easing.type: Easing.InCubic
            property real small: 0.88
            property real shift: 0
            onFinished: Qt.quit()
        }
        property real k2: 0
        onK2Changed: { opacity = 1 - k2; scale = 1 - (1 - closeA.small) * k2; closeA.shift = 30 * k2 }

        Rectangle {
            anchors.fill: parent
            radius: 34
            color: win.cCard
            border.color: Qt.rgba(1, 1, 1, 0.12); border.width: 1
            DragHandler { target: null; onActiveChanged: if (active) win.startSystemMove() }
        }

        Item {
            id: pages
            anchors.fill: parent
            Behavior on opacity { NumberAnimation { duration: 200 } }

            // ======== 1. Welcome
            Item {
                id: welcome; anchors.fill: parent; visible: false
                Moving { x: pad; y: 66; width: inner; height: 40
                    FitText { width: inner; size: 30; color: cSub; text: tr("welcome") } }
                Moving { x: 0; y: 0; width: win.cardW; height: 260
                    Text {
                        id: rbit
                        text: "rbit"
                        font.family: "Google Sans Flex"; font.pixelSize: big; font.weight: Font.Medium
                        color: "white"; renderType: Text.NativeRendering
                        x: win.cardW - pad + 4 - width
                        y: nameY + big * 0.72 - baselineOffset
                        onXChanged: if (cur === "welcome") placeOrbit(true)
                    }
                }
                Moving { x: pad; y: 234; width: inner; height: 20
                    FitText { width: inner; size: 14; color: cSub; text: setup.build } }
                Moving {
                    x: pad; y: win.cardH - 84 - 5 * 40 - 2; width: inner; height: 5 * 40
                    visible: langOpen || langLeaving.running        // stays while the list fades out
                    Timer { id: langLeaving; interval: 200 }
                    Repeater {
                        model: setup.languages
                        Pill {
                            required property int index
                            required property string modelData
                            width: (inner - 8) / 2; height: 36
                            x: index % 2 * ((inner - 8) / 2 + 8)
                            property real baseY: Math.floor(index / 2) * 40
                            y: baseY + (langOpen ? 0 : 14)
                            opacity: langOpen ? 1 : 0
                            Behavior on opacity { NumberAnimation { id: langFade; duration: langOpen ? 300 : 160; easing.type: Easing.OutCubic } }
                            Behavior on y { SequentialAnimation {
                                PauseAnimation { duration: langOpen ? (4 - Math.floor(index / 2)) * 35 : 0 }
                                NumberAnimation { duration: langOpen ? 300 : 160; easing.type: Easing.OutCubic } } }
                            rest: setup.lang === index ? cOn : cTile; over: setup.lang === index ? cOnOver : cTileOver
                            says: modelData
                            onClicked: { setLanguage(index); langOpen = false }
                            FitText { anchors.right: parent.right; anchors.rightMargin: 18; anchors.verticalCenter: parent.verticalCenter
                                width: parent.width - 30; size: 13; weightValue: Font.DemiBold; text: modelData
                                color: setup.lang === index ? cOnInk : cText }
                        }
                    }
                }
                Moving { x: pad; y: win.cardH - 84; width: inner; height: 56
                    Pill {
                        width: inner; height: 56; rest: cTile; over: cTileOver
                        says: tr("language") + ", " + setup.languages[setup.lang]
                        onClicked: langOpen = !langOpen
                        Text { x: 20; y: 18; text: "expand_less"; font.family: icons; font.pixelSize: 20; color: cSub
                            rotation: langOpen ? 0 : 180; Behavior on rotation { NumberAnimation { duration: 260; easing.type: Easing.OutCubic } } }
                        FitText { x: 44; y: 8; width: inner - 70; size: 11; color: cSub
                            text: setup.lang === 0 ? tr("language") : tr("language") + " · Language" }
                        FitText { x: 44; y: 23; width: inner - 70; size: 15; weightValue: Font.DemiBold; color: cText
                            text: setup.languages[setup.lang] }
                    }
                }
            }

            // ======== 2. The tour (Tour.qml): the widget and its menu, played through
            Tour {
                id: tourPage; anchors.fill: parent; visible: false
                win: win; orbit: orbit
                onMoved: if (cur === "tour" && !oa.running) placeOrbit(true)      // it glides with the widget
            }

            // ======== 3. Permissions
            Item {
                id: perm; anchors.fill: parent; visible: false
                Moving { x: pad; y: 40; width: inner; height: 56
                    FitText { width: inner - 70; x: 70; size: 44; weightValue: Font.Medium; color: "white"; text: tr("perm") } }
                Moving { x: win.cardW - pad - (inner - 62); y: 98; width: inner - 62; height: 58
                    FitText { width: parent.width; height: 58; size: 13; color: cSub; wrapMode: Text.WordWrap; text: tr("l.perm.sub") } }
                Moving { x: pad; y: 162; width: inner; height: 66
                    SwitchRow { inner: win.inner; name: tr("l.widget"); how: tr("l.widget.d"); choice: false; neededText: tr("needed") } }
                // which panel (the likeliest first) and where in it; they come in when Plasma has said which panels there are
                Moving { id: panelRow; x: pad; y: 232; width: inner; height: 56; visible: setup.panels.length > 0
                    Chooser { width: inner; label: tr("l.panel"); icons: win.icons; cText: win.cText; cSub: win.cSub
                              names: { setup.lang; return setup.panels.map(p => panelName(p)) }
                              index: panelN; onPicked: (n) => panelN = n } }
                Moving { id: placeRow; x: pad; y: 294; width: inner; height: 56; visible: setup.panels.length > 0
                    Chooser { width: inner; label: tr("l.place"); icons: win.icons; cText: win.cText; cSub: win.cSub
                              names: { setup.lang; return places.map(k => placeName(k)) }
                              index: placeN; onPicked: (n) => placeN = n } }
                Moving { x: pad; y: setup.panels.length > 0 ? 358 : 232; width: inner; height: 66
                    SwitchRow { inner: win.inner; name: tr("p.apps"); how: tr("p.apps.d"); on: apps; onToggled: (v) => apps = v } }
                Moving { x: pad; y: setup.panels.length > 0 ? 432 : 306; width: inner; height: 60
                    FitText { width: inner; height: 60; size: 12; color: cSub; wrapMode: Text.WordWrap; text: tr("privacy") } }
            }

            // ======== the first login to another desktop (--only here): where Orbit goes on it, and the same menu or its own
            Item {
                id: herePage; anchors.fill: parent; visible: false
                readonly property bool places: setup.panels.length > 0
                Moving { x: pad; y: 40; width: inner; height: 56
                    FitText { width: inner - 70; x: 70; size: 44; weightValue: Font.Medium; color: "white"; text: fmt(tr("l.here"), setup.here.name) } }
                Moving { x: win.cardW - pad - (inner - 62); y: 98; width: inner - 62; height: 58
                    FitText { width: parent.width; height: 58; size: 13; color: cSub; wrapMode: Text.WordWrap
                              text: tr(herePage.places ? "l.here.sub" : "l.here.tray") } }
                Moving { id: herePanel; x: pad; y: 166; width: inner; height: 56; visible: herePage.places
                    Chooser { width: inner; label: tr("l.panel"); icons: win.icons; cText: win.cText; cSub: win.cSub
                              names: { setup.lang; return setup.panels.map(p => panelName(p)) }
                              index: panelN; onPicked: (n) => panelN = n } }
                Moving { id: herePlace; x: pad; y: 228; width: inner; height: 56; visible: herePage.places
                    Chooser { width: inner; label: tr("l.place"); icons: win.icons; cText: win.cText; cSub: win.cSub
                              names: { setup.lang; return places.map(k => placeName(k)) }
                              index: placeN; onPicked: (n) => placeN = n } }
                Moving { x: pad; y: herePage.places ? 292 : 166; width: inner; height: 66; visible: setup.here.from !== ""
                    SwitchRow { inner: win.inner; name: tr("l.same"); how: tr("l.same.d"); on: same; onToggled: (v) => same = v } }
            }

            // ======== 3. Dual boot (only when Windows is on this laptop)
            Item {
                id: dualPage; anchors.fill: parent; visible: false
                Moving { id: dualHead; x: pad; y: 40; width: inner; height: 56
                    FitText { x: 70; width: connected ? inner - 70 - 42 : inner - 70; size: 44; weightValue: Font.Medium; color: "white"
                        text: tr(connected ? "db.on" : finishing || (setup.dual.other !== "" && setup.dual.mine === "") ? "db.again" : "db") }
                    Glyph { kind: "windows"; height: 34; x: inner - 34; y: 13; opacity: connected ? 1 : 0; color: cText
                        Behavior on opacity { NumberAnimation { duration: 260 } } }
                }
                Moving { x: win.cardW - pad - (inner - 62); y: 98; width: inner - 62; height: 40
                    FitText { width: parent.width; height: 40; size: 13; color: cSub; wrapMode: Text.WordWrap
                        opacity: connected ? 0 : 1; Behavior on opacity { NumberAnimation { duration: 240 } }
                        text: fmt(tr(setup.dual.other !== "" && setup.dual.mine === "" ? "db.again.d" : "db.sub"), setup.dual.name) } }
                Moving { x: pad + 6; y: 158; width: inner; height: 90
                    Glyph { kind: "tux"; height: 60; y: 14; color: cText }
                    Rectangle { x: 76; y: 42; width: 128; height: 4; radius: 2; color: cTrack }
                    Rectangle { id: dualLine; x: 76; y: 42; height: 4; radius: 2; color: cOn; width: connected && !lineA.running ? 128 : 0 }
                    NumberAnimation { id: lineA; target: dualLine; property: "width"; from: 0; to: 128; duration: 700; easing.type: Easing.InOutCubic }
                    Glyph { kind: "windows"; height: 72; x: 222; y: 8; color: cText }
                }
                Moving { x: pad; y: 272; width: inner; height: 66
                    visible: !(setup.dual.other !== "" && setup.dual.mine === "") && !connected
                    SwitchRow { inner: win.inner; name: fmt(tr("db.ask"), setup.dual.name); how: tr("db.ask.d"); on: linuxToo; onToggled: (v) => linuxToo = v } }
                Moving { x: pad; y: 346; width: inner; height: 66
                    visible: setup.dual.locked === true && linuxToo && !connected && setup.dual.waiting !== true
                    SwitchRow { inner: win.inner; name: tr("l.db.shut"); how: fmt(tr("l.db.shut.d"), setup.dual.name); on: shutDown; onToggled: (v) => shutDown = v } }
                Moving { x: pad; y: 346; width: inner; height: 60; visible: setup.dual.waiting === true
                    Rectangle { width: inner; height: 60; radius: 24; color: cTile
                        Rectangle { x: 20; y: 26; width: 8; height: 8; radius: 4; color: cAmber }
                        FitText { x: 44; y: 13; width: inner - 64; size: 13; weightValue: Font.DemiBold; color: cText; text: tr("gpu") }
                        FitText { x: 44; y: 31; width: inner - 64; size: 11; color: cSub; text: tr("db.gpu.no") } } }
                Timer { id: dualWords; interval: 300 }
            }

            // ======== 4. Install
            Item {
                id: act; anchors.fill: parent; visible: false
                Moving { x: pad; y: 40; width: inner; height: 56
                    FitText { width: inner; size: 44; weightValue: Font.Medium; color: "white"
                        text: tr(win.phase === "done" ? (setup.relogin ? "l.gnome.again" : "done") : win.phase === "failed" ? "notdone" : "install") } }
                Moving { x: win.cardW - pad - 176; y: bigText === "" ? 136 : 128; width: 176; height: 120
                    FitText { width: 176; size: 20; weightValue: Font.DemiBold; color: cText; text: bigText }
                    FitText { y: bigText === "" ? 0 : 28; width: 176; height: 88; size: 13; color: cSub; wrapMode: Text.WordWrap
                        verticalAlignment: Text.AlignTop; text: smallText } }
                Moving { x: pad; y: 248; width: inner; height: 160
                    Rectangle { width: inner; height: 15 + setup.parts.length * 48; radius: 28; color: cTile
                        Repeater {
                            model: setup.parts
                            Item {
                                required property int index
                                required property var modelData
                                readonly property string st: partState[modelData.key] || modelData.state
                                FitText { x: 44; y: 15 + index * 48; width: inner - 64; size: 13; weightValue: Font.DemiBold; color: cText; text: modelData.name }
                                FitText { x: 44; y: 32 + index * 48; width: inner - 64; size: 11; color: cSub
                                    text: tr(st) + (st === "here" && modelData.version ? " · " + modelData.version : "") }
                                Rectangle {
                                    id: light
                                    x: 20; y: 28 + index * 48; width: 8; height: 8; radius: 4
                                    color: st === "here" || st === "ok" || st === "l.asusctl.direct" ? orbit.profileColors[0] : st === "run" ? cAmber : st === "fail" ? cFail : cTrack
                                    Behavior on color { ColorAnimation { duration: 260; easing.type: Easing.InOutSine } }
                                    SequentialAnimation on opacity { running: st === "run"; loops: Animation.Infinite
                                        NumberAnimation { to: 0.3; duration: 450; easing.type: Easing.InOutSine }
                                        NumberAnimation { to: 1; duration: 450; easing.type: Easing.InOutSine }
                                        onRunningChanged: if (!running) light.opacity = 1 }
                                }
                            }
                        }
                    }
                }
                Moving { x: pad; y: 464; width: inner; height: 50
                    FitText { width: inner; height: 50; size: 11; color: cSub; wrapMode: Text.WordWrap
                        readonly property var gets: setup.parts.filter(p => p.state === "get").map(p => p.name)
                        text: gets.length && win.phase === "" ? fmt(tr("terms"), gets.join(", ")) : "" } }
            }

            // ======== Removing (orbit-setup --remove)
            Item {
                id: removePage; anchors.fill: parent; visible: false
                Moving { x: pad; y: 40; width: inner; height: 56
                    FitText { width: inner; size: 44; weightValue: Font.Medium; color: "white"; text: tr(win.phase === "done" ? "removed" : "remove") } }
                Moving { x: win.cardW - pad - 176; y: 136; width: 176; height: 100
                    FitText { width: 176; size: 20; weightValue: Font.DemiBold; color: cText; text: bigText }
                    FitText { y: bigText === "" ? 0 : 28; width: 176; height: 88; size: 13; color: cSub; wrapMode: Text.WordWrap
                        verticalAlignment: Text.AlignTop; text: smallText || tr("l.remove.sub") } }
                Moving { x: pad; y: 262; width: inner; height: 66; visible: win.phase === ""
                    SwitchRow { inner: win.inner; name: tr("keep"); how: tr("keep.d"); on: keep; onToggled: (v) => keep = v } }
            }
        }

        Orbit { id: orbit; width: 58; height: 58 }

        // ---------------- the frame: close, back, dots, next
        Pill {
            id: closeB; x: 18; y: 18; width: 32; height: 32
            rest: Qt.rgba(0.169, 0.161, 0.188, 0); over: cTile
            says: tr("close")
            opacity: win.phase === "busy" ? 0 : 1; Behavior on opacity { NumberAnimation { duration: 240 } }
            onClicked: leave()
            Text { anchors.centerIn: parent; text: "close"; font.family: icons; font.pixelSize: 18; color: cSub }
        }
        Text { visible: setup.demo !== ""; x: 52; y: 26; text: "Demo"; color: cAmber; font.family: "Google Sans Flex"; font.pixelSize: 11; font.weight: Font.DemiBold }
        Pill {
            id: backB; x: pad; y: win.cardH - 72; width: 44; height: 44; rest: cTile; over: cTileOver
            visible: page > 0 && win.phase === ""
            says: tr("back")
            onClicked: back()
            Text { anchors.centerIn: parent; text: "chevron_left"; font.family: icons; font.pixelSize: 22; color: cText }
        }
        Repeater {
            model: pageNames.length > 1 ? pageNames.length : 0
            Rectangle {
                required property int index
                readonly property bool on: index === page
                readonly property real goal: win.cardW / 2 - (pageNames.length * 14 + 10) / 2 + index * 14 + (index > page ? 10 : 0) - (wordy ? 60 : 0)
                x: goal; y: win.cardH - 53; height: 6; radius: 3
                width: on ? 16 : 6
                color: on ? cOn : cTrack
                opacity: page <= 0 || finishing || win.phase !== "" ? 0 : 1
                Behavior on x { NumberAnimation { duration: 420; easing.type: Easing.OutCubic } }
                Behavior on width { NumberAnimation { duration: 420; easing.type: Easing.OutCubic } }
                Behavior on opacity { NumberAnimation { duration: 420; easing.type: Easing.OutCubic } }
            }
        }
        Pill {
            id: nextB
            readonly property real goalW: finishing ? 232 : wordy ? 176 : 60
            width: goalW; height: 60; radius: 30
            x: win.cardW - pad - goalW
            y: cur === "welcome" ? 272 : win.cardH - 80
            Behavior on width { NumberAnimation { duration: 620; easing.type: Easing.OutQuint } }
            Behavior on x { NumberAnimation { duration: 620; easing.type: Easing.OutQuint } }
            Behavior on y { NumberAnimation { duration: 620; easing.type: Easing.OutQuint } }
            rest: cOn; over: cOnOver
            enabled: win.phase !== "busy" && (!wordy || win.phase !== "" || setup.removing || canAct || finishing || arriving)
            opacity: win.phase === "busy" || (langOpen && cur === "welcome") ? 0 : enabled ? 1 : 0.35
            Behavior on opacity { NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }
            readonly property string word: !wordy ? tr("next") : tr(finishing ? "db.finish" : arriving ? "finish" : win.phase === "done" ? "finish"
                                          : win.phase === "failed" ? "again" : setup.removing ? "remove.b" : "install")
            says: word
            onClicked: next()
            Text { anchors.centerIn: parent; text: "arrow_forward"; font.family: icons; font.pixelSize: 24; color: cOnInk
                opacity: wordy ? 0 : 1; Behavior on opacity { NumberAnimation { duration: 620; easing.type: Easing.OutQuint } } }
            FitText { anchors.centerIn: parent; width: finishing ? 200 : 150; horizontalAlignment: Text.AlignHCenter
                size: 16; weightValue: Font.DemiBold; color: cOnInk; text: nextB.word
                opacity: wordy ? 1 : 0; Behavior on opacity { NumberAnimation { duration: 620; easing.type: Easing.OutQuint } } }
        }

        // sideways: arrow keys, two fingers on the touchpad, a tilting wheel. One page per gesture.
        WheelHandler {
            property real tilt: 0
            property double at: 0
            property bool tilted: false
            orientation: Qt.Horizontal
            onWheel: (e) => {
                const now = Date.now()
                const by = e.pixelDelta.x !== 0 ? -e.pixelDelta.x * 4 : -e.angleDelta.x
                if (now - at > 220 || (Math.sign(by) !== Math.sign(tilt) && !tilted)) { tilt = 0; tilted = false }
                at = now; tilt += by
                if (!tilted && Math.abs(tilt) >= 60) { tilted = true; if (!langOpen) sideways(tilt > 0, true) }
            }
        }
    }
    // keys for the whole window, whichever part has the focus (a clicked pill, a switch reached with Tab)
    Shortcut { sequences: ["Left"]; context: Qt.WindowShortcut; onActivated: if (!langOpen) sideways(false) }
    Shortcut { sequences: ["Right"]; context: Qt.WindowShortcut; onActivated: if (!langOpen) sideways(true) }
    Shortcut { sequences: ["Escape"]; context: Qt.WindowShortcut; onActivated: { if (langOpen) langOpen = false; else leave() } }
    Shortcut { sequences: ["Backspace", "Back"]; context: Qt.WindowShortcut; onActivated: back() }
    Shortcut { sequences: ["Return", "Enter"]; context: Qt.WindowShortcut; onActivated: if (nextB.enabled) next() }

    function setLanguage(n) {
        if (n === setup.lang) return
        langA.n = n; langA.restart()
    }
    SequentialAnimation {
        id: langA
        property int n: 0
        NumberAnimation { target: pages; property: "opacity"; to: 0.2; duration: 130; easing.type: Easing.InCubic }
        ScriptAction { script: setup.setLang(langA.n) }
        NumberAnimation { target: pages; property: "opacity"; to: 1; duration: 260; easing.type: Easing.OutCubic }
    }

    // --demo auto: every page in turn
    Timer {
        running: autoPlay; interval: 2600; repeat: true
        property int n: 0
        onTriggered: {
            n++
            if (n === 1) langOpen = true
            else if (n === 2) { setLanguage(1); langOpen = false }
            else if (n === 3) setLanguage(0)
            else if (phase === "done") { stop(); leave() }
            else if (cur === "dual" && !finishing && !linuxToo) linuxToo = true
            else if (phase === "") next()
        }
    }

    Component.onCompleted: {
        requestActivate()       // started from the panel: ask for the keyboard, so the arrow keys work at once
        placeN = Math.max(0, places.indexOf(likeliestPlace(setup.panels[panelN])))
        go(Math.max(0, pageNames.indexOf(startPage)))
        if (arriving) setup.seen()          // shown once, whether it is answered or closed
    }
}

#!/usr/bin/python3 -I
"""Orbit outside Plasma: runs the Plasma widget's own QML (main.qml, the menu, the settings card) in a small host.

    orbit-panel tray            the orbit as a tray icon (StatusNotifierItem): click for the menu, right-click for the actions
    (both)                      on the session bus as org.oliver.GpuOrbit.Panel: the GNOME extension draws the orbit in the
                                top bar from its State signal, asks for the menu with Toggle(x, y, w, h), and while it
                                holds Claim() the tray icon steps aside
    orbit-panel show            the widget itself in a window of its own (to look at it; also --demo)

The QML is the installed widget's (/usr/share/plasma/plasmoids/org.oliver.gpuorbit, or the per-user copy, which wins).
Plasma's own modules are replaced by small stand-ins (qml/org/kde/...) and the classes below: the widget's settings,
its shell commands (P5Support "executable"), the popup windows. The helper (gpu-orbit-helper.service) does the rest,
as it does for Plasma.

Windows are placed by position, so the host runs on X11 or XWayland (QT_QPA_PLATFORM=xcb): on Wayland a window can't
choose where it opens. The widget's window stays hidden at the icon's place, and the menu opens from there.
"""
import json
import warnings
import os
import signal
import sys
import xml.etree.ElementTree as ET

os.environ.setdefault("QT_QPA_PLATFORM", "xcb;wayland")     # Wayland only without XWayland: menus centred then
warnings.simplefilter("ignore", DeprecationWarning)      # PySide marks QQmlPropertyMap()'s constructor
os.environ.setdefault("QT_QUICK_CONTROLS_STYLE", "Basic")

from PySide6.QtCore import (Q_ARG, Q_RETURN_ARG, QMetaObject, QObject, Property, Signal, Slot, QUrl, QProcess, QTimer, QRectF, QPointF, Qt, QPoint,
                            ClassInfo)
from PySide6.QtGui import QIcon, QPixmap, QPainter, QPen, QColor, QBrush, QGuiApplication, QFontDatabase, QCursor
from PySide6.QtQml import QJSValue, QQmlApplicationEngine, QQmlComponent, QQmlPropertyMap, QmlElement, QmlAttached, QQmlContext
from PySide6.QtQuick import QQuickItem, QQuickWindow
from PySide6.QtDBus import QDBusConnection
from PySide6.QtWidgets import QApplication, QSystemTrayIcon, QMenu

HERE = os.path.dirname(os.path.abspath(__file__))
ID = "org.oliver.gpuorbit"
CONF = os.path.join(os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config"), "gpu-orbit", "panel.json")


def widget_dir():
    for d in (os.path.join(os.environ.get("XDG_DATA_HOME") or os.path.expanduser("~/.local/share"), "plasma/plasmoids", ID),
              os.path.join("/usr/share/plasma/plasmoids", ID)):
        if os.path.isfile(os.path.join(d, "contents/ui/main.qml")):
            return d
    sys.exit("orbit-panel: the widget isn't installed (" + ID + ")")


def log(*a):
    print("orbit-panel:", *a, file=sys.stderr, flush=True)


# ---- the widget's settings (Plasmoid.configuration), kept in ~/.config/gpu-orbit/panel.json ----------------------------
def config_defaults(wdir):
    out = {}
    try:
        root = ET.parse(os.path.join(wdir, "contents/config/main.xml")).getroot()
    except (OSError, ET.ParseError):
        return out
    for e in root.iter():
        if not e.tag.endswith("entry"):
            continue
        name, kind = e.get("name"), (e.get("type") or "String").lower()
        d = next((c.text or "" for c in e if c.tag.endswith("default")), "")
        if kind == "bool":
            out[name] = d.strip().lower() == "true"
        elif kind in ("int", "uint"):
            try:
                out[name] = int(d or 0)
            except ValueError:
                out[name] = 0
        elif kind == "double":
            try:
                out[name] = float(d or 0)
            except ValueError:
                out[name] = 0.0
        elif kind == "stringlist":
            out[name] = [x for x in d.split(",") if x]
        else:
            out[name] = d
    return out


def make_config(defaults):
    """The settings as a QQmlPropertyMap (QML reads and writes it like Plasma's), saved on every change from QML."""
    try:
        with open(CONF) as f:
            saved = json.load(f)
    except (OSError, ValueError):
        saved = {}
    m = QQmlPropertyMap()
    for k, v in defaults.items():
        m.insert(k, saved.get(k, v))

    def save(*_):
        # a list set from QML arrives as a QJSValue
        data = {k: v.toVariant() if isinstance(v, QJSValue) else v for k, v in ((k, m.value(k)) for k in m.keys())}
        os.makedirs(os.path.dirname(CONF), exist_ok=True)
        with open(CONF + ".tmp", "w") as f:
            json.dump(data, f, indent=1)
        os.replace(CONF + ".tmp", CONF)
    m.valueChanged.connect(save)
    m._save = save          # keeps the function alive with the map
    return m


# ---- org.kde.plasma.plasmoid ---------------------------------------------------------------------------------------------
QML_IMPORT_NAME = "org.kde.plasma.plasmoid"
QML_IMPORT_MAJOR_VERSION = 1


class Containment(QObject):
    changed = Signal()

    def __init__(self):
        super().__init__()
        # ORBIT_PANEL_SECOND=1: count as a second copy (as on a second screen), which never drives the keyboard; for
        # trying the host next to the Plasma widget
        self._screen = 1 if os.environ.get("ORBIT_PANEL_SECOND") == "1" else 0

    @Property(int, notify=changed)
    def screen(self):
        return self._screen


class PlasmoidAttached(QObject):
    """What `Plasmoid.x` gives the widget: one object for every item (there is one widget)."""
    changed = Signal()
    actionsChanged = Signal()
    contextualActionsAboutToShow = Signal()

    def __init__(self):
        super().__init__()
        self._config = None
        self._location = 4          # BottomEdge
        self._form = 2              # Horizontal
        self._containment = Containment()
        self._actions = []
        self._bg = 0

    @Property(QObject, constant=True)
    def configuration(self):
        return self._config

    def _get_loc(self):
        return self._location

    def _set_loc(self, v):
        if v != self._location:
            self._location = v
            self.changed.emit()

    location = Property(int, _get_loc, _set_loc, notify=changed)

    @Property(int, notify=changed)
    def formFactor(self):
        return self._form

    @Property(QObject, constant=True)
    def containment(self):
        return self._containment

    def _get_actions(self):
        return self._actions

    def _set_actions(self, v):
        self._actions = list(v or [])
        self.actionsChanged.emit()

    contextualActions = Property("QVariantList", _get_actions, _set_actions, notify=actionsChanged)

    def _get_bg(self):
        return self._bg

    def _set_bg(self, v):
        self._bg = v

    backgroundHints = Property(int, _get_bg, _set_bg, notify=changed)

    def _get_status(self):
        return getattr(self, "_status", 2)

    def _set_status(self, v):          # the panel's to act on; here there is one copy, always on show
        self._status = v

    status = Property(int, _get_status, _set_status, notify=changed)

    @Slot(str, result=QObject)
    def internalAction(self, name):
        return None


SHARED = PlasmoidAttached()


@QmlElement
@QmlAttached(PlasmoidAttached)
class Plasmoid(QObject):
    @staticmethod
    def qmlAttachedProperties(self, o):
        return SHARED


def _plain(name, kind, default, sig):
    """A read-write property with its own notify signal (one shared signal makes bindings between them loop)."""
    key = "_" + name

    def g(self):
        return getattr(self, key, default)

    def s(self, v):
        if getattr(self, key, default) is not v:
            setattr(self, key, v)
            getattr(self, name + "Changed").emit()
    return Property(kind, g, s, notify=sig)


@QmlElement
class PlasmoidItem(QQuickItem):
    """The widget's root item. The host makes its fullRepresentation itself; the tray's tooltip reads the two texts."""
    fullRepresentationChanged = Signal()
    fullRepresentation = _plain("fullRepresentation", QQmlComponent, None, fullRepresentationChanged)
    compactRepresentationChanged = Signal()
    compactRepresentation = _plain("compactRepresentation", QQmlComponent, None, compactRepresentationChanged)
    preferredRepresentationChanged = Signal()
    preferredRepresentation = _plain("preferredRepresentation", QQmlComponent, None, preferredRepresentationChanged)
    toolTipMainTextChanged = Signal()
    toolTipMainText = _plain("toolTipMainText", str, "", toolTipMainTextChanged)
    toolTipSubTextChanged = Signal()
    toolTipSubText = _plain("toolTipSubText", str, "", toolTipSubTextChanged)
    toolTipTextFormatChanged = Signal()
    toolTipTextFormat = _plain("toolTipTextFormat", int, 0, toolTipTextFormatChanged)
    switchWidthChanged = Signal()
    switchWidth = _plain("switchWidth", int, 0, switchWidthChanged)
    switchHeightChanged = Signal()
    switchHeight = _plain("switchHeight", int, 0, switchHeightChanged)
    expandedChanged = Signal()
    expanded = _plain("expanded", bool, False, expandedChanged)
    hideOnWindowDeactivateChanged = Signal()
    hideOnWindowDeactivate = _plain("hideOnWindowDeactivate", bool, True, hideOnWindowDeactivateChanged)
    activationTogglesExpandedChanged = Signal()
    activationTogglesExpanded = _plain("activationTogglesExpanded", bool, True, activationTogglesExpandedChanged)


# ---- org.kde.plasma.plasma5support: the "executable" engine -------------------------------------------------------------
QML_IMPORT_NAME = "org.kde.plasma.plasma5support"


@QmlElement
class DataSource(QObject):
    newData = Signal(str, "QVariantMap")
    sourcesChanged = Signal()
    changed = Signal()

    def __init__(self, parent=None):
        super().__init__(parent)
        self._engine = ""
        self._interval = 0
        self._sources = []
        self._procs = {}
        self._timer = QTimer(self)
        self._timer.timeout.connect(self._again)

    def _g_engine(self):
        return self._engine

    def _s_engine(self, v):
        self._engine = v

    engine = Property(str, _g_engine, _s_engine, notify=changed)

    def _g_interval(self):
        return self._interval

    def _s_interval(self, v):
        self._interval = v
        if v > 0:
            self._timer.start(v)
        else:
            self._timer.stop()

    interval = Property(int, _g_interval, _s_interval, notify=changed)

    def _g_sources(self):
        return self._sources

    def _s_sources(self, v):
        v = list(v or [])
        for s in v:
            if s not in self._sources:
                self._run(s)
        self._sources = v
        self.sourcesChanged.emit()

    connectedSources = Property("QVariantList", _g_sources, _s_sources, notify=sourcesChanged)

    @Slot(str)
    def connectSource(self, s):
        if s not in self._sources:
            self._sources.append(s)
            self.sourcesChanged.emit()
        self._run(s)

    @Slot(str)
    def disconnectSource(self, s):
        if s in self._sources:
            self._sources.remove(s)
            self.sourcesChanged.emit()

    def _again(self):
        for s in list(self._sources):
            if s not in self._procs:
                self._run(s)

    def _run(self, s):
        if self._engine != "executable" or s in self._procs:
            return
        p = QProcess(self)
        self._procs[s] = p

        def done(code, status):
            out = bytes(p.readAllStandardOutput()).decode("utf-8", "replace")
            err = bytes(p.readAllStandardError()).decode("utf-8", "replace")
            self._procs.pop(s, None)
            p.deleteLater()
            self.newData.emit(s, {"stdout": out, "stderr": err, "exit code": code, "exit status": int(status.value)})

        p.finished.connect(done)
        p.start("/bin/sh", ["-c", s])


# ---- the tray icon: the orbit drawn small (ring = profile, core = GPU mode) -----------------------------------------------
MODE_C = {"eco": "#f2f4f7", "hybrid": "#f5d361", "ultimate": "#c9b3ff"}
PROF_C = {0: "#b5dc5a", 1: "#5fdcec", 2: "#ff5c60"}


def orbit_icon(mode, profile, awake, pending, size=64):
    pm = QPixmap(size, size)
    pm.fill(Qt.transparent)
    p = QPainter(pm)
    p.setRenderHint(QPainter.Antialiasing)
    k = size / 38.0
    p.scale(k, k)
    rect = QRectF(19 - 13, 19 - 13, 26, 26)
    for i, start in enumerate((-84, 36, 156)):
        lit = i <= profile
        pen = QPen(QColor(PROF_C.get(profile, "#5fdcec")) if lit else QColor(255, 255, 255, 40), 3.4)
        pen.setCapStyle(Qt.RoundCap)
        p.setPen(pen)
        # Qt counts angles anticlockwise from 3 o'clock in 1/16 degree; the widget counts clockwise
        p.drawArc(rect, int(-(start + 6) * 16), int(-(108 - 12) * 16))
    gi = {"eco": 0, "hybrid": 1, "ultimate": 2}.get(mode, 1)
    r = 4.8 + 2.1 * gi
    c = QColor(MODE_C.get(mode, "#f5d361"))
    p.setPen(QPen(c, 1.6))
    fill = QColor(c)
    if mode == "eco" or mode == "hybrid" and not awake:          # no dGPU running
        fill.setAlphaF(0.15)
    p.setBrush(QBrush(fill))
    p.drawEllipse(QPointF(19, 19), r, r)
    if pending:
        q = QColor(MODE_C.get(pending, "#c9b3ff"))
        p.setPen(Qt.NoPen)
        p.setBrush(q)
        p.drawEllipse(QPointF(32, 32), 4.5, 4.5)
    p.end()
    return QIcon(pm)


class Host(QObject):
    def __init__(self, app, mode, demo):
        super().__init__()
        self.app, self.mode = app, mode
        wdir = widget_dir()
        log("widget from", wdir)
        for f in ("GoogleSansFlex.ttf", "MaterialSymbolsRounded.ttf"):
            for d in ("/usr/share/fonts/gpu-orbit", os.path.join(HERE, "..", "..", "fonts")):
                if os.path.isfile(os.path.join(d, f)):
                    QFontDatabase.addApplicationFont(os.path.join(d, f))
                    break
        SHARED._config = make_config(config_defaults(wdir))
        self.engine = QQmlApplicationEngine()
        self.engine.addImportPath(os.path.join(HERE, "qml"))
        self.engine.warnings.connect(lambda ws: [log("qml:", w.toString()) for w in ws])
        comp = QQmlComponent(self.engine, QUrl.fromLocalFile(os.path.join(wdir, "contents/ui/main.qml")))
        if comp.isError():
            for e in comp.errors():
                log(e.toString())
            sys.exit(1)
        self.root = comp.create()
        if self.root is None:
            for e in comp.errors():
                log(e.toString())
            sys.exit(1)
        full = self.root.property("fullRepresentation")
        self.item = full.create(QQmlEngine_context(self.root)) if full else None
        if self.item is None:
            log("no fullRepresentation")
            sys.exit(1)
        # the widget's own window: hidden at the icon's place (tray, gnome), or shown (show)
        self.win = QQuickWindow()
        self.win.setColor(Qt.transparent)
        self.win.setFlags(Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint)
        self.item.setParentItem(self.win.contentItem())
        self.item.setHeight(38)
        self.item.setWidth(max(1.0, self.item.implicitWidth() or 135))
        self.win.resize(int(self.item.width()), 38)
        self.root.setParentItem(self.win.contentItem())
        self.root.setVisible(False)
        if mode == "show":
            self.win.show()
        self.tray = None
        if mode == "tray":
            self.tray = QSystemTrayIcon(self)
            self.tray.setToolTip("GPU Orbit")
            self.tray.activated.connect(self.activated)
            self.menu = QMenu()
            self.menu.aboutToShow.connect(self.fill_menu)
            self.tray.setContextMenu(self.menu)
            for sig in ("modeChanged", "profileChanged", "dgpuAwakeChanged", "pendingChanged"):
                getattr(self.root, sig).connect(self.redraw)
            self.redraw()
            self.wait_for_tray()
        self.claimed = False
        for sig in ("modeChanged", "profileChanged", "dgpuAwakeChanged", "pendingChanged", "hubOkChanged", "langChanged",
                    "uiFontChanged", "uiWeightChanged", "barSayChanged", "barRestChanged", "barRestColorChanged"):
            getattr(self.root, sig).connect(self.publish)
        self.bus = Bus(self)
        self.root.topBarPlaceChanged.connect(self.publish)      # moved in the settings card

    def state(self):
        """What the GNOME extension draws, and where in the top bar: the running mode (and its name, in the widget's language), the profile,
        whether the dGPU is awake, a mode queued for the reboot, whether the helper answers, and what to say for the moment instead of the
        mode ("Fn Lk", with a padlock)."""
        r = self.root
        mode = str(r.property("mode"))
        say = r.property("barSay")
        say = (say.toVariant() if hasattr(say, "toVariant") else say) or {}
        return json.dumps({"mode": mode, "name": str(r.property("barRest") or "") or call_ret(r, "tr", call_ret(r, "modeName", mode)) or mode.capitalize(),
                           "profile": r.property("profile"), "awake": bool(r.property("dgpuAwake")),
                           "pending": str(r.property("pending") or ""), "ok": bool(r.property("hubOk")),
                           "place": str(r.property("topBarPlace") or "tray"),
                           "font": str(r.property("uiFont") or ""), "weight": int(r.property("uiWeight") or 0),
                           "color": str(r.property("barRestColor") or ""),
                           "say": str(say.get("text") or ""), "sayColor": str(say.get("color") or ""), "mark": str(say.get("mark") or "")})

    def publish(self, *_):
        self.bus.State.emit(self.state())

    def claim(self, on):
        """The GNOME extension is showing the orbit (or no longer): the tray icon steps aside meanwhile."""
        self.claimed = on
        log("claimed by the GNOME extension" if on else "released by the GNOME extension")
        if self.tray:
            self.tray.setVisible(not on and QSystemTrayIcon.isSystemTrayAvailable())

    def menu_on(self, on):
        """The menu from GNOME's button: at = x, y, w, h and every screen's x, y, w, h, all as GNOME counts them. X11 counts
        in pixels of the largest scale (rounded up), and Qt divides sizes by it but not the screens' corners."""
        x, y, w, h = on["at"]
        mx, my, mw, mh = on["screens"][on["screen"]]
        for s in QGuiApplication.screens():
            g, d = s.geometry(), s.devicePixelRatio()
            k = g.width() * d / mw
            if abs(g.height() * d - mh * k) <= 3 and abs(g.x() - mx * k) <= 3 and abs(g.y() - my * k) <= 3:
                f = k / d
                return self.menu_at(round(g.x() + (x - mx) * f), round(g.y() + (y - my) * f), round(w * f), round(h * f))
        log("no X11 screen like GNOME's", on, [(s.name(), s.geometry().getRect(), s.devicePixelRatio()) for s in QGuiApplication.screens()])
        self.menu_at(x, y, w, h)

    def menu_at(self, x, y, w, h):
        """The menu from a button at (x, y, w, h) in the top bar (the extension's coordinates)."""
        s = QGuiApplication.screenAt(QPoint(int(x + w / 2), int(y + h / 2))) or QGuiApplication.primaryScreen()
        g = s.geometry()
        self.anchor_at(x, y, w, h, 3 if y + h / 2 < g.center().y() else 4)
        m = self.root.property("menuRef")
        if m is not None:
            call(self.root, "ghPoll")
            call(m, "toggle")

    def wait_for_tray(self):
        """The tray can come up after us at login (or not at all: GNOME without its AppIndicator extension)."""
        if getattr(self, "claimed", False):
            QTimer.singleShot(5000, self.wait_for_tray)
            return
        if QSystemTrayIcon.isSystemTrayAvailable():
            self.tray.show()
            log("in the tray")
            return
        if not getattr(self, "_told", False):
            log("no tray on this desktop yet: waiting for one")
            self._told = True
        QTimer.singleShot(5000, self.wait_for_tray)

    def redraw(self):
        if not self.tray:
            return
        r = self.root
        self.tray.setIcon(orbit_icon(r.property("mode"), r.property("profile"), r.property("dgpuAwake"), r.property("pending")))
        self.tray.setToolTip("GPU Orbit: " + str(r.property("mode")).capitalize())

    def anchor_at(self, x, y, w, h, location):
        """Put the hidden widget window where the icon is, so the menu opens there (Plasma's Dialog placing)."""
        SHARED.location = location
        # a window that never shows keeps the screen it began with: the menu would open on that one
        s = QGuiApplication.screenAt(QPoint(int(x + w / 2), int(y + h / 2)))
        if s is not None and self.win.screen() is not s:
            self.win.setScreen(s)
        ww, wh = int(self.item.width()), 38
        if location == 3:            # top: the widget's foot at the icon's foot
            self.win.setPosition(int(x + w / 2 - ww / 2), int(y + h - wh))
        elif location == 5:
            self.win.setPosition(int(x + w - ww), int(y))
        elif location == 6:
            self.win.setPosition(int(x), int(y))
        else:                        # bottom: the widget's top at the icon's top
            self.win.setPosition(int(x + w / 2 - ww / 2), int(y))

    def guess_anchor(self):
        """Where the tray is, as best X11 can tell: the corner of the work area nearest the cursor's panel."""
        s = QGuiApplication.screenAt(QCursor.pos()) or QGuiApplication.primaryScreen()
        g, a = s.geometry(), s.availableGeometry()
        geo = self.tray.geometry() if self.tray else None
        if geo is not None and geo.width() > 0:
            top = geo.center().y() < g.center().y()
            self.anchor_at(geo.x(), geo.y(), geo.width(), geo.height(), 3 if top else 4)
            return
        if a.y() > g.y():                                  # a panel at the top
            self.anchor_at(a.right() - 200, g.y(), 135, a.y() - g.y(), 3)
        elif a.height() < g.height():                      # at the bottom
            self.anchor_at(a.right() - 200, a.bottom() + 1, 135, g.bottom() - a.bottom(), 4)
        elif a.x() > g.x():
            self.anchor_at(g.x(), a.bottom() - 135, a.x() - g.x(), 135, 5)
        elif a.width() < g.width():
            self.anchor_at(a.right() + 1, a.bottom() - 135, g.right() - a.right(), 135, 6)
        else:
            self.anchor_at(a.right() - 200, a.bottom() - 38, 135, 38, 4)

    def activated(self, reason):
        if reason in (QSystemTrayIcon.Trigger, QSystemTrayIcon.DoubleClick):
            self.toggle_menu()
        elif reason == QSystemTrayIcon.MiddleClick:
            call(self.root, "openHelper")

    @Slot()
    def toggle_menu(self):
        if self.tray:
            self.guess_anchor()
        m = self.root.property("menuRef")
        if m is not None:
            call(self.root, "ghPoll")
            call(m, "toggle")

    def fill_menu(self):
        """The widget's right-click actions (Plasmoid.contextualActions), in the tray's menu."""
        SHARED.contextualActionsAboutToShow.emit()
        self.menu.clear()
        for a in SHARED._actions:
            if a is None:
                continue
            if a.property("isSeparator"):
                self.menu.addSeparator()
                continue
            if a.property("visible") is False:
                continue
            q = self.menu.addAction(str(a.property("text") or ""))
            q.setEnabled(bool(a.property("enabled")))
            if a.property("checkable"):
                q.setCheckable(True)
                q.setChecked(bool(a.property("checked")))
            q.triggered.connect(lambda _=False, a=a: a.trigger())
        if self.menu.isEmpty():
            self.menu.addAction("Open G-Helper").triggered.connect(lambda: call(self.root, "openHelper"))


def call(obj, name):
    """Runs a function the QML declares (Python can't see those as attributes)."""
    QMetaObject.invokeMethod(obj, name)


def call_ret(obj, name, arg):
    """The same, with one argument and the answer."""
    try:
        return QMetaObject.invokeMethod(obj, name, Qt.DirectConnection, Q_RETURN_ARG("QVariant"), Q_ARG("QVariant", arg))
    except Exception as e:          # an answer missing is no reason to stop
        log("call", name, "failed:", e)
        return None


@ClassInfo({"D-Bus Interface": "org.oliver.GpuOrbit.Panel"})
class Bus(QObject):
    """org.oliver.GpuOrbit.Panel at /org/oliver/GpuOrbit/Panel on the session bus (for the GNOME extension)."""
    State = Signal(str)

    def __init__(self, host):
        super().__init__()
        self.host = host
        c = QDBusConnection.sessionBus()
        if not c.registerService("org.oliver.GpuOrbit.Panel"):
            log("another orbit-panel has the bus name: this one runs without it")
            return
        c.registerObject("/org/oliver/GpuOrbit/Panel", self, QDBusConnection.ExportAllSlots | QDBusConnection.ExportAllSignals)

    @Slot(result=str)
    def GetState(self):
        return self.host.state()

    @Slot(int, int, int, int)
    def Toggle(self, x, y, w, h):
        self.host.menu_at(x, y, w, h)

    @Slot(str)
    def ToggleOn(self, on):
        self.host.menu_on(json.loads(on))

    @Slot(str)
    def SetPlace(self, place):
        """Orbit Setup's choice of the button's place in GNOME's top bar."""
        if place in ("start", "clock", "tray", "end"):
            SHARED._config.insert("topBarPlace", place)
            SHARED._config._save()

    @Slot()
    def Claim(self):
        self.host.claim(True)

    @Slot()
    def Release(self):
        self.host.claim(False)


def QQmlEngine_context(obj):
    from PySide6.QtQml import QQmlEngine
    return QQmlEngine.contextForObject(obj)


def main():
    args = sys.argv[1:]
    mode = args[0] if args and not args[0].startswith("-") else "tray"
    if mode not in ("tray", "show"):
        print(__doc__)
        return 2
    signal.signal(signal.SIGINT, signal.SIG_DFL)
    app = QApplication(sys.argv[:1])
    app.setQuitOnLastWindowClosed(False)
    app.setApplicationName("orbit-panel")
    app.setDesktopFileName("org.oliver.gpuorbit.panel")
    host = Host(app, mode, "--demo" in args)
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())

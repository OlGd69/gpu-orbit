// GPU Orbit in GNOME's top bar. It only draws: orbit-panel (the same QML as the Plasma widget, run by Orbit Setup)
// does the rest over D-Bus. Its State signal brings the mode and profile; a click asks it for the menu at this button;
// Claim() tells it to keep its tray icon away while this button is showing.
import GObject from 'gi://GObject';
import GLib from 'gi://GLib';
import Gio from 'gi://Gio';
import St from 'gi://St';
import Clutter from 'gi://Clutter';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as PanelMenu from 'resource:///org/gnome/shell/ui/panelMenu.js';
import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';

const NAME = 'org.oliver.GpuOrbit.Panel';
const PATH = '/org/oliver/GpuOrbit/Panel';
const IFACE = `<node><interface name="${NAME}">
  <method name="GetState"><arg type="s" direction="out"/></method>
  <method name="Toggle"><arg type="i"/><arg type="i"/><arg type="i"/><arg type="i"/></method>
  <method name="ToggleOn"><arg type="s" direction="in"/></method>
  <method name="Claim"/><method name="Release"/>
  <signal name="State"><arg type="s"/></signal>
</interface></node>`;
const Proxy = Gio.DBusProxy.makeProxyWrapper(IFACE);

// the widget's colours (main.qml)
const MODE = {eco: [0.949, 0.957, 0.969], hybrid: [0.961, 0.827, 0.380], ultimate: [0.788, 0.702, 1.0]};
const PROFILE = [[0.710, 0.863, 0.353], [0.373, 0.863, 0.925], [1.0, 0.361, 0.376]];
const STARTS = [-84, 36, 156];
const GI = {eco: 0, hybrid: 1, ultimate: 2};

const ease = t => -(Math.cos(Math.PI * t) - 1) / 2;          // InOutSine, as the widget's ring
const mix = (a, b, t) => a.map((v, i) => v + (b[i] - v) * t);

const Orbit = GObject.registerClass(
class Orbit extends PanelMenu.Button {
    _init() {
        super._init(0.5, 'GPU Orbit', true);
        this.add_style_class_name('gpu-orbit-button');
        const box = new St.BoxLayout({y_align: Clutter.ActorAlign.CENTER});
        this._area = new St.DrawingArea({width: 24, height: 24, y_align: Clutter.ActorAlign.CENTER});
        this._area.connect('repaint', a => this._paint(a));
        this._label = new St.Label({text: '', style_class: 'gpu-orbit-label', y_align: Clutter.ActorAlign.CENTER});
        box.add_child(this._area);
        box.add_child(this._label);
        this.add_child(box);
        // what is drawn, eased towards the state over 1.3 s (ring) and 1.2 s (core), as on the widget
        this._now = {fill: 0, ring: PROFILE[1], core: MODE.hybrid, gi: 1, hollow: 0};
        this._from = {...this._now};
        this._to = {...this._now};
        this._t0 = 0;
        this._tick = 0;
        this._state = null;
        this._proxy = null;
        this._watch = Gio.bus_watch_name(Gio.BusType.SESSION, NAME, Gio.BusNameWatcherFlags.NONE,
            () => this._appeared(), () => this._vanished());
        this.connect('button-press-event', (_a, ev) => this._click(ev));
        this.connect('touch-event', (_a, ev) => {
            if (ev.type() === Clutter.EventType.TOUCH_BEGIN) return this._click(ev);
            return Clutter.EVENT_PROPAGATE;
        });
        this.opacity = 128;                       // dimmed until orbit-panel answers
    }

    _appeared() {
        try {
            this._proxy = new Proxy(Gio.DBus.session, NAME, PATH);
            this._sig = this._proxy.connectSignal('State', (_p, _s, [json]) => this._take(json));
            this._proxy.ClaimRemote(() => {});
            this._proxy.GetStateRemote(([json], err) => { if (!err) this._take(json); });
        } catch (e) {
            console.warn('GPU Orbit: orbit-panel not reachable: ' + e.message);
        }
    }

    _vanished() {
        if (this._proxy && this._sig) this._proxy.disconnectSignal(this._sig);
        this._proxy = null;
        this._sig = 0;
        this.opacity = 128;
    }

    _take(json) {
        let s;
        try { s = JSON.parse(json); } catch (e) { return; }
        this._state = s;
        this._move(s.place);
        this.opacity = s.ok ? 255 : 128;
        if (this._label.text !== s.name) {
            this._label.ease({opacity: 0, duration: 220, mode: Clutter.AnimationMode.EASE_IN_CUBIC,
                onComplete: () => {
                    this._label.text = s.name;
                    this._label.ease({opacity: 255, duration: 240, mode: Clutter.AnimationMode.EASE_OUT_CUBIC});
                }});
        }
        const font = String(s.font || '').replace(/['";\\{}]/g, '');
        this._label.set_style(`color: rgb(${MODE[s.mode] ? MODE[s.mode].map(v => Math.round(v * 255)).join(',') : '245,211,97'});`
            + (font ? ` font-family: '${font}';` : '') + (s.weight > 0 ? ` font-weight: ${s.weight | 0};` : ''));
        const p = Math.max(0, Math.min(2, s.profile | 0));
        this._from = {...this._now};
        this._to = {fill: p + 1, ring: PROFILE[p], core: MODE[s.mode] || MODE.hybrid, gi: GI[s.mode] ?? 1,
                    hollow: s.mode === 'hybrid' && !s.awake ? 1 : 0};
        this._t0 = GLib.get_monotonic_time();
        if (!this._tick) this._tick = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 16, () => this._step());
    }

    // where in the top bar (the settings card's Position): after Activities, before the clock, before or after the icons
    _move(place) {
        const p = Main.panel, box = {start: p._leftBox, clock: p._centerBox, tray: p._rightBox, end: p._rightBox}[place];
        if (!box || place === this._place) return;
        this._place = place;
        this.container.get_parent()?.remove_child(this.container);
        const n = box.get_n_children();
        box.insert_child_at_index(this.container, place === 'start' ? Math.min(1, n) : place === 'end' ? n : 0);
    }

    _step() {
        const on = St.Settings.get().enable_animations;
        const t = on ? Math.min(1, (GLib.get_monotonic_time() - this._t0) / 1300000) : 1;
        const k = ease(t);
        const f = this._from, to = this._to;
        this._now = {fill: f.fill + (to.fill - f.fill) * k, ring: mix(f.ring, to.ring, k), core: mix(f.core, to.core, k),
                     gi: f.gi + (to.gi - f.gi) * k, hollow: f.hollow + (to.hollow - f.hollow) * Math.min(1, k * 2.2)};
        this._area.queue_repaint();
        if (t >= 1) { this._tick = 0; return GLib.SOURCE_REMOVE; }
        return GLib.SOURCE_CONTINUE;
    }

    _paint(area) {
        const cr = area.get_context();
        const [w, h] = area.get_surface_size();
        const k = Math.min(w, h) / 38;
        cr.scale(k, k);
        cr.translate((w / k - 38) / 2, (h / k - 38) / 2);
        const n = this._now;
        cr.setLineCap(1);                            // round
        cr.setLineWidth(3.2);
        for (let i = 0; i < 3; i++) {
            const a0 = STARTS[i] * Math.PI / 180;
            cr.setSourceRGBA(1, 1, 1, 0.12);         // the track (a touch stronger than Plasma's 9 %: GNOME's bar is darker)
            cr.arc(19, 19, 13, a0, a0 + 108 * Math.PI / 180);
            cr.stroke();
            const part = Math.max(0, Math.min(1, n.fill - i));
            if (part <= 0) continue;
            cr.setSourceRGBA(n.ring[0], n.ring[1], n.ring[2], Math.min(1, part / 0.14));
            cr.arc(19, 19, 13, a0, a0 + Math.max(0.01, 108 * part) * Math.PI / 180);
            cr.stroke();
        }
        const r = 4.8 + 2.1 * n.gi;
        cr.arc(19, 19, r, 0, 2 * Math.PI);
        cr.setSourceRGBA(n.core[0], n.core[1], n.core[2], 1 - 0.85 * n.hollow);
        cr.fillPreserve();
        cr.setLineWidth(1.5);
        cr.setSourceRGBA(n.core[0], n.core[1], n.core[2], 1);
        cr.stroke();
        if (this._state && this._state.pending) {      // a mode queued for the reboot: a dot in its colour
            const c = MODE[this._state.pending] || MODE.ultimate;
            cr.arc(33, 33, 4, 0, 2 * Math.PI);
            cr.setSourceRGBA(c[0], c[1], c[2], 1);
            cr.fill();
        }
        cr.$dispose();
    }

    _click(_ev) {
        if (!this._proxy) {
            Main.notify('GPU Orbit', 'Orbit isn\u2019t running. Open Orbit Setup to set it up.');
            return Clutter.EVENT_STOP;
        }
        const [x, y] = this.get_transformed_position();
        const [w, h] = this.get_transformed_size();
        const at = [x, y, w, h].map(Math.round);
        // orbit-panel is an X11 program, and with a fractional scale X11 has the screens elsewhere: it gets them as GNOME has them
        const lm = Main.layoutManager;
        const on = {at, screen: lm.findIndexForActor(this), screens: lm.monitors.map(m => [m.x, m.y, m.width, m.height])};
        this._proxy.ToggleOnRemote(JSON.stringify(on), (_r, err) => {
            if (err) this._proxy?.ToggleRemote(...at, () => {});         // an orbit-panel from before an update
        });
        return Clutter.EVENT_STOP;
    }

    destroy() {
        if (this._tick) GLib.source_remove(this._tick);
        this._tick = 0;
        if (this._proxy) {
            try { this._proxy.ReleaseRemote(() => {}); } catch (e) { /* gone already */ }
            if (this._sig) this._proxy.disconnectSignal(this._sig);
        }
        this._proxy = null;
        Gio.bus_unwatch_name(this._watch);
        super.destroy();
    }
});

export default class GpuOrbitExtension extends Extension {
    enable() {
        this._orbit = new Orbit();
        Main.panel.addToStatusArea(this.uuid, this._orbit, 0, 'right');
    }

    disable() {
        this._orbit?.destroy();
        this._orbit = null;
    }
}

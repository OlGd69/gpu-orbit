.pragma library
// Smart: which copy of the widget is on show. The primary screen's; while a full-screen window covers that, the next
// screen's that has one and isn't covered (screen 1, 2, 3 as Plasma numbers them). All covered: the primary's.

function same(a, b) { return !!a && !!b && Math.abs(a.x - b.x) < 2 && Math.abs(a.y - b.y) < 2 && Math.abs(a.width - b.width) < 2 && Math.abs(a.height - b.height) < 2 }

// windows: [{active, full, min, geo: its screen}], screens: [{name, x, y, width, height}] -> names of the covered ones.
// No window active (Plasma's own are in front, such as the menu, or one just closed): as before, less those without one now.
// A full-screen window stays above the panels while the active window is on another screen, not when that is beside it.
function covered(windows, screens, before) {
    const act = windows.find(w => w.active)
    const full = screens.filter(s => windows.some(w => w.full && !w.min && same(w.geo, s)))
    return full.filter(s => act ? act.full || !same(act.geo, s) : before.indexOf(s.name) >= 0).map(s => s.name)
}

// all: [[id, screen, edge, screen's name]] as the helper has them, names: the connected screens, edge: the one picked or ""
function pick(all, names, primary, edge, cov) {
    const best = {}
    for (const c of all) {
        if (c[1] < 0 || (c[3] !== "" && names.indexOf(c[3]) < 0)) continue       // its screen is unplugged
        const b = best[c[1]]
        if (!b || (c[2] === edge) > (b[2] === edge) || ((c[2] === edge) === (b[2] === edge) && c[0] < b[0])) best[c[1]] = c
    }
    const first = c => primary !== "" && c[3] === primary ? 0 : 1
    const order = Object.values(best).sort((a, b) => first(a) - first(b) || a[1] - b[1])
    const c = order.find(c => cov.indexOf(c[3]) < 0) || order[0]
    return c ? c[0] : ""
}

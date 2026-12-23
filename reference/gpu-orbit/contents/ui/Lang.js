// Nine languages, as on Windows: everything is kept and compared in English and translated only as it is drawn.
// Words.js is the Windows mod's own table (kWords, made by linux/orbit.sh strings); WordsLinux.js has what only Linux says.
// A text that isn't in either is matched against the ones with {0} and {1} ("Eco failed" is "{0} failed" with "Eco"),
// and what fills them is translated the same way. Numbers and names stay as they are.
.pragma library
.import "Words.js" as W
.import "WordsLinux.js" as L

var codes = W.codes
var names = W.names
var table = null
var templates = []
var cache = {}

function esc(s) { return s.replace(/[.*+?^${}()|[\]\\]/g, "\\$&") }

function init() {
    table = {}
    for (var k in W.words) table[k] = W.words[k]
    for (var j in L.words) table[j] = L.words[j]
    for (var t in table) {
        if (t.indexOf("{0}") < 0) continue
        var p = esc(t).replace("\\{0\\}", "(.+?)").replace("\\{1\\}", "(.+?)")
        templates.push({ re: new RegExp("^" + p + "$"), key: t, fixed: t.replace(/\{[01]\}/g, "").length })
    }
    // the most specific first: "{0} updates failed" before "{0} failed"
    templates.sort(function (a, b) { return b.fixed - a.fixed })
}

function known(s) {
    if (s === undefined) return false
    return /^[\d\s.,:%/+\-\u2013]+$/.test(s) || norm(s) in table || s in table
}

function norm(s) { return s.replace(/'/g, "\u2019").replace(/\u2026/g, "\u2026") }

// en: the English text; n: row of codes (0 English)
function tr(en, n) {
    if (en === undefined || en === null || en === "") return en === undefined || en === null ? "" : en
    en = String(en)
    if (!table) init()
    var ck = n + "\u0001" + en
    if (ck in cache) return cache[ck]
    var out = look(en, n, 0)
    cache[ck] = out
    return out
}

function pick(key, n) {
    if (n <= 0) return key
    var row = table[key]
    return row && row[n - 1] ? row[n - 1] : key
}

function look(en, n, depth) {
    var k = norm(en)
    if (k in table) return pick(k, n)
    if (en in table) return pick(en, n)
    if (depth > 2) return en
    // "65 W  ·  Good": each part on its own
    if (k.indexOf("\u00B7") >= 0) {
        var parts = k.split(/(\s*\u00B7\s*)/)
        if (parts.length > 1) return parts.map(function (p, i) { return i % 2 ? p : look(p, n, depth + 1) }).join("")
    }
    // of the templates that match, the one whose filling is known ("System updates" + "{0} failed", not
    // "System" + "{0} updates failed"), then the most specific
    var best = null, bestScore = -1
    for (var i = 0; i < templates.length; i++) {
        var m = k.match(templates[i].re)
        if (!m) continue
        var score = templates[i].fixed
        if (known(m[1]) && (m[2] === undefined || known(m[2]))) score += 1000
        if (score > bestScore) { best = { t: templates[i], m: m }; bestScore = score }
    }
    if (best) {
        var out = pick(best.t.key, n)
        var a = best.m[1] !== undefined ? look(best.m[1], n, depth + 1) : ""
        var b = best.m[2] !== undefined ? look(best.m[2], n, depth + 1) : ""
        return out.replace("{0}", a).replace("{1}", b)
    }
    return n > 0 ? en : en.replace(/'/g, "\u2019")
}

// "80 %", "80%" (Chinese, Japanese), "%80" (Turkish)
function pct(v, n) {
    var s = String(v)
    return n === 8 ? "%" + s : n >= 5 && n <= 7 ? s + "%" : s + " %"
}
// the decimal comma, where it's used
function num(v, digits, n) {
    var s = Number(v).toFixed(digits)
    return n === 0 || (n >= 5 && n <= 7) ? s : s.replace(".", ",")
}

// a language code ("de", "de_AT", "zh_TW"): its row, or -1
function of(name) {
    name = String(name || "").replace("_", "-")
    if (name.indexOf("zh") === 0)
        return /Hant|TW$|HK$|MO$/.test(name) ? 6 : 5
    var base = name.split("-")[0]
    for (var i = 0; i < codes.length; i++) if (codes[i] === base) return i
    return -1
}

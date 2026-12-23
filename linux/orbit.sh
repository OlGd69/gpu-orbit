#!/bin/bash
# GPU Orbit for Linux: project tasks, in one place (as orbit.ps1 is for Windows).
#   linux/orbit.sh strings          setup/Strings.cs -> linux/setup/strings.json; the mod's kWords -> contents/ui/Words.js (nine languages)
#   linux/orbit.sh setup [args]     run the setup from the source tree (args: --demo [again|single|auto], --remove)
#   linux/orbit.sh rpm [beta]       build the .rpm into linux/dist/ (no root); beta: the package updates from pre-releases too
#   linux/orbit.sh deb [beta]       build the .deb (Debian 13+, Ubuntu with PySide6) into linux/dist/, in a container (no root)
#   linux/orbit.sh arch [beta]      build the Arch package into linux/dist/, in a container (no root)
#   linux/orbit.sh release [beta]   build the rpm from a clean commit and put it in a new DRAFT GitHub release (beta: a
#                                   pre-release). Nothing is published: check the draft on GitHub and press Publish there.
#   linux/orbit.sh simulate <name>  a simulated laptop in place of this one (strix scar tuf g14 zenbook z13 radeon), or off;
#                                   restarts the helper. While on: linux/orbit.sh sim plug usbc|adapter|battery, charge N, restart
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
VER=$(python3 -c "import json; print(json.load(open('$ROOT/reference/gpu-orbit/metadata.json'))['KPlugin']['Version'])")
BUILD=$(python3 -c "import json; print(json.load(open('$ROOT/reference/gpu-orbit/metadata.json')).get('X-GPU-Orbit-Build', '1'))")
# the files every package takes, staged in <top>/stage/gpu-orbit-<version> (STAGE)
stage() {
    local top=$1
    "$0" strings >/dev/null
    STAGE="$top/stage/gpu-orbit-$VER"
    rm -rf "$top/stage"; mkdir -p "$STAGE"/{plasmoid,setup/qml,fonts,system,packaging}
    cp -a "$ROOT/reference/gpu-orbit/metadata.json" "$ROOT/reference/gpu-orbit/contents" "$STAGE/plasmoid/"
    find "$STAGE/plasmoid" -name __pycache__ -prune -exec rm -rf {} +
    cp "$ROOT/linux/setup/"{orbit_setup.py,strings.json,strings-linux.json} "$STAGE/setup/"
    cp "$ROOT/linux/setup/qml/"*.qml "$STAGE/setup/qml/"
    cp "$ROOT/fonts/"{GoogleSansFlex.ttf,MaterialSymbolsRounded.ttf,OFL.txt,MaterialSymbols-LICENSE.txt} "$STAGE/fonts/"
    cp "$ROOT/reference/gpu-orbit/system/"{gpu-orbit-esp{.py,.socket,@.service},gpu-orbit-eco-logout{.sh,@.service},gpu-orbit-pci-rescan.service,50-gpu-orbit-{eco-logout,rescan}.rules} "$STAGE/system/"
    cp "$ROOT/linux/packaging/"*.{desktop,svg} "$STAGE/packaging/"
    cp -a "$ROOT/linux/panel" "$STAGE/panel"
    cp -a "$ROOT/linux/gnome" "$STAGE/gnome"
    find "$STAGE/panel" -name __pycache__ -prune -exec rm -rf {} +
    cp "$ROOT/LICENSE" "$STAGE/"
}
case "${1:-}" in
strings)
    python3 -I - "$ROOT/setup/Strings.cs" "$ROOT/linux/setup/strings.json" <<'PYEND'
import json, re, sys
src = open(sys.argv[1], encoding="utf-8").read()
def arr(name):
    m = re.search(r"string\[\]\s+" + name + r"\s*=\s*\{(.*?)\};", src, re.S)
    return re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1))
t = {}
for key, body in re.findall(r'\["([\w.]+)"\]\s*=\s*new\[\]\s*\{(.*?)\}\s*,?\s*\n', src, re.S):
    vals = [json.loads('"' + v + '"') for v in re.findall(r'"((?:[^"\\]|\\.)*)"', body)]
    t[key] = vals
codes, names = arr("Codes"), arr("Names")
bad = [k for k, v in t.items() if len(v) != len(codes)]
assert not bad, bad
json.dump({"codes": codes, "names": names, "t": t}, open(sys.argv[2], "w", encoding="utf-8"), ensure_ascii=False, indent=0)
print(len(t), "texts,", len(codes), "languages")
PYEND
    # the widget's words: kWords in the Windows mod, keyed by the English text
    python3 -I - "$ROOT/windhawk/gpu-orbit.wh.cpp" "$ROOT/reference/gpu-orbit/contents/ui/Words.js" <<'PYEND'
import json, re, sys
s = open(sys.argv[1], encoding="utf-8").read()
a = s.index("kWords[][kLangCount] = {"); b = s.index("\n};", a)
rows = [[json.loads('"' + v + '"') for v in re.findall(r'L"((?:[^"\\]|\\.)*)"', r)] for r in re.findall(r'\{(L".*?)\},', s[a:b])]
assert all(len(r) == 9 for r in rows), [r[0] for r in rows if len(r) != 9]
with open(sys.argv[2], "w", encoding="utf-8") as f:
    f.write("// Made by linux/orbit.sh strings from kWords in windhawk/gpu-orbit.wh.cpp: don't edit here.\n.pragma library\n")
    f.write("var codes = " + json.dumps(["en", "de", "fr", "es", "pt", "zh-Hans", "zh-Hant", "ja", "tr"]) + ";\n")
    f.write("var names = " + json.dumps(["English", "Deutsch", "Français", "Español", "Português", "简体中文", "繁體中文", "日本語", "Türkçe"], ensure_ascii=False) + ";\n")
    f.write("var words = {\n" + ",\n".join(json.dumps(r[0], ensure_ascii=False) + ": " + json.dumps(r[1:], ensure_ascii=False) for r in rows) + "\n};\n")
print(len(rows), "widget words")
PYEND
    ;;
simulate)
    N="${2:-}"; F="$HOME/.local/share/gpu-orbit/simulate"
    case "$N" in
    off|"") rm -f "$F"; echo "simulation off" ;;
    strix|scar|tuf|g14|zenbook|z13|radeon) mkdir -p "$(dirname "$F")"; echo "$N" > "$F"; rm -f "${XDG_RUNTIME_DIR:-/tmp}/gpu-orbit/sim.json"; echo "simulating $N" ;;
    *) echo "simulate strix|scar|tuf|g14|zenbook|z13|radeon|off"; exit 2 ;;
    esac
    systemctl --user restart gpu-orbit-helper.service ;;
sim)
    shift; exec python3 -I "$ROOT/reference/gpu-orbit/contents/code/sim.py" "$@" ;;
setup)
    shift; exec python3 -I "$ROOT/linux/setup/orbit_setup.py" "$@" ;;
rpm)
    # stage the files the spec takes, as a tarball, then rpmbuild into linux/dist (no root)
    TOP="$ROOT/linux/dist/rpmbuild"; rm -rf "$TOP"; mkdir -p "$TOP"/{SOURCES,SPECS}; stage "$TOP"
    tar -C "$TOP/stage" -czf "$TOP/SOURCES/gpu-orbit-$VER.tar.gz" "gpu-orbit-$VER"
    CH=(); [ "${2:-}" = beta ] && CH=(--define "orbit_channel beta")       # none: the normal channel (an empty define fails)
    rpmbuild -bb --define "_topdir $TOP" --define "orbit_version $VER" --define "orbit_build $BUILD" "${CH[@]}" \
        "$ROOT/linux/packaging/gpu-orbit.spec" >"$TOP/build.log" 2>&1 \
        || { tail -20 "$TOP/build.log"; exit 1; }
    mkdir -p "$ROOT/linux/dist"
    find "$TOP/RPMS" -name '*.rpm' -exec cp {} "$ROOT/linux/dist/" \;
    ls -la "$ROOT/linux/dist/"*.rpm ;;
deb)
    # a .deb for Debian 13+ and Ubuntu with PySide6 (24.04 has none), built in a Debian 13 container (no root here)
    TOP="$ROOT/linux/dist/debbuild"; rm -rf "$TOP"; mkdir -p "$TOP"; stage "$TOP"
    PKG="$TOP/root"; sh "$ROOT/linux/packaging/layout.sh" "$STAGE" "$PKG" /usr/libexec /usr/lib/systemd/system "$([ "${2:-}" = beta ] && echo beta || true)"
    install -d "$PKG/DEBIAN"
    sed "s/@VERSION@/$VER-$BUILD/; s/@SIZE@/$(du -sk "$PKG" | cut -f1)/" "$ROOT/linux/packaging/deb/control" > "$PKG/DEBIAN/control"
    install -m 0755 "$ROOT/linux/packaging/deb/"{postinst,prerm,postrm} "$PKG/DEBIAN/"
    podman run --rm -v "$TOP:/b:Z" docker.io/library/debian:trixie dpkg-deb --root-owner-group --build /b/root "/b/gpu-orbit_$VER-${BUILD}_all.deb" >/dev/null
    cp "$TOP/gpu-orbit_$VER-${BUILD}_all.deb" "$ROOT/linux/dist/"
    ls -la "$ROOT/linux/dist/gpu-orbit_$VER-${BUILD}_all.deb" ;;
arch)
    # a pacman package from linux/packaging/arch/PKGBUILD, built in an Arch container as an unprivileged user
    TOP="$ROOT/linux/dist/archbuild"; rm -rf "$TOP"; mkdir -p "$TOP"; stage "$TOP"
    tar -C "$TOP/stage" -czf "$TOP/gpu-orbit-$VER.tar.gz" "gpu-orbit-$VER"
    cp "$ROOT/linux/packaging/layout.sh" "$ROOT/linux/packaging/arch/gpu-orbit.install" "$TOP/"
    sed "s/@VERSION@/$VER/; s/@BUILD@/$BUILD/; s/@CHANNEL@/$([ "${2:-}" = beta ] && echo beta || true)/" "$ROOT/linux/packaging/arch/PKGBUILD" > "$TOP/PKGBUILD"
    podman run --rm -v "$TOP:/b:Z" docker.io/archlinux/archlinux:latest bash -c \
        'pacman -Sy --noconfirm --needed base-devel >/dev/null 2>&1 && useradd -m b && chown -R b /b && su b -c "cd /b && makepkg -d --noconfirm" >/b/build.log 2>&1; rc=$?; chown -R 0:0 /b; exit $rc' \
        || { tail -20 "$TOP/build.log"; exit 1; }
    cp "$TOP"/gpu-orbit-*.pkg.tar.zst "$ROOT/linux/dist/"
    ls -la "$ROOT/linux/dist/"gpu-orbit-*.pkg.tar.zst ;;
release)
    # Fedora's file in a GitHub release, as `orbit.ps1 release` does for Windows: built from a commit, as a draft
    [ -z "$(git -C "$ROOT" status --porcelain)" ] || { echo "There are changes that aren't committed: a release is built from a commit."; exit 1; }
    BETA="${2:-}"
    rm -f "$ROOT/linux/dist/"*.rpm "$ROOT/linux/dist/"*.deb "$ROOT/linux/dist/"*.pkg.tar.zst
    "$0" rpm $BETA >/dev/null; "$0" deb $BETA >/dev/null; "$0" arch $BETA >/dev/null
    RPM=$(ls "$ROOT/linux/dist/"gpu-orbit-*.noarch.rpm | head -1)
    DEB=$(ls "$ROOT/linux/dist/"gpu-orbit_*_all.deb | head -1)
    PKG=$(ls "$ROOT/linux/dist/"gpu-orbit-*-any.pkg.tar.zst | head -1)
    TAG="plasma-$VER-$BUILD${BETA:+-beta}"
    NOTE="GPU Orbit for Plasma $VER build $BUILD${BETA:+ (beta)}, from commit $(git -C "$ROOT" rev-parse --short HEAD). Install on Fedora: sudo dnf install ./$(basename "$RPM"). Debian 13 or Ubuntu with PySide6: sudo apt install ./$(basename "$DEB"). Arch: sudo pacman -U $(basename "$PKG"). Then open Orbit Setup."
    gh release create "$TAG" "$RPM" "$DEB" "$PKG" -R "$(git -C "$ROOT" remote get-url origin | sed -E 's#(git@github.com:|https://github.com/)##; s#\.git$##')" \
        --draft ${BETA:+--prerelease} --target "$(git -C "$ROOT" rev-parse HEAD)" --title "Orbit for Plasma $VER build $BUILD${BETA:+ beta}" --notes "$NOTE"
    echo "Draft made. Its files: $(basename "$RPM"), $(basename "$DEB"), $(basename "$PKG"). Publish it on GitHub when it's right." ;;
*)
    sed -n 2,12p "$0"; exit 2 ;;
esac

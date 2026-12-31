#!/bin/bash
# GPU Orbit for Linux: project tasks, in one place (as orbit.ps1 is for Windows).
#   linux/orbit.sh strings          setup/Strings.cs -> linux/setup/strings.json; the mod's kWords -> contents/ui/Words.js (nine languages)
#   linux/orbit.sh setup [args]     run the setup from the source tree (args: --demo [again|single|auto], --remove)
#   linux/orbit.sh rpm [beta]       build the .rpm into linux/dist/ (no root); beta: the package updates from pre-releases too
#   linux/orbit.sh deb [beta]       build the .deb (Debian 13+, Ubuntu with PySide6) into linux/dist/, in a container (no root)
#   linux/orbit.sh arch [beta]      build the Arch package into linux/dist/, in a container (no root)
#   linux/orbit.sh public [message] the public copy of HEAD on the branch "public" (what PRIVATE lists left out; stops on
#                                   any of its ~ patterns), as `orbit.ps1 public` makes it. Push it yourself:
#                                   git push public refs/heads/public:refs/heads/main
#   linux/orbit.sh release [beta]   build the three packages from HEAD, once the public repo has exactly its public copy, into
#                                   a new DRAFT release there (beta: a pre-release). Nothing is published: check it, then publish.
#                                   This is for a Linux-only update; every other release has the files for both systems:
#   linux/orbit.sh release [beta] v0.48.0.13   the same, but into the Windows release with that tag, while it is still a draft
#   linux/orbit.sh simulate <name>  a simulated laptop in place of this one (strix scar tuf g14 zenbook z13 radeon), or off;
#                                   restarts the helper. While on: linux/orbit.sh sim plug usbc|adapter|battery, charge N, restart
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
VER=$(python3 -c "import json; print(json.load(open('$ROOT/reference/gpu-orbit/metadata.json'))['KPlugin']['Version'])")
BUILD=$(python3 -c "import json; print(json.load(open('$ROOT/reference/gpu-orbit/metadata.json')).get('X-GPU-Orbit-Build', '1'))")
# The public repo gets commits of its own (this repo's history has the working notes): the files of HEAD without what PRIVATE
# lists, from git's objects, so nothing here is touched. The same tree as `orbit.ps1 public` makes from the same commit.
public_tree() {
    [ -f "$ROOT/PRIVATE" ] || { echo "This is the public copy already." >&2; return 1; }
    [ -z "$(git -C "$ROOT" status --porcelain)" ] || { echo "There are changes that aren't committed: the public copy is made from a commit." >&2; return 1; }
    local gd idx tree p t hits found=""
    gd=$(git -C "$ROOT" rev-parse --absolute-git-dir); idx="$gd/public-index"
    rm -f "$idx"
    GIT_INDEX_FILE="$idx" git -C "$ROOT" read-tree HEAD
    while IFS= read -r p; do
        GIT_INDEX_FILE="$idx" git -C "$ROOT" rm -r -q --cached -- "$p" >/dev/null || { rm -f "$idx"; echo "PRIVATE lists $p, which isn't here." >&2; return 1; }
    done < <(sed 's/^[[:space:]]*//; s/[[:space:]]*$//' "$ROOT/PRIVATE" | grep -v -e '^$' -e '^#' -e '^~')
    # .gitignore names them too: only its part about build output goes along
    p=$(git -C "$ROOT" show HEAD:.gitignore | sed -n '/# build output/,$p' | git -C "$ROOT" hash-object -w --no-filters --stdin)
    GIT_INDEX_FILE="$idx" git -C "$ROOT" update-index --cacheinfo "100644,$p,.gitignore"
    tree=$(GIT_INDEX_FILE="$idx" git -C "$ROOT" write-tree); rm -f "$idx"
    [ -n "$tree" ] || { echo "git made no copy." >&2; return 1; }
    while IFS= read -r t; do
        set +e; hits=$(git -C "$ROOT" grep -n -I -P -e "$t" "$tree" --); rc=$?; set -e
        [ "$rc" -le 1 ] || { echo "git can't look for: $t" >&2; return 1; }
        [ -z "$hits" ] || found+="${hits//$tree:/  }"$'\n'
    done < <(grep '^[[:space:]]*~' "$ROOT/PRIVATE" | sed 's/^[[:space:]]*~//; s/^[[:space:]]*//; s/[[:space:]]*$//')
    if [ -n "$found" ]; then printf '%s' "$found" >&2; echo "These would show the working notes or a private detail: nothing was made." >&2; return 1; fi
    echo "$tree"
}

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
    cp "$ROOT/reference/gpu-orbit/system/"{gpu-orbit-esp{.py,.socket,@.service},gpu-orbit-eco-logout{.sh,@.service},gpu-orbit-boot-display{.sh,.service},gpu-orbit-pci-rescan.service,50-gpu-orbit-{eco-logout,rescan}.rules} "$STAGE/system/"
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
rows = [[json.loads('"' + v + '"') for v in re.findall(r'L"((?:[^"\\]|\\.)*)"', r)] for r in re.findall(r'\{((?:L"(?:[^"\\]|\\.)*"\s*,?\s*)+)\}', s[a:b])]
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
public)
    tree=$(public_tree)
    git -C "$ROOT" remote | grep -qx public && git -C "$ROOT" fetch -q public
    before=$(git -C "$ROOT" rev-parse --verify -q public/main || true)
    if [ -n "$before" ] && [ "$(git -C "$ROOT" rev-parse "$before^{tree}")" = "$tree" ]; then echo "The public repo has all of this already."; exit 0; fi
    msg="${2:-GPU Orbit for Plasma $VER build $BUILD}"
    new=$(GIT_AUTHOR_NAME=Oliver GIT_AUTHOR_EMAIL=171066858+OlGd69@users.noreply.github.com GIT_COMMITTER_NAME=Oliver \
          GIT_COMMITTER_EMAIL=171066858+OlGd69@users.noreply.github.com git -C "$ROOT" commit-tree "$tree" ${before:+-p "$before"} -m "$msg")
    git -C "$ROOT" branch -f public "$new" >/dev/null
    echo "The public copy is ready on the branch 'public': ${new:0:7}, $(git -C "$ROOT" ls-tree -r --name-only "$new" | wc -l) files, $(git -C "$ROOT" rev-list --count "$new") commit(s)."
    echo "Push it: git push public refs/heads/public:refs/heads/main" ;;
release)
    BETA=""; INTO=""
    for a in "${@:2}"; do
        case "$a" in beta) BETA=beta ;; v[0-9]*) INTO="$a" ;; *) echo "release [beta] [v<the Windows draft's version>], not: $a"; exit 1 ;; esac
    done
    # what people download is built from what they can read: only once the public repo has exactly this source
    git -C "$ROOT" remote | grep -qx public || { echo "There is no public repo yet: git remote add public <its address>"; exit 1; }
    URL=$(git -C "$ROOT" remote get-url public | sed -E 's#\.git$##')
    PUB=$(echo "$URL" | sed -E 's#^(git@github.com:|https://github.com/)##')
    ASKS=$(sed -n 's/^REPO = "\(.*\)"/\1/p' "$ROOT/reference/gpu-orbit/contents/code/releases.py")
    [ "$PUB" = "$ASKS" ] || { echo "Orbit looks for new versions in $ASKS (releases.py), not in $PUB."; exit 1; }
    if [ -n "$INTO" ]; then
        # both updaters read a shared release: Windows by its tag (v...), Linux by the names of the files
        IS=$(gh release view "$INTO" -R "$PUB" --json isDraft,isPrerelease,assets \
            -q '"\(.isDraft) \(.isPrerelease) \([.assets[].name] | index("OrbitSetup.exe") != null)"') || { echo "There is no release $INTO in $PUB."; exit 1; }
        read -r DRAFT PRE WIN <<< "$IS"
        [ "$DRAFT" = true ] || { echo "$INTO is published already: files are only added to a draft."; exit 1; }
        [ "$WIN" = true ] || { echo "$INTO has no OrbitSetup.exe."; exit 1; }
        [ "$PRE" = "$([ -n "$BETA" ] && echo true || echo false)" ] || { echo "$INTO and these packages have to be both beta or both not (pre-release: $PRE)."; exit 1; }
    fi
    # the packages regenerate the translations: they have to come out as committed, or what ships isn't what is public
    "$0" strings >/dev/null
    [ -z "$(git -C "$ROOT" status --porcelain)" ] || { git -C "$ROOT" status --short; echo "Making the translations changed these: commit them, then linux/orbit.sh public."; exit 1; }
    tree=$(public_tree)
    # every public release has a version number of its own, builds only count the work between two of them. 2.0, 3.0: both systems, with
    # the same number, into the Windows draft. 2.1: only one of them
    if [ -n "$INTO" ]; then
        case "$INTO" in v"$VER".*) ;; *) echo "$INTO and these packages ($VER) need the same version number."; exit 1 ;; esac
    else
        case "$VER" in *.0) echo "$VER is a release for both systems: release [beta] v<the Windows draft's version>. One for Linux alone is the next point number."; exit 1 ;; esac
    fi
    ! gh api "repos/$PUB/releases" --paginate -q '.[] | select(.draft | not) | .tag_name, .assets[].name' | grep -qE "^(gpu-orbit[-_]${VER//./\\.}-|v${VER//./\\.}\.)" \
        || { echo "$VER is public already: raise the version in reference/gpu-orbit/metadata.json and set the build to 1."; exit 1; }
    git -C "$ROOT" fetch -q public
    [ "$(git -C "$ROOT" rev-parse 'public/main^{tree}')" = "$tree" ] || { echo "The public repo doesn't have this source: linux/orbit.sh public, then push it."; exit 1; }
    PUBC=$(git -C "$ROOT" rev-parse public/main)
    rm -f "$ROOT/linux/dist/"*.rpm "$ROOT/linux/dist/"*.deb "$ROOT/linux/dist/"*.pkg.tar.zst
    "$0" rpm $BETA >/dev/null; "$0" deb $BETA >/dev/null; "$0" arch $BETA >/dev/null
    RPM=$(ls "$ROOT/linux/dist/"gpu-orbit-*.noarch.rpm | head -1)
    DEB=$(ls "$ROOT/linux/dist/"gpu-orbit_*_all.deb | head -1)
    PKG=$(ls "$ROOT/linux/dist/"gpu-orbit-*-any.pkg.tar.zst | head -1)
    if [ -n "$INTO" ]; then
        gh release upload "$INTO" "$RPM" "$DEB" "$PKG" -R "$PUB"
        echo "Added to the draft $INTO in $PUB: $(basename "$RPM"), $(basename "$DEB"), $(basename "$PKG"). Publish it when it's right."
        exit 0
    fi
    NAME="$VER$([ "$BUILD" -le 1 ] || echo " build $BUILD")"
    TAG="plasma-${NAME/ build /-}${BETA:+-beta}"
    NOTE="GPU Orbit for Linux $NAME${BETA:+ (beta)}, from commit ${PUBC:0:7}. Fedora: sudo dnf install ./$(basename "$RPM"). Debian 13 or Ubuntu 26.04 and later: sudo apt install ./$(basename "$DEB"). Arch: sudo pacman -U $(basename "$PKG"). Then open Orbit Setup."
    gh release create "$TAG" "$RPM" "$DEB" "$PKG" -R "$PUB" --draft ${BETA:+--prerelease} --target "$PUBC" \
        --title "Orbit for Linux${BETA:+ Beta} $NAME" --notes "$NOTE"
    echo "Draft made in $PUB. Its files: $(basename "$RPM"), $(basename "$DEB"), $(basename "$PKG"). Publish it when it's right." ;;
*)
    sed -n 2,12p "$0"; exit 2 ;;
esac

#!/bin/sh
# Puts GPU Orbit's files in a package's root, for the .deb and Arch builds (the rpm spec does the same in %install).
#   layout.sh <stage> <root> <libexecdir> <unitdir> [beta]
# <stage> is the tree `linux/orbit.sh` stages (plasmoid/, setup/, fonts/, system/, packaging/, LICENSE).
set -eu
S=$1; R=$2; LIBEXEC=$3; UNITDIR=$4; CHANNEL=${5:-}
P=$R/usr/share/plasma/plasmoids/org.oliver.gpuorbit
install -d "$P"
cp -a "$S/plasmoid/metadata.json" "$S/plasmoid/contents" "$P/"
# the packaged build's channel: "" (normal) or beta; updates come from GitHub releases (releases.py), not a clone
sed -i "s/\"X-GPU-Orbit-Build\"/\"X-GPU-Orbit-Channel\": \"$CHANNEL\",\n    \"X-GPU-Orbit-Build\"/" "$P/metadata.json"
install -d "$R/usr/share/gpu-orbit/setup/qml"
install -m 0644 "$S/setup/orbit_setup.py" "$S/setup/strings.json" "$S/setup/strings-linux.json" "$R/usr/share/gpu-orbit/setup/"
install -m 0644 "$S"/setup/qml/*.qml "$R/usr/share/gpu-orbit/setup/qml/"
install -d "$R/usr/share/gpu-orbit/panel"
cp -a "$S/panel/." "$R/usr/share/gpu-orbit/panel/"
chmod -R u+rwX,go+rX,go-w "$R/usr/share/gpu-orbit/panel"
install -d "$R/usr/bin"
cat > "$R/usr/bin/orbit-panel" <<'SH'
#!/bin/sh
exec /usr/bin/python3 -I /usr/share/gpu-orbit/panel/orbit_panel.py "$@"
SH
install -d "$R/usr/share/gnome-shell/extensions"
cp -a "$S/gnome/gpu-orbit@oliver.github.io" "$R/usr/share/gnome-shell/extensions/"
chmod -R u+rwX,go+rX,go-w "$R/usr/share/gnome-shell/extensions/gpu-orbit@oliver.github.io"
install -d "$R/usr/share/fonts/gpu-orbit"
install -m 0644 "$S"/fonts/*.ttf "$R/usr/share/fonts/gpu-orbit/"
install -d "$R/usr/bin"
cat > "$R/usr/bin/orbit-setup" <<'SH'
#!/bin/sh
GPU_ORBIT_SHARE=/usr/share/gpu-orbit exec /usr/bin/python3 -I /usr/share/gpu-orbit/setup/orbit_setup.py "$@"
SH
chmod 0755 "$R/usr/bin/orbit-setup" "$R/usr/bin/orbit-panel"
install -D -m 0644 "$S/packaging/org.oliver.gpuorbit.setup.desktop" "$R/usr/share/applications/org.oliver.gpuorbit.setup.desktop"
install -D -m 0644 "$S/packaging/org.oliver.gpuorbit.svg" "$R/usr/share/icons/hicolor/scalable/apps/org.oliver.gpuorbit.svg"
install -D -m 0755 "$S/system/gpu-orbit-esp.py" "$R$LIBEXEC/gpu-orbit/gpu-orbit-esp.py"
install -D -m 0644 "$S/system/gpu-orbit-esp.socket" "$R$UNITDIR/gpu-orbit-esp.socket"
sed "s|/usr/local/lib/gpu-orbit/gpu-orbit-esp.py|$LIBEXEC/gpu-orbit/gpu-orbit-esp.py|" "$S/system/gpu-orbit-esp@.service" > "$R$UNITDIR/gpu-orbit-esp@.service"
chmod 0644 "$R$UNITDIR/gpu-orbit-esp@.service"
# Eco at logout and the dGPU's PCI rescan: root units the widget starts through polkit (only these, only "start")
install -D -m 0755 "$S/system/gpu-orbit-eco-logout.sh" "$R$LIBEXEC/gpu-orbit/gpu-orbit-eco-logout.sh"
sed "s|/usr/local/lib/gpu-orbit/gpu-orbit-eco-logout.sh|$LIBEXEC/gpu-orbit/gpu-orbit-eco-logout.sh|" "$S/system/gpu-orbit-eco-logout@.service" > "$R$UNITDIR/gpu-orbit-eco-logout@.service"
install -m 0644 "$S/system/gpu-orbit-pci-rescan.service" "$R$UNITDIR/gpu-orbit-pci-rescan.service"
chmod 0644 "$R$UNITDIR/gpu-orbit-eco-logout@.service"
# the display driver for Ultimate after an unfinished Eco: on from the start, does nothing in any other case
install -D -m 0755 "$S/system/gpu-orbit-boot-display.sh" "$R$LIBEXEC/gpu-orbit/gpu-orbit-boot-display.sh"
sed "s|/usr/local/lib/gpu-orbit/gpu-orbit-boot-display.sh|$LIBEXEC/gpu-orbit/gpu-orbit-boot-display.sh|" "$S/system/gpu-orbit-boot-display.service" > "$R$UNITDIR/gpu-orbit-boot-display.service"
chmod 0644 "$R$UNITDIR/gpu-orbit-boot-display.service"
install -d "$R$UNITDIR/graphical.target.wants"
ln -s ../gpu-orbit-boot-display.service "$R$UNITDIR/graphical.target.wants/gpu-orbit-boot-display.service"
install -d "$R/usr/share/polkit-1/rules.d"
install -m 0644 "$S/system/50-gpu-orbit-eco-logout.rules" "$S/system/50-gpu-orbit-rescan.rules" "$R/usr/share/polkit-1/rules.d/"
install -D -m 0644 "$S/LICENSE" "$R/usr/share/licenses/gpu-orbit/LICENSE"
install -m 0644 "$S/fonts/OFL.txt" "$S/fonts/MaterialSymbols-LICENSE.txt" "$R/usr/share/licenses/gpu-orbit/"

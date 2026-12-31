# GPU Orbit for Linux. Built by `linux/orbit.sh rpm` from the repo; version and build come from the widget's metadata.json.
# Everything is put in place here but stays off until "Install" in Orbit Setup turns on what was chosen, for that user.
# The one root part that is on from the start, gpu-orbit-esp.socket, only answers members of wheel/sudo/admin and writes nothing
# until the setup asks (dual boot over the EFI partition; system/gpu-orbit-esp.py). gpu-orbit-boot-display.service runs at boot too, and
# only acts when Ultimate meets a leftover Eco block (no display driver, a broken picture).
Name:           gpu-orbit
Version:        %{orbit_version}
Release:        %{orbit_build}%{?dist}
Summary:        GPU mode, power profile and battery for ASUS laptops, in the panel
License:        GPL-3.0-only AND OFL-1.1 AND Apache-2.0
URL:            https://github.com/OlGd69/gpu-orbit
Source0:        gpu-orbit-%{version}.tar.gz
BuildArch:      noarch
BuildRequires:  systemd-rpm-macros
Requires:       python3
Requires:       python3-pyside6
Requires:       python3dist(pygobject)
# pictures as icons of one's own buttons (Fedora; openSUSE)
Recommends:     gdk-pixbuf2
Recommends:     librsvg2
Recommends:     typelib(GdkPixbuf)
Requires:       glib2
Requires:       systemd
Requires:       /usr/bin/pkexec
Recommends:     ntfs-3g
Recommends:     kf6-kpackage
# outside Plasma (orbit-panel, the tray route) the widget's QML needs this; Plasma brings it itself
Recommends:     qt6-qt5compat
Recommends:     xcb-util-cursor

%description
Orbit shows the GPU mode, the power profile and the battery of an ASUS laptop in the desktop's panel, and changes them
through G-Helper and asusctl. Orbit Setup turns it on for each user, and can share the charge limit and battery history
with Orbit on Windows on the same laptop.

%prep
%setup -q

%build

%install
install -d %{buildroot}%{_datadir}/plasma/plasmoids/org.oliver.gpuorbit
cp -a plasmoid/metadata.json plasmoid/contents %{buildroot}%{_datadir}/plasma/plasmoids/org.oliver.gpuorbit/
# the packaged build's channel: "" (normal) or beta; updates come from GitHub releases (releases.py), not a clone
sed -i 's/"X-GPU-Orbit-Build"/"X-GPU-Orbit-Channel": "%{?orbit_channel}",\n    "X-GPU-Orbit-Build"/' %{buildroot}%{_datadir}/plasma/plasmoids/org.oliver.gpuorbit/metadata.json
install -d %{buildroot}%{_datadir}/gpu-orbit/setup/qml
install -m 0644 setup/orbit_setup.py setup/strings.json setup/strings-linux.json %{buildroot}%{_datadir}/gpu-orbit/setup/
install -m 0644 setup/qml/*.qml %{buildroot}%{_datadir}/gpu-orbit/setup/qml/
install -d %{buildroot}%{_datadir}/fonts/gpu-orbit
install -m 0644 fonts/*.ttf %{buildroot}%{_datadir}/fonts/gpu-orbit/
install -d %{buildroot}%{_bindir}
cat > %{buildroot}%{_bindir}/orbit-setup <<'SH'
#!/bin/sh
GPU_ORBIT_SHARE=/usr/share/gpu-orbit exec /usr/bin/python3 -I /usr/share/gpu-orbit/setup/orbit_setup.py "$@"
SH
chmod 0755 %{buildroot}%{_bindir}/orbit-setup
install -d %{buildroot}%{_datadir}/gpu-orbit/panel
cp -a panel/. %{buildroot}%{_datadir}/gpu-orbit/panel/
cat > %{buildroot}%{_bindir}/orbit-panel <<'SH'
#!/bin/sh
exec /usr/bin/python3 -I /usr/share/gpu-orbit/panel/orbit_panel.py "$@"
SH
chmod 0755 %{buildroot}%{_bindir}/orbit-panel
install -d %{buildroot}%{_datadir}/gnome-shell/extensions
cp -a gnome/gpu-orbit@oliver.github.io %{buildroot}%{_datadir}/gnome-shell/extensions/
install -D -m 0644 packaging/org.oliver.gpuorbit.setup.desktop %{buildroot}%{_datadir}/applications/org.oliver.gpuorbit.setup.desktop
install -D -m 0644 packaging/org.oliver.gpuorbit.svg %{buildroot}%{_datadir}/icons/hicolor/scalable/apps/org.oliver.gpuorbit.svg
install -D -m 0755 system/gpu-orbit-esp.py %{buildroot}%{_libexecdir}/gpu-orbit/gpu-orbit-esp.py
install -D -m 0644 system/gpu-orbit-esp.socket %{buildroot}%{_unitdir}/gpu-orbit-esp.socket
sed 's|/usr/local/lib/gpu-orbit/gpu-orbit-esp.py|%{_libexecdir}/gpu-orbit/gpu-orbit-esp.py|' system/gpu-orbit-esp@.service > %{buildroot}%{_unitdir}/gpu-orbit-esp@.service
chmod 0644 %{buildroot}%{_unitdir}/gpu-orbit-esp@.service
install -D -m 0755 system/gpu-orbit-eco-logout.sh %{buildroot}%{_libexecdir}/gpu-orbit/gpu-orbit-eco-logout.sh
sed 's|/usr/local/lib/gpu-orbit/gpu-orbit-eco-logout.sh|%{_libexecdir}/gpu-orbit/gpu-orbit-eco-logout.sh|' system/gpu-orbit-eco-logout@.service > %{buildroot}%{_unitdir}/gpu-orbit-eco-logout@.service
chmod 0644 %{buildroot}%{_unitdir}/gpu-orbit-eco-logout@.service
install -m 0644 system/gpu-orbit-pci-rescan.service %{buildroot}%{_unitdir}/gpu-orbit-pci-rescan.service
install -D -m 0755 system/gpu-orbit-boot-display.sh %{buildroot}%{_libexecdir}/gpu-orbit/gpu-orbit-boot-display.sh
sed 's|/usr/local/lib/gpu-orbit/gpu-orbit-boot-display.sh|%{_libexecdir}/gpu-orbit/gpu-orbit-boot-display.sh|' system/gpu-orbit-boot-display.service > %{buildroot}%{_unitdir}/gpu-orbit-boot-display.service
chmod 0644 %{buildroot}%{_unitdir}/gpu-orbit-boot-display.service
install -d %{buildroot}%{_unitdir}/graphical.target.wants
ln -s ../gpu-orbit-boot-display.service %{buildroot}%{_unitdir}/graphical.target.wants/gpu-orbit-boot-display.service
install -d %{buildroot}%{_datadir}/polkit-1/rules.d
install -m 0644 system/50-gpu-orbit-eco-logout.rules system/50-gpu-orbit-rescan.rules %{buildroot}%{_datadir}/polkit-1/rules.d/

%post
if [ $1 -eq 1 ]; then
    systemctl daemon-reload >/dev/null 2>&1 || :
    systemctl enable --now gpu-orbit-esp.socket >/dev/null 2>&1 || :
fi

%preun
if [ $1 -eq 0 ]; then
    systemctl disable --now gpu-orbit-esp.socket >/dev/null 2>&1 || :
fi

%postun
# the scripts approved for buttons of the menu ("Run as admin"): made at run time (scripts_root.py), so not the package's own files
if [ $1 -eq 0 ]; then rm -rf /usr/local/lib/gpu-orbit/scripts /usr/local/lib/gpu-orbit/run-script /etc/systemd/system/gpu-orbit-script@.service /etc/systemd/system/gpu-orbit-script-drop@.service /etc/polkit-1/rules.d/50-gpu-orbit-scripts.rules || :; fi
systemctl daemon-reload >/dev/null 2>&1 || :

%files
%license LICENSE fonts/OFL.txt fonts/MaterialSymbols-LICENSE.txt
%{_bindir}/orbit-setup
%{_bindir}/orbit-panel
%{_datadir}/gpu-orbit
%{_datadir}/gnome-shell/extensions/gpu-orbit@oliver.github.io
%{_datadir}/plasma/plasmoids/org.oliver.gpuorbit
%{_datadir}/fonts/gpu-orbit
%{_datadir}/applications/org.oliver.gpuorbit.setup.desktop
%{_datadir}/icons/hicolor/scalable/apps/org.oliver.gpuorbit.svg
%{_libexecdir}/gpu-orbit
%{_unitdir}/gpu-orbit-esp.socket
%{_unitdir}/gpu-orbit-esp@.service
%{_unitdir}/gpu-orbit-eco-logout@.service
%{_unitdir}/gpu-orbit-pci-rescan.service
%{_unitdir}/gpu-orbit-boot-display.service
%{_unitdir}/graphical.target.wants/gpu-orbit-boot-display.service
%{_datadir}/polkit-1/rules.d/50-gpu-orbit-eco-logout.rules
%{_datadir}/polkit-1/rules.d/50-gpu-orbit-rescan.rules

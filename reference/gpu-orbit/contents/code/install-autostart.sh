#!/bin/sh
# Makes G-Helper's own login autostart start it tray-less.
#
# G-Helper (re)writes ~/.config/autostart/ghelper.desktop on every launch, so editing that file
# doesn't stick. Plasma runs it through systemd's generated unit app-ghelper@autostart.service,
# and a user drop-in on that unit survives the rewrites. If G-Helper's "run at startup" is turned
# off, the unit isn't generated and this drop-in does nothing, so G-Helper's setting still wins.
#
# Idempotent; run by the widget on load. No root needed.
# Paths are this copy's own: the per-user widget, or the system one the package installs.
HERE=$(cd "$(dirname "$0")" && pwd)
D="${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user/app-ghelper@autostart.service.d"
F="$D/gpu-orbit-notray.conf"
S="$HERE/ghelper-notray.sh"
WANT=$(cat <<EOF
# Written by the GPU Orbit widget (install-autostart.sh). Delete this file to undo.
# Starts G-Helper behind a filtered session-bus proxy so its tray icon never reaches Plasma.
# Falls back to plain G-Helper if the widget is uninstalled.
[Service]
ExecStart=
ExecStart=/bin/sh -c 'f="$S"; [ -f "\$\$f" ] && exec /bin/sh "\$\$f" --tray; exec /opt/ghelper/ghelper --tray'
SyslogIdentifier=ghelper
EOF
)
if [ ! -f "$F" ] || [ "$(cat "$F")" != "$WANT" ]; then
    mkdir -p "$D" && printf '%s\n' "$WANT" > "$F" && systemctl --user daemon-reload
    echo "installed $F"
fi

# The helper service (helper.py): the widget's readings and the Fn+Esc listener, one process from login.
# It replaces gpu-orbit-fnesc.service (v1.82), which is removed here. Delete the unit to undo.
OLD="${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user/gpu-orbit-fnesc.service"
if [ -f "$OLD" ]; then
    systemctl --user disable --now gpu-orbit-fnesc.service >/dev/null 2>&1
    rm -f "$OLD" && systemctl --user daemon-reload
    echo "removed $OLD"
fi
U="${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user/gpu-orbit-helper.service"
P="$HERE/helper.py"
# the code it runs, so a widget update that changes it restarts the service (the unit text changes)
HV=$(cd "$(dirname "$P")" && cat ./*.py 2>/dev/null | md5sum | cut -c1-12)
UW=$(cat <<EOF
# Written by the GPU Orbit widget (install-autostart.sh). Delete this file to undo.
# code $HV
# The widget's readings (state, battery, G-Helper's menu) served on 127.0.0.1, read-only, and
# Fn+Esc -> G-Helper's FN-Lock (reads only the keyboard's ASUS hotkey report).
[Unit]
Description=GPU Orbit helper: readings for the widget, Fn+Esc
ConditionPathExists=$P
# ends with the session and starts with the next one, which may be another desktop (the user manager can outlive both)
PartOf=graphical-session.target

[Service]
ExecStart=/usr/bin/python3 -I $P
Restart=on-failure
RestartSec=3
Nice=5

[Install]
WantedBy=graphical-session.target
EOF
)
if [ ! -f "$U" ] || [ "$(cat "$U")" != "$UW" ]; then
    mkdir -p "$(dirname "$U")" && printf '%s\n' "$UW" > "$U" && systemctl --user daemon-reload
    systemctl --user enable gpu-orbit-helper.service >/dev/null 2>&1
    systemctl --user restart gpu-orbit-helper.service
    echo "installed $U"
fi
systemctl --user is-active -q gpu-orbit-helper.service || systemctl --user start gpu-orbit-helper.service

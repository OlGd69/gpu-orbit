#!/bin/sh
# Starts G-Helper with its tray icon kept out of Plasma's tray.
#
# Why: G-Helper's StatusNotifierItem Id is its live tooltip ("G-Helper Linux\nCPU: 49°C\n..."),
# so Plasma's per-Id "hidden" list can never match it, and it has no setting to disable the tray.
#
# How: G-Helper gets a filtered view of the real session bus via xdg-dbus-proxy. Notifications,
# portals (dark theme), IBus, accessibility, KScreen/KWin (refresh-rate switching), plasmashell
# (window placement next to the panel) and keyboard layout pass through.
# The tray watcher (org.kde.StatusNotifierWatcher) is not visible and owning a StatusNotifierItem
# name is refused, so no tray item is ever registered. No second bus daemon, so nothing gets
# D-Bus-activated twice. Hardware control is unaffected (sysfs + system bus).
#
# Usage: ghelper-notray.sh [--tray]   (--tray = start with the window hidden)
# Run by the app-ghelper@autostart.service drop-in at login, and by open-helper.sh.
HERE=$(dirname "$(readlink -f "$0")")
. "$HERE/ghelper-bus.sh"
CMD=$(sh "$HERE/ghelper-cmd.sh") || exit 1

# G-Helper puts its saved GPU mode back when it starts: a newer pick from Windows goes in first (ghpick.py). Never in the way.
timeout 8 python3 -I "$HERE/ghpick.py" </dev/null || :

proxy_alive() {
  [ -S "$GH_PROXY_SOCK" ] && dbus-send --bus="$GH_PROXY_ADDR" --print-reply \
      --dest=org.freedesktop.DBus / org.freedesktop.DBus.GetId >/dev/null 2>&1
}
if ! proxy_alive; then
  mkdir -p "$GH_RUN"; rm -f "$GH_PROXY_SOCK"
  # setsid detaches it from the caller but it stays in the caller's cgroup
  # (the autostart unit at login), so it stops with the session.
  setsid -f xdg-dbus-proxy "$GH_REAL_BUS" "$GH_PROXY_SOCK" --filter \
      --talk='org.freedesktop.*' --talk='org.a11y.*' --talk='org.gtk.*' \
      --talk='org.kde.KScreen' --talk='org.kde.kded6' --talk='org.kde.KWin' \
      --talk='org.kde.plasmashell' --talk='org.kde.keyboard' --talk='com.canonical.AppMenu.Registrar' \
      </dev/null >/dev/null 2>&1
  i=0; until proxy_alive || [ $i -ge 50 ]; do sleep 0.1; i=$((i+1)); done
  proxy_alive || { echo "gpu-orbit: bus proxy failed to start" >&2; exit 1; }
fi

export DBUS_SESSION_BUS_ADDRESS="$GH_PROXY_ADDR"
# Started from the systemd unit: stay in the foreground so the unit tracks G-Helper.
[ -n "$INVOCATION_ID" ] && exec sh -c "exec $CMD $*"
exec setsid -f sh -c "exec $CMD $*" </dev/null >/dev/null 2>&1

#!/bin/sh
# Left-click on the widget: bring up G-Helper's main window.
#  - running on the filtered bus  -> send "show" over G-Helper's own IPC socket
#  - running on the wrong bus     -> (tray icon would be visible) restart it the tray-less way, then show
#  - not running                  -> start it the tray-less way, wait for its IPC socket, then show
HERE=$(dirname "$(readlink -f "$0")")
. "$HERE/ghelper-bus.sh"
LOG="$HOME/.cache/gpu-orbit/open.log"; mkdir -p "${LOG%/*}"
log() { echo "$(date +%T) $*" >> "$LOG"; }

if ! CMD=$(sh "$HERE/ghelper-cmd.sh"); then
  log "G-Helper not installed"
  command -v rog-control-center >/dev/null 2>&1 && exec setsid -f rog-control-center >/dev/null 2>&1
  exit 1
fi
BIN=$(echo "$CMD" | awk '{print $1}' | tr -d "'\"")
gh_pid() { pgrep -o -f "^$BIN( |\$)"; }

PID=$(gh_pid)
if [ -n "$PID" ]; then
  BUS=$(tr '\0' '\n' < "/proc/$PID/environ" 2>/dev/null | sed -n 's/^DBUS_SESSION_BUS_ADDRESS=//p')
  if [ "$BUS" = "$GH_PROXY_ADDR" ]; then
    if gh_show; then log "running (pid $PID), sent show"; exit 0; fi
    log "running (pid $PID) but IPC socket not answering; restarting"
  else
    log "running (pid $PID) on wrong bus '${BUS:-none}'; restarting tray-less"
  fi
  pkill -f "^$BIN( |\$)"
  i=0; while [ -n "$(gh_pid)" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done
  [ -n "$(gh_pid)" ] && { log "G-Helper did not exit; giving up"; exit 1; }
fi

# Start it. Prefer the login unit (so it lives in the same cgroup as at login).
if systemctl --user cat "$GH_UNIT" 2>/dev/null | grep -q ghelper-notray.sh; then
  log "starting via $GH_UNIT"
  # (systemd warns "changed on disk" here because G-Helper rewrites its .desktop on every start; harmless)
  systemctl --user restart "$GH_UNIT" 2>>"$LOG"
else
  log "starting directly: $CMD (autostart unit or drop-in missing)"
  sh "$HERE/ghelper-notray.sh" --tray
fi

# G-Helper starts hidden; show the window once its IPC socket is up.
i=0
while [ $i -lt 100 ]; do
  if gh_show; then log "started (pid $(gh_pid)), sent show"; exit 0; fi
  sleep 0.2; i=$((i+1))
done
log "started but IPC socket never answered"
exit 1

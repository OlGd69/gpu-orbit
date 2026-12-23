# Sourced by the G-Helper scripts: shared paths.
GH_RUN="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/gpu-orbit"
GH_PROXY_SOCK="$GH_RUN/ghelper-bus.sock"
GH_PROXY_ADDR="unix:path=$GH_PROXY_SOCK"
GH_REAL_BUS="unix:path=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/bus"
GH_IPC_SOCK="${XDG_RUNTIME_DIR:-/tmp}/ghelper.sock"     # G-Helper's own CommandIpc socket
GH_UNIT="app-ghelper@autostart.service"                # generated from ~/.config/autostart/ghelper.desktop

# gh_show: ask the running G-Helper to show its main window (CommandIpc verb "show").
# Returns non-zero if nothing is listening.
gh_show() {
  python3 - "$GH_IPC_SOCK" <<'EOF'
import socket, sys
s = socket.socket(socket.AF_UNIX)
s.settimeout(2)
try:
    s.connect(sys.argv[1]); s.sendall(b"show\n")
except OSError:
    sys.exit(1)
finally:
    s.close()
EOF
}

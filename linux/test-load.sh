#!/bin/bash
# test-load.sh [widget folder]: does the widget load with Plasma's own parts? (linux/panel's stand-ins accept things that
# Plasma's Dialog refuses.) Runs plasmawindowed on a simulated laptop with its own home, bus and network: nothing of the
# running desktop is touched. Exit code 0: it came up and got its readings.
W=${1:-$(cd "$(dirname "$0")/.." && pwd)/reference/gpu-orbit}
H=$(mktemp -d) || exit 2
trap 'rm -rf "$H"' EXIT
P=$H/.local/share/plasma/plasmoids/org.oliver.gpuorbit
mkdir -p "$H/run" "$P" "$H/.config" "$H/.local/share/gpu-orbit"; chmod 700 "$H/run"
tar -C "$W" --exclude=__pycache__ -cf - metadata.json contents | tar -C "$P" -xf -
printf strix > "$H/.local/share/gpu-orbit/simulate"
cat > "$H/in.sh" <<X
ip link set lo up
python3 -B "$P/contents/code/helper.py" >"$H/helper.log" 2>&1 & A=\$!
sleep 1.5
timeout 9 plasmawindowed org.oliver.gpuorbit >"$H/w.log" 2>&1
kill \$A
X
env -i HOME="$H" XDG_RUNTIME_DIR="$H/run" XDG_CONFIG_HOME="$H/.config" PATH=/usr/bin:/bin LANG=C.UTF-8 QT_FORCE_STDERR_LOGGING=1 \
    QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
    unshare --map-current-user --keep-caps --net dbus-run-session -- bash "$H/in.sh" >/dev/null 2>&1
grep -E "org.oliver.gpuorbit.*(rror|unavailable|Cannot|undefined)|error when loading" "$H/w.log" | sort -u | head -10
if grep -q "GPU Orbit: created" "$H/w.log" && grep -q "readings from the helper" "$H/w.log"; then echo "loads"; else echo "does NOT load"; exit 1; fi

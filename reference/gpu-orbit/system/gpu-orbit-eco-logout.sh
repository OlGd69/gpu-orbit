#!/bin/bash
# GPU Orbit: apply G-Helper's scheduled Eco at logout instead of the next boot.
#
# Why it needs this: G-Helper Linux applies Eco by releasing the NVIDIA driver and writing dgpu_disable
# (ghelper-gpu-boot.sh, at boot, before anything holds the driver). In a session, KWin holds the dGPU, after
# a logout GDM's greeter opens it again, and lactd (root) holds it throughout, so its live "Switch Now"
# can't release it. G-Helper's boot script can't do it at logout on this machine either: it takes the iGPU
# (class 0x0380, no boot_vga) for an AMD dGPU and refuses, and its release looks for the dGPU at 0000:01:00.
# At boot Eco still happens because G-Helper's udev rule removes the NVIDIA functions as they appear.
# So this does what that boot path amounts to, after the user's graphical session has ended: stop the display manager, lactd
# and the NVIDIA daemons, unbind the NVIDIA functions (G-Helper's gpu-helper), unload the nvidia modules
# (G-Helper's modprobe block keeps them out), and if nothing is still bound, replay the "add" events so
# G-Helper's own udev rule removes the card. Never dgpu_disable. Then everything starts again.
# If any step fails, nothing is torn down and the next boot applies Eco as usual.
# Result for the widget: /run/gpu-orbit-eco-logout.result ("<epoch> ok" or "<epoch> fail <reason>").
#
# Started by the widget as gpu-orbit-eco-logout@<user>.service (polkit rule 50-gpu-orbit-eco-logout.rules: a local,
# active user, their own instance only, "start" only) just before it logs them out.
set -u
log() { echo "$*"; logger -t gpu-orbit "eco-logout: $*"; }
RESULT=/run/gpu-orbit-eco-logout.result
result() { echo "$(date +%s) $*" > "$RESULT"; chmod 644 "$RESULT"; log "result: $*"; }
HELPER=/usr/local/lib/ghelper/gpu-helper
UDEV_RULE=/etc/udev/rules.d/50-ghelper-remove-dgpu.rules
BLOCK=/etc/modprobe.d/ghelper-gpu-block.conf

TRIGGER=/etc/ghelper/pending-gpu-mode
U=${GPU_ORBIT_USER:-}
[[ -n "$U" ]] || { log "no user given (start gpu-orbit-eco-logout@<user>.service)"; exit 1; }
UID_N=$(id -u "$U" 2>/dev/null) || { log "no user $U"; exit 1; }

mode=$(tr -d '[:space:]' < "$TRIGGER" 2>/dev/null)
if [[ "$mode" != "eco" && "$mode" != "1" ]]; then log "no Eco scheduled by G-Helper ('$mode'): nothing to do"; exit 0; fi
[[ -x "$HELPER" ]] || { result "fail gpu-helper missing"; exit 0; }
[[ -f "$UDEV_RULE" && -f "$BLOCK" ]] || { result "fail G-Helper's Eco block missing"; exit 0; }
mux=$(cat /sys/class/firmware-attributes/asus-armoury/attributes/gpu_mux_mode/current_value 2>/dev/null \
      || cat /sys/bus/platform/devices/asus-nb-wmi/gpu_mux_mode 2>/dev/null)
[[ "$mux" == "0" ]] && { result "fail booted in Ultimate"; exit 0; }
nv_fns() { local d; for d in /sys/bus/pci/devices/*; do [[ "$(cat "$d/vendor" 2>/dev/null)" == 0x10de ]] && echo "$d"; done; }
[[ -n "$(nv_fns)" ]] || { result "ok"; exit 0; }

# 1. wait (up to 3 min) for the user's graphical sessions to close
graphical() {
    local s
    for s in $(loginctl list-sessions --no-legend 2>/dev/null | awk -v u="$UID_N" '$2 == u {print $1}'); do
        local t st
        t=$(loginctl show-session "$s" -p Type --value 2>/dev/null)
        st=$(loginctl show-session "$s" -p State --value 2>/dev/null)
        if [[ ( "$t" == "wayland" || "$t" == "x11" ) && "$st" != "closing" ]]; then return 0; fi
    done
    return 1
}
log "waiting for $U's session to end"
for _ in $(seq 1 180); do graphical || break; sleep 1; done
if graphical; then result "fail session still open after 3 minutes"; exit 0; fi
# the session's compositor can linger a moment after the session closes
for _ in $(seq 1 10); do pgrep -u "$U" -x 'kwin_wayland|kwin_x11|gnome-shell|Xorg|Xwayland' >/dev/null || break; sleep 1; done

# 2. stop what holds the driver
lact_was=0; systemctl is-active -q lactd && lact_was=1
# display-manager.service is whichever the system uses (GDM, SDDM, ...); its greeter opens the dGPU too
dm_was=0; systemctl is-active -q display-manager.service && dm_was=1
log "stopping the display manager, lactd and the NVIDIA daemons"
systemctl stop display-manager.service
systemctl stop lactd.service nvidia-powerd.service nvidia-persistenced.service 2>/dev/null
holders=0
for _ in $(seq 1 10); do
    holders=$(fuser /dev/nvidia* 2>/dev/null | wc -w)
    [[ "$holders" == "0" ]] && break
    sleep 1
done
log "processes still holding /dev/nvidia*: $holders"

restore() {
    [[ "$lact_was" == "1" ]] && systemctl start lactd.service
    [[ -n "$(nv_fns)" ]] && systemctl start nvidia-powerd.service 2>/dev/null
    [[ "$dm_was" == "1" ]] && systemctl start display-manager.service
    log "display manager started again"
}

# 3. release: clocks back to default, unbind every NVIDIA function (audio first), unload the modules
if [[ "$holders" != "0" ]]; then result "fail $holders processes still hold the dGPU"; restore; exit 0; fi
timeout 5 "$HELPER" smi -rgc >/dev/null 2>&1; timeout 5 "$HELPER" smi -rmc >/dev/null 2>&1
mapfile -t fns < <(nv_fns)
for (( i=${#fns[@]}-1; i>=0; i-- )); do
    d="${fns[$i]}"; bdf=$(basename "$d")
    if [[ -L "$d/driver" ]]; then
        drv=$(basename "$(readlink -f "$d/driver")")
        log "unbinding $drv from $bdf"
        timeout 15 "$HELPER" pci-unbind "$drv" "$bdf" >/dev/null 2>&1 || log "unbind $bdf failed"
    fi
done
for mod in nvidia_drm nvidia_modeset nvidia_uvm nvidia nvidia_wmi_ec_backlight; do
    for _ in 1 2 3; do
        [[ -d /sys/module/$mod ]] || break
        timeout 5 "$HELPER" rmmod "$mod" >/dev/null 2>&1
        sleep 0.2
    done
done
bound=""
for d in $(nv_fns); do [[ -L "$d/driver" ]] && bound="$bound $(basename "$d")"; done
if [[ -n "$bound" ]]; then result "fail driver still bound on$bound"; restore; exit 0; fi
[[ -d /sys/module/nvidia ]] && log "nvidia module still loaded (nothing bound): going on"

# 4. G-Helper's own rule removes the unbound card (the same "add" event it acts on at boot)
log "replaying add events for G-Helper's udev rule"
udevadm trigger --action=add --subsystem-match=pci --attr-match=vendor=0x10de
udevadm settle --timeout=15
sleep 1
if [[ -n "$(nv_fns)" ]]; then result "fail the card is still on the bus"
else result "ok"; fi

restore
exit 0

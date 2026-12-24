#!/bin/sh
# GPU Orbit: a picture at boot in Ultimate when G-Helper's Eco block kept NVIDIA's display driver out. ROOT, once per boot.
#
# Eco picked on Linux while the dGPU is in use waits for Linux's next start: G-Helper blocks NVIDIA's modules in
# /etc/modprobe.d until then. If the next start is Windows and Ultimate is picked there, Linux later starts with the screen
# wired to the dGPU and its display driver blocked. G-Helper's boot service notices and removes the block, but by then the
# modules have been refused: the desktop comes up on the firmware's bare framebuffer (wrong scale, no external displays).
#
# So: after G-Helper's service and before the login screen, only with the MUX on the dGPU and nvidia_drm missing, load it.
# Nothing else: no G-Helper file, no MUX, no Eco. In every other case this ends at once.
#
# ORBIT_ROOT and ORBIT_MODPROBE are for trying it on a made-up /sys.
R="${ORBIT_ROOT:-}"
MODPROBE="${ORBIT_MODPROBE:-modprobe}"
say() { echo "gpu-orbit-boot-display: $*"; }

mux=""
for f in "$R/sys/class/firmware-attributes/asus-armoury/attributes/gpu_mux_mode/current_value" \
         "$R/sys/bus/platform/devices/asus-nb-wmi/gpu_mux_mode"; do
    [ -r "$f" ] && { mux=$(cat "$f" 2>/dev/null); break; }
done
[ "$mux" = 0 ] || exit 0                                   # Eco or Hybrid (or no MUX): the iGPU has the screen
[ -d "$R/sys/module/nvidia_drm" ] && exit 0                # the normal case

card=""
for d in "$R"/sys/bus/pci/devices/*; do
    [ "$(cat "$d/vendor" 2>/dev/null)" = 0x10de ] || continue
    case "$(cat "$d/class" 2>/dev/null)" in 0x03*) card=$d; break ;; esac
done
[ -n "$card" ] || { say "Ultimate, but no NVIDIA card on the bus: nothing to load"; exit 0; }
drv=$(readlink "$card/driver" 2>/dev/null); drv=${drv##*/}
case "$drv" in ""|nvidia) ;; *) exit 0 ;; esac             # nouveau and the like have it
"$MODPROBE" -n -i -q nvidia_drm 2>/dev/null || { say "Ultimate without NVIDIA's driver installed"; exit 0; }

say "Ultimate, but NVIDIA's display driver isn't loaded (an Eco left waiting?): loading it"
# -i: past an "install ... /bin/false" that is still there; each by name, as -i covers only the one named
for m in nvidia nvidia_modeset nvidia_drm; do
    "$MODPROBE" -i "$m" || { say "$m didn't load"; exit 1; }
done
[ -n "$R" ] || udevadm settle --timeout=5 || :
say "loaded: the login screen gets the real display"

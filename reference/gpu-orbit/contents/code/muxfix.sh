#!/bin/sh
# Writes the GPU MUX that G-Helper meant to write but skipped (G-Helper Linux compares with the BOOTED
# value and skips "already X"; so picking Ultimate then Standard, or the reverse, in one boot leaves the
# first choice queued). Guards:
#  - only 0 (Ultimate) or 1 (Standard/Eco), and only what G-Helper's config asks for (the widget checks)
#  - never 0 while Eco is on (dgpu_disable=1): Eco + MUX=0 at boot is a black screen
#  - logged to the journal (tag gpu-orbit, same "current_value) = X" form state.sh reads for G-Helper)
# current_value reads back the booted value, so the write can't be confirmed by reading it; the kernel's
# return code is the check. Prints "ok X" or "failed X why". No root: the attribute is user-writable.
T="$1"
A=/sys/class/firmware-attributes/asus-armoury/attributes
M="$A/gpu_mux_mode/current_value"
log() { echo "GPU Orbit: $*" | systemd-cat -t gpu-orbit 2>/dev/null; }
case "$T" in 0|1) ;; *) echo "failed $T bad-value"; exit 1 ;; esac
[ -w "$M" ] || { echo "failed $T not-writable"; log "MUX fix $T refused: not writable"; exit 1; }
if [ "$T" = 0 ] && [ "$(cat "$A/dgpu_disable/current_value" 2>/dev/null)" = 1 ]; then
    echo "failed 0 eco-on"; log "MUX fix 0 refused: Eco is on"; exit 1
fi
before=$(cat "$M" 2>/dev/null)
if printf '%s' "$T" > "$M" 2>/dev/null; then
    log "MUX fix (G-Helper skipped it): gpu_mux_mode/current_value) = $T"
    log "MUX fix: booted value reads $before before and $(cat "$M" 2>/dev/null) after (reads show the booted MUX)"
    C="${XDG_RUNTIME_DIR:-/tmp}/gpu-orbit/muxnext"
    mkdir -p "${C%/*}" && printf '%s' "$T" > "$C"
    echo "ok $T"
else
    log "MUX fix $T failed: write refused"
    echo "failed $T write-refused"; exit 1
fi

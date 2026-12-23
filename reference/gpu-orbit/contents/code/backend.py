#!/usr/bin/env python3
"""GPU Orbit (Linux): which backend drives the keyboard and the charge limit.

  asusctl  asusctl and its daemon asusd are here: they do it (Fedora, openSUSE and Arch package them; Setup installs them there)
  direct   no asusctl (Debian and Ubuntu don't package it): Orbit writes what G-Helper's udev rule lets the user write, as G-Helper
           itself does: the battery's charge_control_end_threshold, the keyboard's brightness file, and the keyboard's raw HID
           node (perkey.py: the same packets as G-Helper and Orbit on Windows)

GPU_ORBIT_BACKEND=asusctl|direct overrides it (tests).
"""
import glob, os, shutil, subprocess

KBD_LED = "/sys/class/leds/asus::kbd_backlight"
_seen = None


def name():
    global _seen
    forced = os.environ.get("GPU_ORBIT_BACKEND")
    if forced in ("asusctl", "direct"):
        return forced
    if _seen is None:
        up = False
        if shutil.which("asusctl"):
            try:
                up = subprocess.run(["systemctl", "is-active", "-q", "asusd.service"], timeout=5).returncode == 0
            except (OSError, subprocess.TimeoutExpired):
                up = False
        _seen = "asusctl" if up else "direct"
    return _seen


def thresholds():
    """The batteries' charge-limit files."""
    return sorted(glob.glob(os.environ.get("GPU_ORBIT_POWER", "/sys/class/power_supply") + "/*/charge_control_end_threshold"))


def kbd_brightness_file():
    p = os.environ.get("GPU_ORBIT_KBD_LED", KBD_LED) + "/brightness"
    return p if os.path.exists(p) else ""

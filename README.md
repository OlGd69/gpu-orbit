# GPU Orbit

A taskbar widget for ASUS laptops on Windows 11 and Linux. It shows the GPU mode, power profile and battery, and you can change them from its menu.
<p align="center"><img src="docs/widget.png" width="620" alt="The widget in Eco, Hybrid and Ultimate, with the ring at Silent, Balanced and Turbo"></p>

[Download](../../releases) (Windows and Linux)

This is a beta. I've only tested it on my own laptop, a 2025 Zephyrus G14 (GA403WR), and other configs have been simulated, so read [Which laptops](#which-laptops) first if yours is different.

## Using it

<p align="center"><img src="docs/menu.png" width="560" alt="The menu with its settings open"></p>

The dot in the middle and the text show the GPU mode: Eco, Hybrid or Ultimate. The ring around it shows the power profile. For a custom profile it turns into three dots.
The dot is filled while the dGPU is running and an outline when it isn't.
The line under the text is power draw. It's green when charging, orange on battery and white when plugged in but not charging. If a change needs a
restart, a restart symbol shows up next to the text.

If the fan or temperature readings fail, a red warning shows on the widget and in the menu, with a link to ASUS's steps for resetting the controller behind them.

Left click opens the menu and right click opens G-Helper. In the menu you can:

- switch GPU mode and power profile on the fly (on Windows also to the first two custom profiles in G-Helper)
- turn on Optimized, which uses Eco on battery and Hybrid when plugged in
- see battery health, charging speed and time left, and set a charge limit by clicking it
- have the keyboard flash in the new mode's colour when you switch
- toggle Fn Lock
- install app or system updates from a variety of sources.

The pencil lets you move or hide tiles, and add your own: a button that runs a script (.ps1, .cmd or .bat on Windows, .sh or .py on Linux) or opens a program.
With "Run as admin" the system asks once, when you add it, and not at every click. Its icon can be your own picture (.png, .jpg, .svg, .ico) or that of a program.
To remove one, right-click it among the hidden tiles or drag it onto the trash can.

The gear has the settings, including colour scheme, font, language and where the widget sits on the taskbar.

It's translated into German, French, Spanish, Portuguese, Chinese (Simplified and Traditional), Japanese and Turkish. The translations are by machine
and haven't been checked, so please help me out if there's an issue.

## Installing

1. Download Orbit Setup from [Releases](../../releases) and run it.
2. The file is unsigned for now. Expect Windows warnings.
3. Go through the setup. It asks for admin rights once, and the taskbar will flash while the widget is added.

If you don't have them yet, it also installs G-Helper, [Windhawk](https://windhawk.net) (which puts the widget in the taskbar) and .NET 8, using winget.

New versions show up in the menu and install when you click them.

## Which laptops

| Laptop | |
|---|---|
| Zephyrus G14 2025 (GA403WR) | tested |
| Others with a single-colour RGB keyboard, like the 2024 and later G14 and G16 | should work, not tested |
| Strix and SCAR (zone or per-key RGB keyboards) | simulated, not tested |
| AMD graphics, no Ultimate mode or no separate GPU (some TUF, Flow and Zenbook) | simulated, not tested | 

Features your laptop doesn't have are hidden. 

If you try it on something else, and you have the time, [open an issue](../../issues) and say how it went, even if everything worked. Diagnostics are available in the menu.

## What it changes

GPU mode and power profile are switched by G-Helper. To set the charge limit or Fn Lock, Orbit edits that setting in G-Helper's config file and
restarts G-Helper.

MUX switch changing needs a restart. Orbit can queue it for you, and to do that it writes one value (the GPU MUX) to the laptop's firmware while Windows is
restarting. This is only on by default for the 2025 G14. On other laptops the arrow opens G-Helper instead, unless you turn on Queue Ultimate in
the settings.

The widget runs inside Windows Explorer. Keyboard lighting goes back to your own settings after each animation.

Nothing is collected or sent anywhere. Orbit checks GitHub for a new version once a day, and if you turn on app updates it checks winget and Windows Update
every hour. You can turn both off in Settings > Services.

## Risks and how to undo them

Orbit comes with no warranty. Most of what it does is easy to undo:

| What | If it goes wrong |
|---|---|
| Power profile, Fn Lock, keyboard lighting | Set it again in G-Helper |
| Charge limit | Set it back to 100% before you remove Orbit, or in G-Helper |
| Eco | Pick Hybrid, or Standard in G-Helper, and restart if it asks |
| Ultimate (MUX) | Pick Hybrid, or Standard in G-Helper, and restart |
| Scripts you add yourself | They can do anything you can, and with "Run as admin" anything on the PC. Edit mode > the pencil on the tile > Remove, or drag it onto the trash can |
| The widget in the Windows taskbar | See [Problems](#problems) |

Ultimate is the same switch G-Helper uses. If you dual boot, it applies to both systems.

If Linux doesn't reach the desktop in Ultimate, press Ctrl+Alt+F3, log in, run this and restart:

```
echo 1 | sudo tee /sys/class/firmware-attributes/asus-armoury/attributes/gpu_mux_mode/current_value
```

## Problems

**The taskbar is broken or keeps restarting.** Open Windhawk, pick GPU Orbit and click Disable. If the Start menu won't open, press Ctrl+Shift+Esc,
click Run new task and enter `C:\Program Files\Windhawk\windhawk.exe`.

**The widget is dimmed.** Its background program has stopped. Click Start in Settings > Services.

**Eco won't turn on.** Something is still using the GPU. Close any games and try again, or switch in G-Helper.

For anything else, [open an issue](../../issues) and paste in the text from Copy diagnostics. Logs are in `%LOCALAPPDATA%\gpu-orbit`.

## Uninstalling

Click Remove Orbit at the bottom of the settings, or uninstall GPU Orbit from Windows' installed apps. G-Helper, Windhawk and .NET are left installed.

On Linux, use Remove Orbit in the settings too, or run `orbit-setup --remove`.

## Linux

There's a widget for KDE Plasma 6, an extension for GNOME and a tray icon for other desktops. Where your system packages asusctl (Fedora, openSUSE, Arch), the setup
installs it and Orbit uses it for the keyboard and charge limit. Debian and Ubuntu don't, so there Orbit sets them directly.

| System | File | Tested |
|---|---|---|
| Fedora 45 | `.rpm` | yes, on my laptop, with Plasma and GNOME |
| Debian 13, Ubuntu 26.04 or later | `.deb` | Debian 13 and Ubuntu 26.10, only in a container |
| Arch, CachyOS, EndeavourOS | `.pkg.tar.zst` | Arch, only in a container |
| Bazzite, Kinoite, openSUSE | `.rpm` | no |

Install the file from [Releases](../../releases) and open Orbit Setup. It installs [G-Helper for Linux](https://github.com/utajum/g-helper-linux) too if you don’t have it. Log out and back in when it asks you to.

Settings > Position moves it. On Windows and Linux it can be on one screen or several, and with Smart on it shows on one at a time and moves to the next while an app is full screen. On GNOME you
pick a place in the top bar. If you use more than one desktop, Orbit asks where it should go the first time you log in to each, and can keep their menus the same.

If you dual boot, turn on Dual boot in the setup and both systems will share the charge limit, the battery history and the GPU mode you picked last (Eco or Hybrid, unless Optimized is on).

## Building

See [DEVELOPING.md](DEVELOPING.md).

## Licence

[GPL-3.0](LICENSE). A lot of this, including the keyboard protocol and device IDs, was worked out from G-Helper's source, which is also GPL-3.0.
The fonts are Google Sans Flex ([OFL](fonts/OFL.txt)) and Material Symbols ([Apache 2.0](fonts/MaterialSymbols-LICENSE.txt)).

Not affiliated with ASUS, NVIDIA, AMD or Google.

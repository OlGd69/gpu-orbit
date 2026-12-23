# GPU Orbit

Shows your ASUS laptop's GPU mode, power profile and battery in the Windows 11 taskbar, and changes them from one menu.
It works on top of [G-Helper](https://github.com/seerge/g-helper). There is a [Linux version](#linux) too.

<p align="center"><img src="docs/widget.png" width="620" alt="The widget in Eco, Hybrid and Ultimate, with the ring at Silent, Balanced and Turbo"></p>

**[Download OrbitSetup.exe](../../releases)** · [Which laptops](#which-laptops) · [Problems](#if-something-goes-wrong) · [Remove it](#remove-it)

> [!NOTE]
> Orbit is in beta. It was built and tested on one laptop, a ROG Zephyrus G14 2025 (GA403WR). See [Which laptops](#which-laptops) before installing it on another.

## What it does

<p align="center"><img src="docs/menu.png" width="560" alt="The menu with its settings open"></p>

**In the taskbar**
- The centre is the GPU mode: Eco, Hybrid (G-Helper calls it Standard) or Ultimate. The ring is the power profile: Silent, Balanced or Turbo.
- The bar under the text is power: green while charging, orange on battery, white when plugged in without charging.
- A restart symbol appears while a change is waiting for a restart.

**In the menu** (left click)
- **GPU mode and power profile**: use the arrows, swipe sideways on the touchpad, or tilt the mouse wheel.
- **Optimized**: Eco on battery, Hybrid when plugged in.
- **Battery**: health, charging speed, time left and the charge limit. Click the limit to change it.
- **Keyboard sync**: the keyboard lights up in the colour of the new mode, then goes back to your own lighting.
- **Fn Lock**, and app updates from winget and Windows.
- The pencil rearranges or hides tiles. The gear opens the settings: font, position, language and what runs in the background.

A right click on the widget opens G-Helper. Orbit speaks English, German, French, Spanish, Portuguese, Chinese (Simplified and Traditional), Japanese and Turkish.

## Install

You need Windows 11 and an ASUS laptop.

1. Download `OrbitSetup.exe` from [Releases](../../releases) and open it.
2. The file isn't signed, so Windows may say "Windows protected your PC". Choose **More info**, then **Run anyway**. To check the file first, compare
   its SHA-256 with the one GitHub shows beside the download: `Get-FileHash OrbitSetup.exe`.
3. Follow the setup. It asks for administrator approval once. The taskbar may flash while the widget is put in.

The setup downloads what is missing through winget and leaves what you already have alone:

| | What for |
|---|---|
| [G-Helper](https://github.com/seerge/g-helper) | changes the modes; Orbit asks it to |
| [Windhawk](https://windhawk.net) | puts the widget into the taskbar |
| .NET 8 | runs Orbit's helper |

New versions of Orbit appear in the menu, and nothing is downloaded until you click.

## Which laptops

Orbit looks for what your laptop has and leaves out the rest. **Settings → Features** lists what it found.

| Laptop | |
|---|---|
| ROG Zephyrus G14 2025 (GA403WR) | tested |
| Other laptops with a single-colour RGB keyboard, such as the Zephyrus G14 and G16 from 2024 on | should work, not tested |
| Keyboards with zones or a colour per key (Strix, SCAR) | not tested; Keyboard sync starts switched off |
| AMD graphics, no Ultimate mode, or no separate GPU (some TUF, Flow and Zenbook) | not tested |

If you try it on another laptop, please [open an issue](../../issues) and say what worked. **Copy diagnostics** in the settings gives you text to
paste. It has no user name, serial number or list of apps in it.

## What it changes on your laptop

- **GPU mode, power profile, charge limit and Fn Lock** go through G-Helper. For the charge limit and Fn Lock, Orbit changes that one setting in
  G-Helper's file and restarts G-Helper.
- **Ultimate** needs a restart. Orbit can queue it, and then writes one value to the laptop's firmware as Windows restarts. That is only
  on by default for the 2025 Zephyrus G14, where it was tested. On others the arrow opens G-Helper, unless you turn on **Queue Ultimate**.
- **Keyboard lighting** is only written during an animation. Your own lighting comes back afterwards.
- **The taskbar**: the widget runs inside Windows Explorer, through Windhawk.

## Privacy

Orbit doesn't collect any data. It asks GitHub once a day whether there is a new version, and sends nothing about you or the laptop. If you
turn on **App updates**, it also checks winget and Windows Update every hour. Both can be turned off in Settings → Services.

## If something goes wrong

- **The taskbar misbehaves or keeps restarting:** open Windhawk, choose GPU Orbit and click **Disable**. If you can't reach the Start menu, press
  Ctrl+Shift+Esc and use **Run new task** to open `C:\Program Files\Windhawk\windhawk.exe`.
- **The widget is dimmed:** Orbit's helper has stopped. Open Settings → Services and click **Start**.
- **Eco doesn't switch on:** a program is probably still using the GPU. Close games and other heavy programs and try again, or right click the widget and
  switch in G-Helper.
- **Anything else:** [open an issue](../../issues) with the text from **Copy diagnostics**. The logs are in `%LOCALAPPDATA%\gpu-orbit`.

## Remove it

Use **Remove Orbit** at the bottom of the settings, or remove GPU Orbit in Windows' list of installed apps. G-Helper, Windhawk and .NET stay, as
other things may use them.

## Linux

The same widget for KDE Plasma 6, a GNOME extension, and a tray icon for other desktops. It needs
[G-Helper for Linux](https://github.com/utajum/g-helper-linux) and asusctl; Orbit Setup installs asusctl if it is missing.

| System | File | Tested |
|---|---|---|
| Fedora 45 | `.rpm` | on the laptop above |
| Debian 13, Ubuntu 26.04 or later | `.deb` | Debian 13 and Ubuntu 26.10, in a container |
| Arch, CachyOS, EndeavourOS | `.pkg.tar.zst` | Arch, in a container |
| Bazzite, Kinoite, openSUSE | `.rpm` | no |

Install the file, then open **Orbit Setup**. With Windows and Linux on the same laptop, Orbit can share the charge limit and battery history
between them: turn on **Dual boot** in the setup.

## Build it yourself

See [DEVELOPING.md](DEVELOPING.md).

## Licence

GPU Orbit is free software under the [GNU General Public License, version 3](LICENSE), and comes with no warranty. What it knows about the
keyboard, the device ids and the charge limits comes from reading G-Helper, also GPL-3.0. Google Sans Flex is under the
[SIL Open Font License](fonts/OFL.txt), and Material Symbols under the [Apache License 2.0](fonts/MaterialSymbols-LICENSE.txt).

Not affiliated with or endorsed by ASUS, NVIDIA, AMD or Google. ASUS, ROG and TUF are trademarks of ASUSTeK.

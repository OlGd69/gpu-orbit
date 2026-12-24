# Developing GPU Orbit

Two ports in one repo that look and behave the same.

| Port | Where | Built with |
|---|---|---|
| **Windows 11** taskbar | `helper\` (GPU Orbit Helper), `windhawk\gpu-orbit.wh.cpp` (Windhawk mod), `setup\` (the installer) | C# .NET 8, C++/WinRT, WPF, PowerShell |
| **Linux**: Plasma 6 widget, GNOME extension, tray icon | `reference/gpu-orbit/` (the plasmoid and what all three share), `linux/` (setup, GNOME, tray, packages) | QML, Python, sh |

`fonts/` has Google Sans Flex and Material Symbols, with their licences, and `docs/` the readme's pictures.

## Windows

You need the .NET 8 SDK or later, Windhawk (its compiler builds the widget) and G-Helper. Everything is a task of `orbit.ps1`; run it in a normal PowerShell, not
as administrator. Without a task it lists them all.

```powershell
.\orbit.ps1 setup            # build setup\publish\OrbitSetup.exe with everything in it ("setup beta", "setup dev")
.\orbit.ps1 setup demo       # show the installer with nothing read or changed
.\orbit.ps1 deploy           # build the dev helper and install it as the logon task "GPU Orbit Helper"
.\orbit.ps1 check            # compile-check the widget; nothing is loaded
.\orbit.ps1 widget           # offer this source in the widget's own menu; a click there compiles it and puts it in place
.\orbit.ps1 simulate strix   # show another laptop on the widget: strix, scar, tuf, g14, zenbook, z13, radeon
.\orbit.ps1 log              # the helper's log
.\orbit.ps1 release          # build from the published source and open GitHub's page for a new release
```

`deploy` and `widget` need the widget to be in Windhawk already: install once with `OrbitSetup.exe`, or paste
`windhawk\gpu-orbit.wh.cpp` into Windhawk's editor and compile it there. Changed mod settings or compiler options need the editor too.

The widget runs inside explorer.exe. If the taskbar misbehaves: Windhawk, GPU Orbit, **Disable**.

Three kinds of build. The kind is fixed when it is built, and shown in the setup and in the widget's settings:

| | Made by | New versions come from |
|---|---|---|
| Orbit Dev | `setup dev`, `deploy`, `widget` | `orbit.ps1 widget`, compiled on the click |
| Orbit Beta | `setup beta`, `release beta` | GitHub releases and pre-releases |
| Orbit | `setup`, `release` | GitHub releases |

### Other laptops

`helper\src\Laptop.cs` reads the hardware to find out what the laptop has. Anything that has never worked on it is hidden. If something worked before and
stops, it's shown as an error. The model name is only used for what can't be read: which keyboards are white or have zones, and which charge limits
G-Helper accepts.

Orbit writes one firmware value, the MUX (`0x00090016`), and only as Windows restarts. Changes to Eco and everything else have to go through G-Helper.

## Linux

The plasmoid's source is `reference/gpu-orbit/`. To install it by hand: `zip` it into `gpu-orbit.plasmoid`, then `kpackagetool6 -i` (`-u` to update).

`linux/orbit.sh rpm`, `deb` and `arch` build the packages into `linux/dist/` (the .deb and Arch ones in rootless podman
containers, so no root and nothing installed here); `linux/orbit.sh release` builds all three from a commit and attaches
them to a **draft** GitHub release. A release has the files for both systems unless only Linux changed: save the Windows
release as a draft, then `linux/orbit.sh release [beta] v<its version>` adds the Linux packages to it. Every package puts the same files in place and turns nothing on: Orbit Setup does
that for each user.

| System | Package | Tested (in a container: install, open Setup, remove) |
|---|---|---|
| Fedora 45 | `gpu-orbit-VER-BUILD.fc45.noarch.rpm` | yes, and on a real laptop (Plasma and GNOME) |
| Bazzite, Kinoite, other Fedora Atomic | the same .rpm, through `rpm-ostree install ./gpu-orbit-*.rpm`, then reboot (Orbit doesn't update itself there) | not yet |
| openSUSE | the same .rpm (needs `python3-pyside6`) | not yet |
| Debian 13, Ubuntu 26.04+ | `gpu-orbit_VER-BUILD_all.deb` | Debian 13, Ubuntu 26.10 |
| Ubuntu 24.04 | none: it has no PySide6 for Orbit Setup | |
| Arch, CachyOS, EndeavourOS | `gpu-orbit-VER-BUILD-any.pkg.tar.zst` (PKGBUILD in `linux/packaging/arch/`) | Arch |

Desktops: Plasma gets the widget in its panel; GNOME the extension in the top bar (after logging in again); others the tray
icon (`orbit-panel tray`). All three open the same menu.

Limits outside Fedora: the Updates tile counts only Flatpaks (system updates are dnf's), and Orbit updates itself from
GitHub releases with apt or pacman as it does with dnf. Nothing is published to COPR, OBS or the AUR.

`gpu-orbit-boot-display.service` is on in every package. It loads NVIDIA's display driver before the login screen when the laptop starts in
Ultimate while an Eco picked earlier still blocks that driver, and does nothing in any other case.

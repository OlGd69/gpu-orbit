#!/bin/sh
# Prints the command that starts G-Helper for Linux, or nothing if it isn't installed.
for d in "$HOME/.local/share/applications" /usr/share/applications \
         "$HOME/.local/share/flatpak/exports/share/applications" /var/lib/flatpak/exports/share/applications; do
  for f in "$d"/*[Gg]*[Hh]elper*.desktop; do
    [ -f "$f" ] || continue
    e=$(sed -n 's/^Exec=//p' "$f" | head -n1 | sed 's/ %[a-zA-Z]//g')
    [ -n "$e" ] && { echo "$e"; exit 0; }
  done
done
for c in ghelper g-helper g-helper-linux GHelper GHelperLinux; do
  command -v "$c" >/dev/null 2>&1 && { command -v "$c"; exit 0; }
done
for f in "$HOME"/Applications/*[Gg]*[Hh]elper*.AppImage "$HOME"/dev/*[Gg]*[Hh]elper*.AppImage \
         "$HOME"/Downloads/*[Gg]*[Hh]elper*.AppImage "$HOME"/.local/bin/*[Gg]*[Hh]elper*; do
  [ -x "$f" ] && { echo "'$f'"; exit 0; }
done
exit 1

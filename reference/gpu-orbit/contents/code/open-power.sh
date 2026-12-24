#!/bin/bash
# The power page of whichever desktop this is (a click on Battery health): the first of its programs that is here.
d=${XDG_CURRENT_DESKTOP^^}
go() { command -v "$1" >/dev/null 2>&1 || return 1; setsid -f "$@" >/dev/null 2>&1; exit 0; }
case ":$d:" in
    *:KDE:*)        go systemsettings kcm_powerdevilprofilesconfig ;;
    *CINNAMON*)     go cinnamon-settings power ;;
    *:XFCE:*)       go xfce4-power-manager-settings ;;
    *:MATE:*)       go mate-power-preferences ;;
    *:LXQT:*)       go lxqt-config-powermanagement ;;
    *:COSMIC:*)     go cosmic-settings power ;;
    *BUDGIE*)       go budgie-control-center power ;;
esac
go gnome-control-center power
go systemsettings kcm_powerdevilprofilesconfig
go xfce4-power-manager-settings
exit 1

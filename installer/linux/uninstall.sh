#!/usr/bin/env bash
# Removes RuBi from this PC and, if you want, the headset part from the Frame.
set -u
cd "$(dirname "$(readlink -f "$0")")" || exit 1
. ./common.sh
steamvr_closed
read -r -p "Remove the headset part from the Frame too? The Frame must be on. [Y/n] " a
case "$a" in
[nN]*) echo "The headset part stays on the Frame (it does nothing to normal streams)." ;;
*)  if (frame_open "${1:-}"
        ssh "${SSHO[@]}" "$FRAME" "if [ -f ~/.local/lib/slp/uninstall.sh ]; then bash ~/.local/lib/slp/uninstall.sh --no-reboot; else echo 'The headset part was not installed.'; fi")
    then echo "Please reboot the Frame."
    else
        read -r -p "The headset part was not removed. Remove RuBi from this PC anyway? [y/N] " a
        case "$a" in [yY]*) ;; *) echo "Nothing changed on this PC."; exit 1 ;; esac
    fi ;;
esac
if [ -f "$VP" ] && listed; then
    find_vrpathreg
    bash "$REG" removedriver "$D/driver/rubi" >/dev/null 2>&1
    listed && die "SteamVR's tool didn't remove the driver. Remove this line from $VP: $D/driver/rubi"
fi
rm -rf "$D/driver"
echo "RuBi is removed from this PC. Settings and logs stay in $D (delete that folder if you don't want them)."

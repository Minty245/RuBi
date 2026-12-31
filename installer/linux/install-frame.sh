#!/usr/bin/env bash
# Installs the headset part (Steam Link Pyrowave's Frame package) on the Steam Frame over SSH, with full colour on. It adds
# ~/.local/lib/slp and one Vulkan layer file in the Frame's home folder; nothing in SteamOS or SteamVR is changed.
#   ./install-frame.sh [address]
# SSH must be on on the Frame (Desktop Mode, Konsole: "passwd", then "sudo systemctl enable --now sshd").
set -u
cd "$(dirname "$(readlink -f "$0")")" || exit 1
. ./common.sh
shopt -s nullglob
p=(frame/SteamLinkPyrowave-Frame-*.tar.gz)
[ ${#p[@]} -eq 1 ] || die "The headset package is missing from frame/."
n="$(basename "${p[0]}")"; d="${n%.tar.gz}"
echo "Full colour hooks into the SteamVR compositor on the Frame, so a SteamOS or SteamVR update can break it until a new"
echo "headset part is out. ./uninstall.sh takes it off again."
frame_open "${1:-}"
scp -q "${SSHO[@]}" "${p[0]}" "$FRAME:/tmp/$n" || die "Copying to the Frame failed."
ssh "${SSHO[@]}" "$FRAME" "set -eo pipefail; cd /tmp; rm -rf '$d'; tar -xzf '$n'; bash '$d/install.sh' --full-colour --no-reboot | grep -v '^Not rebooting'; rm -rf '$d' '$n'" || die "Installing on the Frame failed (see above)."
read -r -p "Reboot the Frame now to finish? [Y/n] " a
case "$a" in [nN]*) echo "Reboot the Frame before you stream again." ;; *) ssh -t "${SSHO[@]}" "$FRAME" "systemctl reboot 2>/dev/null || sudo systemctl reboot"; echo "The Frame restarts. If it doesn't, reboot it by hand." ;; esac
echo "Done. Start SteamVR and stream as usual."

#!/usr/bin/env bash
# Installs RuBi's SteamVR driver into ~/.local/share/RuBi and registers it with SteamVR's own tool. No sudo, and no file of
# Steam's or SteamVR's is changed. Undo: ./uninstall.sh
set -u
cd "$(dirname "$(readlink -f "$0")")" || exit 1
. ./common.sh
steamvr_closed
find_vrpathreg
mkdir -p "$D" && rm -rf "$D/driver" && cp -r driver "$D/driver" || die "Couldn't copy to $D."
[ -e "$D/settings.txt" ] || printf '# 444f = 4:4:4 Foveated (full colour where you look), off = Steam Link as it is. Read when a stream starts.\nmode=444f\n# The biggest a single picture may get, in ms of the bitrate (20 = 500 KB at 200 Mbps). 0 = no limit.\npicture_cap=20\n' > "$D/settings.txt"
listed || bash "$REG" adddriver "$D/driver/rubi" >/dev/null 2>&1
listed || { rm -rf "$D/driver"; die "SteamVR's tool didn't register the driver. Nothing was changed."; }
echo "RuBi $(cat VERSION) is installed on this PC."
echo "The headset needs its part too: turn the Frame on and run ./install-frame.sh"

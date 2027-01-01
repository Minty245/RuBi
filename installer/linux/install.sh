#!/usr/bin/env bash
# Installs RuBi's SteamVR driver into ~/.local/share/RuBi and registers it with SteamVR's own tool. No sudo, and no file of
# Steam's or SteamVR's is changed. Undo: ./uninstall.sh
set -u
cd "$(dirname "$(readlink -f "$0")")" || exit 1
. ./common.sh
steamvr_closed
find_vrpathreg
mkdir -p "$D" && rm -rf "$D/driver" && cp -r driver "$D/driver" || die "Couldn't copy to $D."
[ -e "$D/settings.txt" ] || printf '# 444f = 4:4:4 Foveated (full colour where you look), off = Steam Link as it is. Read when a stream starts.\nmode=444f\n' > "$D/settings.txt"
# the settings below count within a second, also during a stream; ones that are already there stay as they are
add() { grep -q "^ *$1 *=" "$D/settings.txt" || { [ -z "$(tail -c1 "$D/settings.txt")" ] || echo >> "$D/settings.txt"; printf '# %s\n%s=%s\n' "$3" "$1" "$2" >> "$D/settings.txt"; }; }
add quality speed "speed (Steam Link's), balanced, quality or high: better picture, longer encoding"
add multiplier 1.0 "Steam Link's bitrate times this, 0.5 to 2.0"
add rate_control cbr "cbr = constant bitrate, without very large single pictures; vbr = Steam Link's variable one"
add rate_updates steady "steady = tell the encoder about the bitrate only when it changes; every = with every picture, as Steam Link does"
add picture_cap 2.5 "largest single picture, times the average one; 0 = no limit"
listed || bash "$REG" adddriver "$D/driver/rubi" >/dev/null 2>&1
listed || { rm -rf "$D/driver"; die "SteamVR's tool didn't register the driver. Nothing was changed."; }
echo "RuBi $(cat VERSION) is installed on this PC."
echo "The headset needs its part too: turn the Frame on and run ./install-frame.sh"

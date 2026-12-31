# Shared by RuBi's scripts. Not meant to be run on its own.
D="${XDG_DATA_HOME:-$HOME/.local/share}/RuBi"
VP="${XDG_CONFIG_HOME:-$HOME/.config}/openvr/openvrpaths.vrpath"
die() { echo "$*" >&2; exit 1; }
[ "$(id -u)" -ne 0 ] || die "Run this as your normal user, without sudo."
steamvr_closed() { ! pgrep -x vrserver >/dev/null 2>&1 || die "SteamVR is running. Close it first, then run this again."; }
find_vrpathreg() {   # SteamVR's own tool for adding and removing drivers
    [ -f "$VP" ] || die "Can't find $VP. Start SteamVR once, close it, then run this again."
    REG=""
    while IFS= read -r p; do [ -f "$p/bin/vrpathreg.sh" ] && { REG="$p/bin/vrpathreg.sh"; break; }; done <<EOF
$(sed -n '/"runtime"/,/]/p' "$VP" | grep -o '"/[^"]*"' | tr -d '"')
$HOME/.local/share/Steam/steamapps/common/SteamVR
EOF
    [ -n "$REG" ] || die "Can't find SteamVR's vrpathreg.sh."
}
listed() { grep -qF "\"$D/driver/rubi\"" "$VP" 2>/dev/null; }
# One SSH connection for everything a script does, so the Frame's password is asked for once. It isn't stored anywhere.
frame_open() {
    command -v ssh >/dev/null && command -v scp >/dev/null || die "ssh isn't installed (package: openssh or openssh-client)."
    local a="${1:-}"
    [ -n "$a" ] || read -r -p "Steam Frame address (its name, e.g. steamframe.local, or its IP address): " a
    [ -n "$a" ] || die "No address given."
    case "$a" in *@*) FRAME="$a" ;; *) FRAME="steamos@$a" ;; esac
    MUX="$(mktemp -d)"; trap frame_close EXIT
    SSHO=(-o "ControlPath=$MUX/s" -o StrictHostKeyChecking=accept-new)
    ssh "${SSHO[@]}" -o ControlMaster=yes -o ControlPersist=600 -o ConnectTimeout=15 "$FRAME" true ||
        die "Can't sign in to the Frame. Is it on and awake, with SSH turned on, and is the address right?"
}
frame_close() { [ -n "${MUX:-}" ] || return 0; ssh "${SSHO[@]}" -O exit "$FRAME" 2>/dev/null; rm -rf "$MUX"; MUX=""; }

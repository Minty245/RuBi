#!/usr/bin/env bash
# Puts RuBi's log and the headset part's logs into rubi-logs.tar.gz next to this script. Run it right after streaming, before
# the Frame is rebooted (its logs are gone then).   ./collect-logs.sh [address]
set -u
cd "$(dirname "$(readlink -f "$0")")" || exit 1
. ./common.sh
t="$(mktemp -d)"; mkdir -p "$t/rubi-logs/pc" "$t/rubi-logs/frame"
cp "$D"/logs/rubi*.log "$D/settings.txt" "$t/rubi-logs/pc/" 2>/dev/null || echo "No log from the PC yet: was SteamVR started after ./install.sh?"
frame_open "${1:-}"
scp -q "${SSHO[@]}" "$FRAME:/tmp/slp_layer/*.log" "$t/rubi-logs/frame/" 2>/dev/null || echo "No logs on the headset: did you stream since its last restart?"
tar -C "$t" -czf rubi-logs.tar.gz rubi-logs && rm -rf "$t" && echo "Done. Please send back: $PWD/rubi-logs.tar.gz"

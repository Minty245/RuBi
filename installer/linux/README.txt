RuBi for Linux - test version

Full colour for Steam Link VR on the Steam Frame: 4:4:4 Foveated (full colour where you look, Steam Link's own 4:2:0
around it). Made for AMD RX 9000 cards. This is its first run on a real PC and headset: so far it was only tested on
simulated ones.

Install
 1. Close SteamVR and run ./install.sh (PC part; no sudo).
 2. Turn the Frame on, with SSH on (Desktop Mode, Konsole: "passwd", then "sudo systemctl enable --now sshd"), and run
    ./install-frame.sh. You type the Frame's password yourself; it isn't stored. Let it reboot the Frame.
 3. Start SteamVR and stream as usual.

What to look at
 - Fine coloured text and edges where you look: sharper colour than before?
 - Anything wrong: shifted, squeezed or doubled picture, wrong colours, flicker?
 - Does it stay smooth at your refresh rate? (The encoder has about half as much more to do.)
Then, before restarting the Frame, run ./collect-logs.sh and send back rubi-logs.tar.gz.

Off switch: set mode=off in ~/.local/share/RuBi/settings.txt and restart SteamVR.
If SteamVR won't start: create an empty file /tmp/rubi_off, or run ./uninstall.sh.
Logs hold picture sizes and timings, no picture and no account data.

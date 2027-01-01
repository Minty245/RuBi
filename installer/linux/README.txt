RuBi for Linux - test version

Full colour for Steam Link VR on the Steam Frame: 4:4:4 Foveated (full colour where you look, Steam Link's own 4:2:0
around it). Made for AMD RX 9000 cards; runs on an RX 9070 XT.

Install
 1. Close SteamVR and run ./install.sh (PC part; no sudo).
 2. Turn the Frame on, with SSH on (Desktop Mode, Konsole: "passwd", then "sudo systemctl enable --now sshd"), and run
    ./install-frame.sh. You type the Frame's password yourself; it isn't stored. Let it reboot the Frame.
 3. Start SteamVR and stream as usual.
Updating from linux1: only step 1. The headset part is the same.

What to look at
 - Fine coloured text and edges where you look: sharper colour than before?
 - Anything wrong: shifted, squeezed or doubled picture, wrong colours, flicker?
 - Does it stay smooth at your refresh rate? (The encoder has about half as much more to do.)
Then, before restarting the Frame, run ./collect-logs.sh and send back rubi-logs.tar.gz.

Single pictures are limited to 20 ms of the bitrate, against hitches from very large ones. If the picture turns blocky for a
moment in busy scenes, try picture_cap=30 in ~/.local/share/RuBi/settings.txt (0 = no limit) and restart SteamVR.

Off switch: set mode=off in ~/.local/share/RuBi/settings.txt and restart SteamVR.
If SteamVR won't start: create an empty file /tmp/rubi_off, or run ./uninstall.sh.
Logs hold picture sizes and timings, no picture and no account data.

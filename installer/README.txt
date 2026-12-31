RuBi

Full-colour HEVC for Steam Link VR on the Steam Frame: 4:4:4 where you look (the default), 4:2:2 or 4:4:4 instead
of 4:2:0. The Frame's video decoder only does 4:2:0, so the colour travels inside a taller 4:2:0 picture and the
headset rebuilds it.

Install
 1. Close SteamVR.
 2. If Steam Link Pyrowave's PC part is installed, turn it off (both hook the same encoder): create an empty file
    %TEMP%\slp_driver_disabled (delete it to turn Pyrowave back on).
 3. Run Install.cmd. It installs to %LOCALAPPDATA%\Programs\RuBi, adds "RuBi" to the
    Start menu and opens the app.
 4. Headset part, once: turn SSH on on the Frame (Desktop Mode, Konsole: "passwd", then
    "sudo systemctl enable --now sshd"), then in the app open Headset > Install or update on the Frame (or run
    Install-Frame.cmd). You type the Frame password yourself; it is never stored. The first install sets up an SSH
    sign-in key for this PC (%LOCALAPPDATA%\RuBi\ssh) so later updates need no password; Remove from
    the Frame takes it off the Frame again. Reboot the Frame when asked.
    Without SSH: copy frame\SteamLinkPyrowave-Frame-<version>.tar.gz to the Frame, extract it in Desktop Mode and run
    ./install.sh --full-colour in that folder.
 5. Stream to the Frame as usual (HEVC).

The headset part is Steam Link Pyrowave's Frame package (same author), shipped unchanged. It lives in your home folder
on the Frame (~/.local/lib/slp and one Vulkan layer file); nothing in SteamOS or SteamVR is changed.

Updates can break it: full colour hooks into the SteamVR compositor on the Frame (and into Steam Link on the PC),
so a SteamOS, SteamVR or Steam Link update can break it until RuBi catches up. If the picture looks wrong or SteamVR
misbehaves after an update, set Colour to Off in the app; if that doesn't fix it, Remove from the Frame.

Settings: the app, or %LOCALAPPDATA%\RuBi\settings.txt (settings.example.txt documents every line).
Logs: PC %LOCALAPPDATA%\RuBi\logs\rubi.log; headset /tmp/slp_layer/ ("HEVC FULL COLOUR" lines).
Undo: Settings > Apps or Uninstall.cmd, with the Frame on: it offers to remove the headset part from the Frame too.

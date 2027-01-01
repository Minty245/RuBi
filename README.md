# RuBi

*Full colour for Steam Link.* Formerly **Steam Link Full Colour (SLFC)**; installing RuBi replaces it and keeps your
settings.

Full-colour HEVC for Steam Link VR on the **Steam Frame**: colour at full resolution (4:4:4) or half resolution
(4:2:2) instead of the usual quarter (4:2:0). Red text, coloured UI and fine saturated detail stay sharp instead of
bleeding.

The Frame's hardware video decoder only handles 4:2:0 HEVC, so the extra colour travels inside a taller 4:2:0 picture
(about a third taller for 4:2:2, twice as tall for 4:4:4, 1.5x for 4:4:4 only where you look). A small headset part
rebuilds the full-colour picture before SteamVR's compositor shows it; it is included in the download and installed
from the app. Steam Link keeps doing everything else as usual: its foveation, eye tracking,
networking, pacing and bitrate setting. It is still HEVC, encoded by Steam Link's own NVENC session.

**What each setting costs** (latency added on top of stock Steam Link, measured in Steam Link's debug graph on one
PC; the app shows the same rating next to each setting)

| Setting | Latency cost | Rating |
|---|---|---|
| Colour **Off** | none: stock Steam Link | None |
| Colour **4:4:4 Foveated** (default) | about +2 ms | Mild |
| Colour **4:4:4** | about +2 ms | Mild |
| Colour **4:2:2** | about +2 ms | Mild |
| Bitrate multiplier | not measured yet; above 1.0 can cause retransmits | ? |
| Rate control: Constant | not measured yet | ? |
| RuBi AQ | about +0.1 ms | Low |
| Colour quality offset, luma adjustment | none on their own (part of the colour modes above) | None |
| Faster stall recovery, no reset on a slow frame | none: they change how Steam Link recovers from hitches | None |
| Two-pass encoding | +0.7 ms of encoding with colour Off, more with full colour | Mild |
| NVENC AQ | about +5.5 ms in a detailed scene | **High** |
| GPU priority, encoder preset | not measured yet | ? |

Ratings: Low = under 1 ms, Mild = 1 to 3 ms, High = more than 3 ms. Full colour also costs about 1.4 W of headset
battery (measured on 4:4:4 Foveated; Off costs nothing). Details and how to check your own setup are below.

**What you get**

- 4:4:4 or 4:2:2 colour from Steam Link's HEVC stream, switchable live.
- **4:4:4 Foveated** (`444f`, new in 0.4.0, the recommended mode): full colour in Steam Link's sharp gaze insets,
  Steam Link's own 4:2:0 around them. The same colour where it counts, for a picture 1.5x tall instead of 2x.
- Colour handled the way Steam Link handles it: its colour filter and luma adjustment, so thin coloured detail keeps
  its brightness.
- Steam Link's foveation applied to the colour too (the bits still go where you look).
- A 64x64 tiled 4:4:4 layout, so each area's colour is coded at that area's own quality.
- A desktop app (new in 1.0.0) for the settings, the live status and installing the headset part.
- Optional, all off by default: RuBi AQ, its own adaptive quantisation (cleaner flat areas for about 0.1 ms), NVENC
  two-pass and AQ, encoder preset/GPU-priority experiments, and two in-memory Steam Link pacing switches
  (faster recovery after a hitch, no encoder reset on a slow frame).

**Costs** (Steam Link's debug graph and the Frame's battery reading; VRChat, Steam Frame at 144 Hz, 832 wide, 10-bit,
one PC; luma adjustment, RuBi AQ and both pacing switches on, encoder settings stock)

| | Off | 4:2:2 | 4:4:4 Foveated | 4:4:4 |
|---|---|---|---|---|
| Total latency (debug graph) | 24.0 ms | 26.7 ms | 26.0 ms | 26.0 ms |
| Encode | 1.6 ms | 2.8 ms | 2.2 ms | 2.7 ms |
| Frame decode | 3.7 ms | 4.9 ms | 5.1 ms | 4.8 ms |

- Latency: about 2 ms more than Off in every full colour mode, mostly from encoding the taller picture
  (4:4:4 Foveated encodes fastest) and from decoding it on the Frame. Sending it changed by less than the run-to-run
  noise. Steam Link's latency target (the debug graph's green line) stayed at about 31 ms in all four modes. Since
  headset part 1.2.2 the colour rebuild runs during Steam Link's own wait before each frame is shown; before that,
  full colour cost 3 to 5 ms. 4:2:2's extra 0.7 ms came from one capture of a slightly different view; its picture is
  the smallest of the three (1.33x tall, against 1.5x and 2x), so there's no reason for it to cost more, and it's
  treated as about +2 ms like the others.
- Battery: 4:4:4 Foveated drew about 1.4 W more than Off (30 s each, same session). With Off the Frame's GPU stays at
  its lowest clock, as with stock HEVC; the rebuild lifts it a step or two.
- The taller picture needs more bits for the same detail; a higher Steam Link bandwidth target helps.
- Your results depend on the PC, the game, the network and the bitrate. [Measuring it yourself](#measuring-it-yourself)
  shows how to check on your setup.

## Requirements

- Windows 10 or 11 PC with an **NVIDIA** GPU (Steam Link encodes with NVENC; this hooks that encoder).
- SteamVR with Steam Link, and a Steam Frame.
- For installing the headset part from the PC: SSH turned on on the Frame (once, below) and the Windows OpenSSH
  client (built into Windows 10 and 11).

## Install

Download `RuBi-PC-<version>.zip` from the release page and extract it.

**PC**

1. Close SteamVR.
2. If Steam Link Pyrowave's PC part is installed, turn it off: both hook the same encoder, and this driver stays
   inactive while Pyrowave's is loaded. Create an empty file `%TEMP%\slp_driver_disabled` (delete it to turn
   Pyrowave back on).
3. Double-click `Install.cmd`. It installs to `%LOCALAPPDATA%\Programs\RuBi` (no administrator
   rights), registers the SteamVR driver, adds **RuBi** to the Start menu and an uninstall entry to
   *Settings > Apps*, then opens the app on its Headset page.

**Steam Frame** (once, and again after an update that ships a newer headset part)

The headset part is Steam Link Pyrowave's Frame package (same author), shipped unchanged inside this download; the
version is in `HEADSET_VERSION`. You do not need to use the Pyrowave codec, and there is nothing else to download.

1. Turn SSH on, once: on the Frame, switch to Desktop Mode, open Konsole, type `passwd` to set a password (if you
   haven't already), then `sudo systemctl enable --now sshd`.
2. In the app, open **Headset** and press **Install or update on the Frame** (or double-click `Install-Frame.cmd`). A
   window asks for the Frame's address (its name, or the IP address shown in the Frame's Wi-Fi settings) and the
   Frame's password. You type it yourself; it is never stored. The first install also sets up an SSH sign-in key for
   this PC (in `%LOCALAPPDATA%\RuBi\ssh`, added to `~/.ssh/authorized_keys` on the Frame), so later
   updates need no password. Anyone who can read your Windows files could use that key to sign in to the Frame, as
   with a saved password. **Remove from the Frame** takes it off again; `Install-Frame.cmd -NoKey` skips it.
3. Say yes when it offers to reboot the Frame.

Without SSH: copy `SteamLinkPyrowave-Frame-<version>.tar.gz` (in the package's `frame` folder, or attached to the
release page) to the Frame, extract it in Desktop Mode and run `./install.sh --full-colour` in Konsole in that folder,
then reboot.

What it changes on the Frame: it adds `~/.local/lib/slp` and one Vulkan layer file
(`~/.local/share/vulkan/implicit_layer.d/slp_layer.json`), both in your home folder. With full colour on, Steam Link
and the SteamVR compositor load that layer; it rebuilds the packed picture after decoding, and normal streams pass
straight through.

> **Full colour hooks into the SteamVR compositor on the Frame, so a SteamOS or SteamVR update can break it** until a
> new headset part is out. If the picture looks wrong or SteamVR misbehaves after an update, set Colour to **Off** in
> the app; if that doesn't fix it, use **Remove from the Frame**. The same goes for Steam Link updates on the PC side:
> RuBi hooks Steam Link's encoder, and the log says if it can't. Nothing in SteamOS, SteamVR or the system is changed. **Remove from the Frame** in the app (or
`~/.local/lib/slp/uninstall.sh`) takes it out again, along with this PC's sign-in key. If you also use Steam Link
Pyrowave, that removes its headset part too, since it is the same one.

Then start SteamVR and stream to the Frame as usual.

## Settings

The app (Start menu > **RuBi**) has every setting, shows what the driver is doing and the latency
from Steam Link's own timing captures. It saves to `%LOCALAPPDATA%\RuBi\settings.txt`, which you can
also edit by hand (`settings.example.txt` documents every line). Changes apply within a second unless noted.

- `mode` (the app's **Colour** choice): `off` (Steam Link's own 4:2:0 stream), `422`, `444f` (**4:4:4 Foveated**,
  recommended and the default since 1.0.0) or `444`. The taller picture has to fit the Frame's decoder, which takes
  no more pixels than Steam Link's own largest stream (1536x6144): `444f` (1.5x tall) handles streams up to 1216 wide,
  `444` (2x tall) up to 1024 wide, both in multiples of 64, and `422` up to 1280 wide. Wider streams use 4:2:2, or
  stay stock if that doesn't fit either. If the headset still can't decode a packed size (Steam Link then keeps
  restarting the stream with no picture), RuBi notices within a few seconds and sends that size stock, with a notice
  in the app.
- `mode=444f`: 4:4:4 only in the sharp area you're looking at (Steam Link's gaze insets), with Steam Link's own
  4:2:0 around it. The picture is 1.5x tall instead of 2x, so there's less to encode and send, and it fits wider
  streams. Needs the headset
  part 1.2.0 or newer (the one shipped since 1.0.0; older ones show a scrambled picture). A stream
  whose width isn't a multiple of 64, or that isn't Steam Link's usual four stacked views, uses 4:4:4 (or 4:2:2 if
  it's too wide for that).
- `luma_adjust`, `colour_qp` and `adaptive_strength` are in the app: Advanced > Fine tuning (Luma adjustment shows with 4:2:2), and RuBi AQ strength under RuBi AQ.
- `luma_adjust`: `1` (default) keeps the brightness of thin coloured detail exact in 4:2:2.
- `colour_qp`: a quality offset for the colour; positive spends fewer bits on colour, negative more.

### Optional: picture quality (all off by default; app: Stream > Picture)

- `multiplier`: `0.5`–`2.0` (default `1.0`) multiplies Steam Link's own HEVC bitrate, with no file patches (the
  dongle's 232 Mbps link limit included). Steam Link changes its bitrate on nearly every frame; RuBi multiplies each
  change, so it follows Steam Link's target up and down, including its own back-off when the link gets worse. Above
  `1.0`, a keyframe request or encoder reset from Steam Link (a lost frame) trims half the extra for a moment, then it
  climbs back within about 0.3 s, never below `1.0`x. Steam Link still paces and protects the stream for its own
  bitrate, so above `1.0` there's less room for its error correction. Steam Link encodes at about two thirds of its
  link estimate, so above about `1.5` RuBi sends more than Steam Link thinks the link can carry. Raise it in small
  steps and watch the retransmit count in Steam Link's debug overlay. Works with every colour mode, Off included. Switches live;
  `rubi.log` shows the bitrate before and after every 10 s (`bitrate 1.20x ...`).
- `rate_control`: `vbr` (default) is Steam Link's own variable bitrate: it can drop when a picture is easy to encode and
  peak about 15% above the target. `cbr` (app: Stream > Bitrate and smoothness > Rate control) is NVENC's constant bitrate at the same target, which
  keeps aiming for the target. Very calm pictures can still use fewer bits; RuBi doesn't pad them. Works with HEVC and AV1,
  every colour mode (Off included) and the multiplier. Switches live; every 10 s `rubi.log` shows which one is in use, the
  bitrate asked for and the bitrate really used.
- `adaptive`: `1` turns on RuBi AQ, RuBi's own adaptive quantisation: flat areas (sky, walls, gradients) get more bits and
  busy, detailed areas fewer, where the errors are hidden. It does the job of NVENC's `aq` in a small GPU pass instead
  of inside NVENC (about 0.1 ms per frame, no extra encode time), and it keeps Steam Link's foveation (the periphery
  stays cheap). `adaptive_strength` is `0.2`–`3` (default `1.0`). Switches live, with a full colour mode on (with
  `mode=off` every frame passes through untouched). Use it instead of `aq`, not with it.
- `codec`: `av1` sends the stream as AV1 instead of HEVC (experimental): a cleaner picture at the same bitrate, with every
  colour mode, RuBi AQ and Steam Link's foveation. It needs an RTX 40 series card or newer and the headset part 1.2.3
  or newer (shipped with RuBi 1.1.0). From the next stream start. If the card or driver can't do AV1, the app greys it out and says why, and the stream stays HEVC.
- `two_pass`: `1` turns on NVENC's two-pass rate control (quarter-resolution first pass).
- `aq`: `1` turns on NVENC's spatial adaptive quantisation; `aq_strength` is `1`–`15` (`0` = NVENC's default).
- Two-pass and AQ add encode time (more with the taller full colour picture), and apply from the next stream start
  (reconnect the Frame or restart SteamVR after changing them). Measured in a detailed Half-Life: Alyx scene with
  colour Off: `two_pass` raised encode time from about 1.5 to 2.2 ms (latency about +2 ms in total), NVENC's `aq`
  from about 1.5 to 7 ms (latency +5.5 ms or more). RuBi's `adaptive` (with 4:4:4 Foveated) cost nothing measurable
  there, so it's the one to use.

### Optional: encoder latency experiments (1.0.0, all off by default; app: Advanced > Fine tuning)

At each stream start, `rubi.log` lists Steam Link's own encoder settings (`Steam Link's encoder: preset ..., tuning
...`). Compare the Enc band in Steam Link's debug graph with each option on and off.

- `preset`: `1`–`7` uses NVENC preset P1 (fastest) to P7 (best quality) instead of Steam Link's own (P2); `0` =
  Steam Link's. Applies from the next stream start.
- `gpu_priority`: `-7`–`7`, the GPU priority of Steam Link's video work (its colour conversion and copies, and RuBi's
  packing), so it doesn't wait behind the game when the GPU is busy; `0` = leave it. Switches live. Windows may
  refuse values above 0; the log says so. Like `adaptive`, it only acts with a full colour mode on.
- If NVENC refuses a preset, that stream runs with Steam Link's own settings (logged).

### Optional: Steam Link pacing (all off by default; app: Stream > Bitrate and smoothness)

If another tool already changes Steam Link's pacing, turn each one on in one place only.

- `faster_recovery`: `1` makes Steam Link's frame pacing come back 4x faster after a hitch.
- `no_slow_reset`: `1` stops Steam Link restarting its encoder (with a full keyframe) whenever handing a frame to
  NVENC takes over 10 ms. That's easier to hit with the taller full colour picture.
- These two change Steam Link's code in memory while it runs, never the file on disk. They switch live; `0` puts
  Steam Link's own code back, and so does restarting SteamVR. If a Steam Link update changes that code, the log says
  "not found" and Steam Link runs as normal.

## Measuring it yourself

To see what full colour costs on your own setup, compare modes in the same spot of the same game, a minute or so
each, with nothing else changed:

- **The app's Stream page** shows the stream latency (from the game's frame to the decoded picture on the Frame,
  the same span as the debug graph's total) and the Frame's decode time, from Steam Link's own timing captures. Steam
  Link writes one now and then during a stream (`vrlink_aftm_*.csv` in Steam's `logs` folder); the time of the last
  one is shown, so wait for a new one after switching. The line under the figures also gives Steam Link's predicted
  game-to-photon time, which adds the wait until the Frame's display shows the picture, so it reads much higher than
  the debug graph's total. Compare either figure between modes, not one against the other.
- **Steam Link's debug graph** shows the encode, network and decode bands live.
- The app also shows RuBi's own share of each encode (usually well under 1 ms).

## Uninstall

*Settings > Apps > RuBi*, or `Uninstall.cmd`, with SteamVR closed and the Frame on. It offers to remove the headset part
from the Frame over SSH too, along with this PC's sign-in key. If you still use Steam Link Pyrowave, say no: it uses the same
headset part. Without SSH, run `~/.local/lib/slp/uninstall.sh` on the Frame in Desktop Mode. Settings and logs are kept in
`%LOCALAPPDATA%\RuBi`; delete that folder to remove them.
To switch full colour off without uninstalling, choose **Off** in the app, or create an empty file
`%TEMP%\rubi_off` (read when SteamVR starts) to keep the driver from loading.

## Troubleshooting

- **Logs:** PC `%LOCALAPPDATA%\RuBi\logs\rubi.log` (Advanced > Open the driver log in the app);
  headset `/tmp/slp_layer/` ("HEVC FULL COLOUR" lines).
- **Headset install says "Permission denied (publickey,password)":** type the address exactly as you would in your
  own `ssh` command (`steamos@` in front is fine). Since 1.0.0 the installer signs in the same way as `ssh` in a normal
  PowerShell window (your own keys, agent and `~/.ssh/config`) until its own key is set up. If plain `ssh` works but
  the installer still doesn't, run it from that same window: `.\Install-Frame.ps1 -Frame <what you type after ssh>`.
- **A red or amber box in the app:** red means RuBi isn't working, or the stream isn't getting the colour mode you chose;
  amber means it works, but not fully. The box says what to do.
- **Stutter:** look in `rubi.log` for "Steam Link restarted the encoder (#... while streaming)", and for a low first number in
  "Steam Link's target 180-232 Mbps" (every 10 s). Both usually mean the connection can't carry the bitrate: lower the
  bitrate multiplier first.
- **Scrambled or striped picture:** the headset part is missing, too old (`444f` needs 1.2.0), or full colour is not
  enabled on the headset, or the Frame wasn't rebooted after installing. Choose Off in the app, then install the
  headset part from the Headset page.
- **The app says the driver hasn't run:** start SteamVR with Steam Link. If it still says so, check that
  `%TEMP%\rubi_off` doesn't exist and run `Install.cmd` again.
- **The app warns that Steam Link Pyrowave is loaded:** both hook the same encoder; turn one of them off (see Install).
- **The headset install can't connect:** check SSH is on (Install, step 1), the address (the Frame's Wi-Fi settings
  show its IP address) and that the PC and Frame are on the same network.
- **Is an option on?** The app shows the settings in force. `rubi.log` repeats them whenever they change; `adaptive`
  also logs `adaptive quantisation ready` once it runs, and the pacing switches log `[vrlink patch] ... on`.
- **Steam Link stops with "Frame N not in expected state":** a rare failure at stream start, seen when SteamVR, the
  stream and a game all start at once. Restart SteamVR. If it happens with a recent version, please open an issue
  with `rubi.log` and the time it happened.
- Other tools that hook Steam Link's encoder can conflict with this one.

## How it works

- **PC** (`pc/driver/rubi.cpp`): a SteamVR driver that hooks Steam Link's NVENC calls. For each frame it rebuilds the
  picture from Steam Link's RGB view atlas into a taller 10-bit picture with D3D11 pixel shaders, using Steam Link's
  own colour conversion, and encodes it with Steam Link's NVENC session. A small SEI marker in the stream carries the
  layout. The QP map is extended so foveation covers the colour planes. A one-time check compares its brightness
  with Steam Link's own picture and falls back to Steam Link's picture if they disagree. Codecs other than HEVC, and
  sizes the encoder refuses, pass through untouched. With `adaptive`, a small compute pass measures each block's
  detail and adds QP offsets to the same map a frame later, without waiting on the GPU. The pacing switches
  (`pc/driver/vrlink_patch.h`, shared with Steam Link Pyrowave) find their spot in Steam Link's code by byte pattern
  and change it in memory only.
- **Frame:** Steam Link Pyrowave's headset layer sees the marker, rebuilds a 10-bit full-colour image from each
  decoded picture on the GPU and hands it to vrcompositor in place of the 4:2:0 picture (`frame/decoder/unpack.comp`
  and `frame/layer/slp_emu.inc.c` in that project).

## Building

From Linux (Ubuntu 24.04) with MinGW-w64, cmake and ninja:

```
scripts/ci-deps.sh ~/deps          # FreeType + RmlUi for the app, once
RMLUI_PREFIX=~/deps/win ./build.sh  # -> dist/RuBi-PC-<version>.zip
```

**The app's wording** lives in `app/assets/text.txt`, one `key = text` line per sentence (setting names and
descriptions, latency tags, colour modes, card titles, the Headset page, status messages). Edit it in any text editor;
a running app picks changes up within a second, so you can try wording against the installed copy
(`%LOCALAPPDATA%\Programs\RuBi\app\RuBi\assets\text.txt`) and then copy the file into the repo. Keys missing from
the file fall back to the built-in English in `app/src/ui.cpp`. `rubi_preview --dump-text <file>` writes a complete
file (useful after adding a setting).

`build.sh` downloads the Steam Link Pyrowave Frame release named in `HEADSET_VERSION` once (into `build/frame`) and
ships it unchanged; `FRAME_PACKAGE=<file>` uses a local one instead. On Linux, `app/` also builds `rubi_preview`, an
offscreen harness that renders the app's pages to an image.

The GitHub workflow (`.github/workflows/build.yml`) builds on every push (the package is under the run's Artifacts),
and on a published release builds the tag and attaches the PC package and the headset package to the release.

## AI disclosure

This project was built with substantial help from AI: much of the code, the tools and the documentation were written
with Anthropic's Claude, directed by the author, who tested every build on the hardware and reviewed what went in.
Report problems through the issue tracker like any other bug.

## Credits and licence

MIT licensed (see `LICENSE`). The app is based on Steam Link Pyrowave's settings app and uses RmlUi (MIT), FreeType
(FTL) and the Inter and JetBrains Mono fonts (OFL); the headset part is Steam Link Pyrowave's Frame package (MIT, with
its own notices). See `installer/THIRD_PARTY_NOTICES.txt`. `pc/third_party/nvenc/nvEncodeAPI.h` is NVIDIA's NVENC API header (MIT-style licence,
see the header) from FFmpeg's nv-codec-headers; `pc/third_party/openvr` is Valve's OpenVR driver header (BSD-3, see
`OPENVR_LICENSE.txt`). Not affiliated with Valve or NVIDIA.

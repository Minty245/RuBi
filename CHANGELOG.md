# Changelog

Up to 0.4.0 this project was called Steam Link Full Colour (SLFC).

- **Unreleased, Linux (test)**: a SteamVR driver for Linux (`pc/linux`), 4:4:4 Foveated with HEVC on AMD, side by side because AMD's
  encoder stops at 4352 rows. Needs headset layer v7.39 or newer. No app yet: settings.txt and scripts. `build-linux.sh` builds it.
  First run on a real PC and Frame (RX 9070 XT): works. Since then: constant bitrate
  (`rate_control`, filler taken off again) against very large single pictures, encode times split into waiting, drawing and encoding, and restarts while the headset connects no longer switch full colour off.
  Then (linux4): the encoder hears about the bitrate only when it changes (`rate_updates`; Steam Link sends it with every
  picture, and AMD's driver starts its rate control over each time), a limit for single pictures (`picture_cap`), the encoder's
  quality levels (`quality`), the bitrate `multiplier`, all live; the fixes of 1.1.2 and headset layer v7.41; encode times split
  exactly into the game still rendering, drawing and encoding.
- **1.1.2**: the **uninstaller also removes the headset part** from the Frame over SSH, along with this PC's sign-in key. It asks
  first, and if the Frame can't be reached you can try again, remove only the PC part, or cancel. Fixes *Remove from the
  Frame* saying "Headset part removed" when it never reached the Frame, and the headset install saying it worked with a
  damaged package or a wrong password at the last step. **Problems are hard to miss in the app**: a red box when RuBi isn't
  working or the stream isn't getting the colour mode you chose (too wide for 4:4:4, for example), an amber one when only part of
  it is, each with what to do about it. New checks: SteamVR started without RuBi, the Frame still needs its restart after the
  headset install, and Steam Link struggling at the chosen bitrate multiplier (with a button to lower it). The driver log
  lists **every encoder restart**, whatever RuBi is set to, and Steam Link's own bitrate target every 10 s. **Full colour no longer switches itself off on a struggling
  connection**: a size that has streamed fine for 10 s can't be one "the headset can't decode", however often Steam Link restarts
  the stream later (it used to lose that size until SteamVR restarted). Choosing another colour mode also tries again. A headset
  that needs a few seconds before it shows the first AV1 picture no longer costs the stream its full colour: RuBi now gives a new
  size 8 s. In the app, a warning about a stream that has ended says so, and a headset part that is clearly working is no longer
  reported as removed. **Update the headset part too (1.2.4)**: it fixes a black picture when Colour goes to Off and back three
  times or more in one stream.
- **1.1.1**: fixes AV1 never starting on some PCs (the stream restarted over and over, then went back to HEVC). With some
  NVIDIA cards or drivers, the AV1 stream gave Steam Link's largest size (3200x8192) as the picture size, and the headset
  tried to set up for that. The encoder is now opened at the picture's real size, and again when the size changes. The
  log shows the size the stream gives (`AV1 stream size`). The app now checks whether the graphics card and driver can do AV1: if not, AV1 and Best picture
  are greyed out and the app says why. PC only: the headset part stays 1.2.3.
- **1.1.0**: **AV1** as an experimental codec (`codec=av1`, RTX 40 or newer, needs the headset part 1.2.3) with every colour
  mode, RuBi AQ and Steam Link's foveation. **New app layout**: descriptions moved into ? tooltips, one choice each for the codec
  and for adaptive quantization, Quick setup buttons (Steam Link default, Recommended, Best picture), and a line that says
  when the stream needs a restart. **Constant bitrate** (`rate_control=cbr`, live) as an alternative to Steam Link's variable one. Sliders move from step to step. Fixes a possible SteamVR crash after changing the stream size (HEVC too). The log shows
  encode time and bitrate every 10 s.
- **1.0.3**: fixes the headset installer stopping with "Permission denied (publickey,password)" before it asked for
  the password (Windows PowerShell treated ssh's failed key check as fatal). It now uses Windows' own ssh, adds its key
  with the password only (your own keys can't ask for a passphrase that looks like the Frame's password), and fixes the
  Frame's ~/.ssh permissions so the key is accepted, as UmeFrame's installer does.
- **1.0.2**: fixes no picture (Steam Link restarting the stream several times a second) with wide streams. The packed
  picture now stays within the pixel count of Steam Link's own largest stream (1536x6144), which is what the Frame's
  decoder is set up for: 4:4:4 Foveated up to 1216 wide (was 1344), 4:2:2 up to 1280 wide, 4:4:4 unchanged (1024).
  Wider streams fall back to 4:2:2 or stock. A safety net sends a size stock if Steam Link restarts the stream 10 times
  in 3 s while it's packed, with a notice in the app. When the stream is too big for the chosen colour mode, the app
  now says which mode is live instead (e.g. "4:4:4 Foveated doesn't fit this 1280×5120 stream, so it's using 4:2:2").
- **1.0.1**: new **bitrate multiplier** (`multiplier`, 0.5–2.0, live): Steam Link's own bitrate x the multiplier, with
  no file patches, and a short trim back towards 1.0x after a lost frame, as in Steam Link Pyrowave (app: Stream >
  Quality). The headset installer signs in the same way as `ssh` in a normal PowerShell window until RuBi's own key
  works (fixes "Permission denied (publickey,password)" for people who sign in with their own key), and accepts
  `steamos@address` as the address. Release builds only run for a release or by hand.
- **1.0.0**: **renamed RuBi**, easier to set up, and the first version meant for everyone. Installing it
  removes Steam Link Full Colour and moves its settings, headset record and SSH key to `%LOCALAPPDATA%\RuBi`; the
  old `%TEMP%\slfc_off` switch still works. The **RuBi app**
  (Start menu; based on Steam Link Pyrowave's app, desktop only): colour mode, the fine-tuning and experimental options,
  live status from the driver's log (mode, stream size, RuBi's share of each encode, warnings such as Pyrowave also
  being loaded) and the latency from Steam Link's own timing captures. The **headset part ships in the package**:
  Steam Link Pyrowave's Frame package (the version in `HEADSET_VERSION`, unchanged), installed on the Frame from the
  app (or `Install-Frame.cmd`) over SSH with full colour on, and attached to each release for installing on the
  headset itself. The first headset install sets up an SSH sign-in key for the PC, so later updates need no password
  (Remove takes it off the Frame again). The installer adds a Start menu shortcut and a Settings > Apps entry. **4:4:4 Foveated (`444f`) is
  now the default** (was 4:2:2); a `mode` line in an existing settings.txt is kept. It needs the headset part 1.2.0 or
  newer (1.0.0 ships 1.2.2, whose full colour rebuild no longer adds to Steam Link's decode time: full colour costs about
  2 ms instead of 3–5): update the headset from the app's Headset page. The adaptive quantisation setting is now
  called **RuBi AQ** (the `adaptive` key is unchanged). The installers and app now say plainly that full colour hooks
  into the SteamVR compositor, so a SteamOS or SteamVR update can break it until the headset part is updated.
- **0.5.0** (not released on its own; part of 1.0.0): encoder latency experiments, all off by default. At each stream
  start the log lists Steam Link's own encoder settings (preset, tuning, multi-pass, lookahead, AQ, P interval, VBV).
  `preset` (P1-P7) replaces Steam Link's from the next stream start, falling back to its own if NVENC refuses (a
  `tuning` setting was tried and dropped before release: Steam Link's ultra-low latency is the right one for VR); `gpu_priority` (-7..7, live) sets the GPU priority of Steam Link's D3D11 device.
- **0.4.0** (2026-12-04): `mode=444f`: 4:4:4 only in the gaze insets, Steam Link's own 4:2:0 in the wide views; the
  picture 1.5x tall instead of 2x (layout code 4). Needs the Steam Link Pyrowave Frame package 1.2.0 or newer.
  Optional extras, all off by default: `faster_recovery` and `no_slow_reset` (live, in-memory changes to Steam Link's
  pacing; each found by a code pattern and left alone if it doesn't match), `two_pass` and `aq` / `aq_strength`
  (NVENC rate control, HEVC streams, from the next stream start), and `adaptive` / `adaptive_strength`: SLFC's own
  adaptive quantisation, detail measured per QP-map cell on the GPU and added to the QP map a frame later (no
  stall, no extra NVENC work).
- **0.3.0** (2026-11-17): first public release. Needs the Steam Link Pyrowave 1.1.0 Frame package with full colour
  on the headset.
- **0.2.5**: hold vrlink's immediate-context lock around our D3D11 work; log device loss
- **0.2.4**: shaders compiled before the stream; quieter reconfigure log
- **0.2.3**: recover from a refused packed reconfigure; log vrlink's reconfigures
- **0.2.2**: when packing isn't possible, the encoder goes back to Steam Link's size at once
- **0.2.1**: full colour only on HEVC streams; H.264 and other codecs pass through
- **0.2.0**: tiled 4:4:4 (layout 3) so reds get their own area's quality
- **0.1.2**: a refused packed encode goes back to Steam Link's own picture
- **0.1.1**: NVENC picks the HEVC level for every packed picture
- **0.1.0**: packed 4:2:2 and 4:4:4 from vrlink's RGB atlas
- **0.0.2**: raise the HEVC level for tall pictures; refuse per size, not per stream
- **0.0.1** (phase 0): tall-picture test driver

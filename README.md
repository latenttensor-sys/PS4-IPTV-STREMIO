<p align="center">
  <img src="docs/screenshots/1.0.0/banner.png" alt="V7 Player, media player for jailbroken PS4: Stremio, IPTV, Jellyfin and Emby and your own files; 4K HDR, Dolby and DTS, torrents, offline downloads. Lite is free; Premium adds 60 FPS Motion Smoothing" width="100%">
</p>

<p align="center">
  <a href="../../releases/latest"><img src="https://img.shields.io/github/v/release/realityofai32-stack/PS4-IPTV-STREMIO?label=release" alt="Latest release"></a>
  <a href="../../releases"><img src="https://img.shields.io/github/downloads/realityofai32-stack/PS4-IPTV-STREMIO/total?label=downloads&color=brightgreen" alt="Total downloads from GitHub releases"></a>
  <img src="https://img.shields.io/badge/platform-PlayStation%204-003791" alt="Platform: PlayStation 4">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-blue" alt="License: GPL-3.0"></a>
</p>

<p align="center">
  <strong>Xtream Codes · M3U / M3U8 · Stalker / MAG · Jellyfin / Emby · Stremio add-ons · Torrents · Live TV · Movies · Series · Local Media · Network Shares · Offline Downloads</strong>
</p>

<h3 align="center">
  <a href="../../releases/latest">Download V7 Player Lite (free)</a>
  &nbsp;·&nbsp;
  <a href="https://www.patreon.com/V7Player/posts/v7-player-178023646">Get V7 Player Premium</a>
</h3>
<p align="center">Premium Holiday Launch Price: <strong>$4.99 through December 31, 2026</strong> ($9.99 from January 1, 2027)</p>

> **1.1.1: startup fix.** On consoles with any system software other than 13.02, and on every PS4 Pro, 1.1.0
> went straight back to the PS4 Home screen at launch ("V7 Player could not start its video output"). 1.1.1 fixes
> this for Lite and Premium; nothing else changes. If 1.1.0 did not open for you, install 1.1.1 over it.
> [1.1.1 release notes](docs/releases/v1.1.1.md)

## See it on your PS4

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/1.0.0/home.jpg" alt="V7 Player Home with Continue Watching"></td>
    <td width="50%"><img src="docs/screenshots/1.0.0/stremio_catalog.jpg" alt="V7 Player Discover screen with a Stremio catalog"></td>
  </tr>
  <tr>
    <td align="center"><sub><b>Home</b>: Continue Watching</sub></td>
    <td align="center"><sub><b>Discover</b>: your Stremio catalogs</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/screenshots/1.0.0/movies.jpg" alt="Movies"></td>
    <td width="50%"><img src="docs/screenshots/1.0.0/playback_options.jpg" alt="Playback options during a film"></td>
  </tr>
  <tr>
    <td align="center"><sub><b>Movies</b>: every source in one library</sub></td>
    <td align="center"><sub><b>Playback options</b>: audio, subtitles, video</sub></td>
  </tr>
</table>

<sub>Taken on a PS4 with V7 Player Premium 1.0.0. Posters and the paused film's picture belong to their owners and are
blurred; nothing else was changed ([CREDITS.txt](docs/screenshots/1.0.0/CREDITS.txt)).</sub>

## New in 1.1.0: 4K, HDR and cinema sound on your PS4

V7 Player 1.1.0 brings a new video engine that sends the picture straight to the PS4's video output. It is the
biggest update since launch, and every playback feature below is included in the free **Lite** edition as well as
in **Premium**.

- **Full-resolution 4K.** 4K UHD and cinema-scope 4K are decoded at full resolution and scaled once, cleanly, for
  your screen, at the film's own frame rate (2160p24 and 50 fps 4K HLG verified on a PS4). 4K plays exactly as it was
  made: Motion Smoothing and Picture Restoration are reserved for sources up to 1080p, so every 4K frame goes to
  decoding and display.
- **HDR, handled for you.** On an HDR10 TV, V7 switches the output to HDR10 by itself. On an SDR TV, HDR10 and HLG
  are tone-mapped to SDR so highlights and shadows keep their detail. Display P3 colours are converted correctly,
  and Dolby Vision-only streams are labelled in the source list before you press Play.
- **Cinema sound on any TV or headset.** Dolby Digital, Dolby Digital Plus (including the 5.1 mix of Atmos
  tracks), Dolby TrueHD, DTS and DTS-HD Master Audio are decoded and mixed down to clean stereo, in sync with the
  picture. TrueHD 5.1 and Dolby Atmos test tracks passed on a PS4.
- **Graphics checked on your console.** At the first start V7 tests the PS4's graphics processor itself and turns
  on every feature that passes. No firmware lists, no manual setup. With Premium this unlocks **Motion Smoothing
  for 1080p** and Picture Restoration up to 1080p on every console that passes the check.
- **Stremio, the way you set it up.** Sources follow your Stremio account: your add-ons, in your order, with every
  add-on's results. Up to 100 add-ons are asked, so titles that showed one or no source in 1.0.0 now show them
  all. Pick a source once and V7 remembers it; the next episode continues with the same release. You stay signed
  in, and your add-ons, library, progress and Stremio Premium catalog order sync at every start.
- **Rock-solid playback.** A crash when resuming after a long pause is fixed, hardware decoding recovers on its
  own, and your position is saved every 15 seconds. The new engine completed a 139-step console validation with
  zero crashes.
- **Also new:** SMB 2 / 3 network shares from your PC or NAS, a buffer bar, per-source audio and subtitle
  languages, simpler settings, L1 / R1 navigation everywhere, and German, Spanish, French, Portuguese and Russian.

[Full 1.1.0 release notes](docs/releases/v1.1.0.md) · [Install](#install) · [User guide](docs/USER-GUIDE.md)

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/1.0.0/video_enhancement.jpg" alt="Video settings (Premium)"></td>
    <td width="50%"><img src="docs/screenshots/1.0.0/appearance.jpg" alt="Appearance settings"></td>
  </tr>
  <tr>
    <td align="center"><sub><b>Video settings</b> (Premium)</sub></td>
    <td align="center"><sub><b>Appearance</b>: accent colours</sub></td>
  </tr>
</table>

## Watch your own media

Use the DualShock 4 to switch between live TV, films and series. Open the programme guide over a live channel,
scan a QR code to connect Stremio, stream torrents from your add-ons or download episodes for offline viewing.
V7 also plays local files, IPTV, Jellyfin and Emby libraries. You can adjust subtitle styling during playback.

<p align="center">
  <img src="docs/screenshots/1.0.0/source_types.jpg" alt="The five source types in Add Source" width="100%">
</p>

> V7 Player is a player only. It provides no channels, subscriptions, add-ons, playlists, accounts or content, and is
> not affiliated with any provider. You add your own lawful sources.

## Lite and Premium

<p align="center">
  <img src="docs/screenshots/1.0.0/lite-vs-premium.png" alt="V7 Player Lite is free; V7 Player Premium is a one-time purchase: Holiday Launch Price 4.99 US dollars through December 31, 2026, 9.99 US dollars from January 1, 2027" width="100%">
</p>

Lite is free. Premium adds **Motion Smoothing** (50 or 60 fps on compatible sources up to 1080p),
**Picture Restoration** (less blocking and banding in low-bitrate streams), **Dialogue Enhancement** and
**Night Mode**. It is a one-time purchase on [Patreon](https://www.patreon.com/V7Player/posts/v7-player-178023646)
and includes every Premium 1.x update, with no subscription, DRM, account or activation. Both editions are the same
open-source program, and Premium installs beside Lite with the same sources and settings.

<p align="center">
  <a href="../../releases/download/v1.1.1/V7-Premium-Showcase-1080p60.mp4"><img src="docs/screenshots/1.0.0/video-premium-showcase.png" alt="Watch: V7 Player Premium in one minute, 24 FPS film against 60 FPS with V7 Premium (video, 57 seconds)" width="100%"></a>
</p>
<p align="center">
  <b><a href="../../releases/download/v1.1.1/V7-Premium-Showcase-1080p60.mp4">▶ Premium in one minute</a></b> (57 s, with sound)
  &nbsp;·&nbsp;
  <b><a href="../../releases/download/v1.1.1/V7-Premium-Motion-Smoothing-1080p60.mp4">▶ Motion Smoothing, 24 vs 60 FPS</a></b> (21 s)
  <br><sub>1080p60. Each shows the difference in real time and at half speed; play it in a video player for all 60
  frames a second. 1.0.0 demos: <a href="../../releases/download/v1.0.0/V7-Motion-Smoothing-24-vs-60-1080p60.mp4">Motion Smoothing</a>
  · <a href="../../releases/download/v1.0.0/V7-Premium-Picture-and-Sound-1080p.mp4">Picture &amp; Sound</a></sub>
</p>

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/1.0.0/premium-motion-smoothing.png" alt="Motion Smoothing: ten 60 Hz refreshes of a 24 FPS film; without it the picture jumps and repeats, with it every refresh shows a new picture"></td>
    <td width="50%"><img src="docs/screenshots/1.0.0/premium-picture-restoration.png" alt="Picture Restoration: a 4 Mbit/s MPEG-2 stream before and after, at 3x zoom; the square blocks are smoothed away and block edges drop by 41 percent"></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/screenshots/1.0.0/premium-dialogue-enhancement.png" alt="Dialogue Enhancement: dialogue 4 to 5 dB further above music and effects in two measured scenes"></td>
    <td width="50%"><img src="docs/screenshots/1.0.0/premium-night-mode.png" alt="Night Mode: one minute of loudness, off and on; the quiet-to-loud range drops from 20.6 to 11.0 LU"></td>
  </tr>
</table>

<sub>Demos and Premium pictures were made with V7 Player's own video and audio code (1.1.1 for the Motion Smoothing and
Picture Restoration pictures and the new videos, 1.0.0 for the rest) on a PC, using open films by
the Blender Foundation (Sintel, Tears of Steel, Big Buck Bunny; CC BY 3.0). They are not PS4 recordings; the PS4 draws
the same frames on its graphics processor. Details: [CREDITS.txt](docs/screenshots/1.0.0/CREDITS.txt),
[motion-demo](scripts/marketing/motion-demo/README.md).</sub>

## Install

**Requirements:** a PS4, PS4 Slim or PS4 Pro that can install homebrew packages (for example with GoldHEN), and a
USB drive formatted exFAT or FAT32.

1. Download `V7-Player-Lite-1.1.1.pkg` from [Releases](../../releases/latest) (checksums in `SHA256SUMS`).
2. Copy it to the USB drive and install it with your package installer.
3. Start **V7 Player Lite** and choose **Add Source**, or **Local Media**.

**Updating:** install 1.1.1 over V7 Player 1.1.0, 1.0.0, v0.5.0 or V7 IPTV v0.4.0. Your sources, accounts, settings,
favorites, history, Continue Watching and downloads are kept. Premium installs the same way as a separate app, and
Premium 1.1.1 installs over Premium 1.1.0 or 1.0.0. Both editions share `/data/PS4IPTV/`; if you use both, update both.

**Good to know**

- Sound is delivered as stereo PCM: there is no Dolby / DTS bitstream passthrough to a receiver.
- AV1 and Dolby Vision video cannot be decoded; V7 labels Dolby Vision-only streams so you can pick another.
- HTTPS servers must offer TLS 1.2, and HTTPS addresses need a host name rather than an IP number.
- Stremio YouTube, external-link, Usenet and DRM streams are not supported.
- Stalker / MAG is experimental, M3U is Live TV only, and there is no recording or catch-up.

## More

- [User guide](docs/USER-GUIDE.md): sources, Stremio and torrents, controls, every known limitation
- Release notes: [1.1.1](docs/releases/v1.1.1.md) (startup fix) and [1.1.0](docs/releases/v1.1.0.md) (what's new, test results and details)
- **Bugs:** use the [issue form](../../issues/new/choose) and attach *Settings › Advanced › Export diagnostics*
  (passwords and addresses removed). Never post passwords, MAC addresses or playlist links.
- **Security problems:** [SECURITY.md](SECURITY.md). **Premium purchases:** Patreon messages.

## License

Lite and Premium are free software under the GNU GPL version 3 ([LICENSE](LICENSE); third-party credits in
[NOTICE](NOTICE)). [Project code at v1.1.1](https://github.com/realityofai32-stack/PS4-IPTV-STREMIO/tree/v1.1.1).
The complete source bundle with third-party dependencies is provided on the release page. See
[building](docs/ng25/BUILDING.md), [library security fixes](docs/release-1.0.0/DEPENDENCY-SECURITY.md) and
[CONTRIBUTING.md](CONTRIBUTING.md).

PlayStation, PS4 and DualShock are trademarks of Sony Interactive Entertainment Inc. This project is not affiliated
with or endorsed by Sony.

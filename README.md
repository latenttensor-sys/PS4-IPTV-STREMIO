<p align="center">
  <img src="docs/screenshots/1.0.0/banner.png" alt="V7 Player: Live TV, films, series and Stremio for jailbroken PS4" width="100%">
</p>

<p align="center">
  <a href="../../releases/latest"><img src="https://img.shields.io/github/v/release/realityofai32-stack/PS4-IPTV-STREMIO?label=release" alt="Latest release"></a>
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

## V7 Player 1.1.0 · What changed since 1.0.0

**Play 4K sources from a USB drive, your home network or a stream.** V7 now decodes the full picture and scales it
once for the display. Both **Lite and Premium** include the new video output, HDR handling and Dolby audio playback.

| What you play | What you get on PS4 |
|---|---|
| **4K UHD and cinema 4K** | The base PS4 displays 4K sources at 1080p. A 4K HLG clip at 50 fps passed console testing. Demanding 10-bit HEVC films can still drop frames. |
| **HDR10 and HLG** | V7 automatically requests HDR10 on compatible TVs. HDR-to-SDR conversion passed on PS4. Dolby Vision video decoding is unsupported. We still need to verify HDR10 output on an HDR TV. |
| **Dolby Digital Plus and Dolby TrueHD** | V7 mixes multichannel sound to stereo PCM for your TV or headphones. TrueHD 5.1 and two Dolby Digital Plus tracks carrying Atmos passed console tests. |
| **Dolby Atmos in Dolby Digital Plus** | You hear the underlying 5.1 mix in stereo. V7 does not render height effects or pass an Atmos bitstream to a receiver. |

### Fixes you’ll notice

- **Missing Stremio sources.** V7 now queries up to 100 eligible add-ons. Results appear as they arrive, in your
  Stremio order. Audio and subtitle preferences no longer hide or reorder streams.
- **No more guessing which stream will play.** Press **Play** to pick a source the first time. V7 remembers it
  once playback starts and offers the list again if the source disappears or fails.
- **Sign-in and sync.** V7 keeps you signed in after a restart and syncs at sign-in and every launch. It also reads
  catalog order, hidden rows and custom names when your Stremio Premium account supplies them.
- **Resuming after a long pause.** Fixed a crash when a server closed an idle connection. V7 can reconnect when
  you press Play again. It also saves your position every 15 seconds.
- **1080p Motion Smoothing.** V7 now tests each graphics feature instead of relying on a single firmware version. In Premium, a console that passes the
  checks can use Motion Smoothing above 720p and Picture Restoration up to 1080p. No manual GPU setup is needed.
- **Automatic decoder recovery.** After three consecutive hardware decoding failures, V7 switches temporarily to
  software and retries hardware on its own.

You can also play from **SMB 2/3 shares** on a PC or NAS, see how much video has buffered and choose audio and
subtitle preferences for each source. The interface now supports seven languages.

[Full 1.1.0 release notes](docs/releases/v1.1.0.md) · [Update instructions](#install) · [Compatibility](#compatibility)

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/1.0.0/home.jpg" alt="V7 Player Home with Continue Watching"></td>
    <td width="50%"><img src="docs/screenshots/1.0.0/playback_options.jpg" alt="Playback options during a film"></td>
  </tr>
  <tr>
    <td align="center"><sub>Home</sub></td>
    <td align="center"><sub>Playback options</sub></td>
  </tr>
</table>

## Watch your own media

Use the DualShock 4 to switch between live TV, films and series. Open the programme guide over a live channel,
scan a QR code to connect Stremio, stream torrents from your add-ons or download episodes for offline viewing.
V7 also plays local files, IPTV, Jellyfin and Emby libraries. You can adjust subtitle styling during playback.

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

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/1.0.0/premium-motion-smoothing.png" alt="Motion Smoothing: five 60 Hz refreshes of a 24 FPS film; without it each film frame repeats, with it every refresh shows a new frame"></td>
    <td width="50%"><img src="docs/screenshots/1.0.0/premium-picture-restoration.png" alt="Picture Restoration: a low-bitrate stream before and after, at 3x zoom, with measured blocking and banding"></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/screenshots/1.0.0/premium-dialogue-enhancement.png" alt="Dialogue Enhancement: dialogue 4 to 5 dB further above music and effects in two measured scenes"></td>
    <td width="50%"><img src="docs/screenshots/1.0.0/premium-night-mode.png" alt="Night Mode: one minute of loudness, off and on; the quiet-to-loud range drops from 20.6 to 11.0 LU"></td>
  </tr>
</table>

**Demo videos from 1.0.0:** [Motion Smoothing, 24 vs 60 FPS](../../releases/download/v1.0.0/V7-Motion-Smoothing-24-vs-60-1080p60.mp4)
(1080p60, 47.5 MB) · [Picture & Sound, before and after](../../releases/download/v1.0.0/V7-Premium-Picture-and-Sound-1080p.mp4)
(1080p, 74 s, 76 MB, with sound). Play them in a video player; a browser may not show all 60 frames a second.

<sub>Demos and Premium pictures were made with V7 Player 1.0.0's own video and audio code on a PC, using open films by
the Blender Foundation (Sintel, Tears of Steel, Big Buck Bunny; CC BY 3.0). They are not PS4 recordings; the PS4 draws
the same frames on its graphics processor. Details: [CREDITS.txt](docs/screenshots/1.0.0/CREDITS.txt),
[motion-demo](scripts/marketing/motion-demo/README.md).</sub>

## Screenshots from 1.0.0

<p align="center">
  <img src="docs/screenshots/1.0.0/source_types.jpg" alt="The five source types in Add Source" width="100%">
</p>

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/1.0.0/stremio_catalog.jpg" alt="V7 Player Discover screen with a Stremio catalog"></td>
    <td width="50%"><img src="docs/screenshots/1.0.0/movies.jpg" alt="Movies"></td>
  </tr>
  <tr>
    <td align="center"><sub>Discover (Stremio catalog)</sub></td>
    <td align="center"><sub>Movies</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/screenshots/1.0.0/video_enhancement.jpg" alt="Video settings (Premium)"></td>
    <td width="50%"><img src="docs/screenshots/1.0.0/appearance.jpg" alt="Appearance settings"></td>
  </tr>
  <tr>
    <td align="center"><sub>Video settings (Premium)</sub></td>
    <td align="center"><sub>Appearance</sub></td>
  </tr>
</table>

<sub>Taken on a PS4 with V7 Player Premium 1.0.0. Posters and the paused film's picture belong to their owners and are
blurred; nothing else was changed ([CREDITS.txt](docs/screenshots/1.0.0/CREDITS.txt)).</sub>

## Install

You need a PS4 that installs homebrew packages (for example with GoldHEN).

1. Download `V7-Player-Lite-1.1.0.pkg` from [Releases](../../releases/latest) (checksums in `SHA256SUMS`).
2. Copy it to an exFAT or FAT32 USB drive and install it with your package installer.
3. Start **V7 Player Lite** and choose **Add Source**, or **Local Media**.

It installs over V7 Player 1.0.0, v0.5.0 and V7 IPTV v0.4.0 and keeps your sources, accounts, settings, history and
downloads. Premium installs the same way, as a second app, and Premium 1.1.0 installs over Premium 1.0.0. Data
lives in `/data/PS4IPTV/`. If you use both editions, update both. You may need to sign in to Stremio once after upgrading.

## Compatibility

| Console | Status |
|---|---|
| Base PS4, system software 13.02 with GoldHEN | Tested on the developer's console |
| Base PS4 / Slim, system software 9.00 – 12.x | Not tested; expected to work. The graphics processor is checked automatically |
| PS4 Pro | Not tested; runs as a base PS4 |

Jellyfin / Emby, Stremio, network shares and torrents were tested against local test servers and on a PC.

**Known limitations**

- Audio is stereo (no AC-3 / DTS passthrough). No AV1. HDR10 output has not yet been confirmed on an HDR TV.
- 4K is shown at 1080p. A demanding 4K HEVC film can play at about 15 of its 24 frames a second, as the console
  decodes HEVC in software; lighter 4K streams play in real time. Premium's video features work up to 1080p. For the
  smoothest playback, pick the stream marked *Recommended for PS4*.
- HTTPS servers must offer TLS 1.2, and HTTPS addresses need a host name rather than an IP number.
- Stremio YouTube, external-link, Usenet and DRM streams are not supported.
- Stalker / MAG is experimental, M3U is Live TV only, and there is no recording or catch-up.

## More

- [User guide](docs/USER-GUIDE.md): sources, Stremio and torrents, controls, every known limitation
- [Release notes](docs/releases/v1.1.0.md): what's new, test results and details
- **Bugs:** use the [issue form](../../issues/new/choose) and attach *Settings › Advanced › Export diagnostics*
  (passwords and addresses removed). Never post passwords, MAC addresses or playlist links.
- **Security problems:** [SECURITY.md](SECURITY.md). **Premium purchases:** Patreon messages.

## License

Lite and Premium are free software under the GNU GPL version 3 ([LICENSE](LICENSE); third-party credits in
[NOTICE](NOTICE)). [Project code at v1.1.0](https://github.com/realityofai32-stack/PS4-IPTV-STREMIO/tree/v1.1.0).
The separate source bundle with third-party dependencies is pending upload. See
[building](docs/ng25/BUILDING.md), [library security fixes](docs/release-1.0.0/DEPENDENCY-SECURITY.md) and
[CONTRIBUTING.md](CONTRIBUTING.md).

PlayStation, PS4 and DualShock are trademarks of Sony Interactive Entertainment Inc. This project is not affiliated
with or endorsed by Sony.

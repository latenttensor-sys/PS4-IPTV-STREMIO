# V7 Player 1.0.0: launch demos made with V7 Player's own code

These tools are not part of the app. They show what V7 Player Premium does, using the app's own processing on
openly licensed films. Everything here runs on a PC.

- **Motion Smoothing** runs through `src/player/enhance` exactly as the app's FFmpeg filter (`vf_v7video`) drives it
  on the PS4: one `VideoSession`, the app's fixed configuration (`PLAYBACK_QUALITY`), a 60000/1001 Hz screen.
  - On the PS4 the graphics processor draws the generated frames. It produces the same bytes as the processor code
    used here; the console checks this every session.
- **Picture Restoration** uses the processor twin of the graphics program, the same one the host tests use.
- **Dialogue Enhancement and Night Mode** use the filter graphs that `audiofx::plan()` builds
  (`src/player/audio_fx.cpp`), run with FFmpeg.
  - The PC's FFmpeg 8 names one `aresample` option `ochl`; the console's FFmpeg 5.0 calls the same option `ocl`.
    Nothing else changes.
- Nothing is a recording of a PS4, and every picture and video says so.

## Footage

All from the Blender Foundation, licensed Creative Commons Attribution 3.0. Credit the films wherever they are shown.

| Film | File | Source |
|---|---|---|
| Big Buck Bunny (2008) | `big_buck_bunny_1080p_h264.mov`, 24 fps | download.blender.org/peach/bigbuckbunny_movies/ |
| Tears of Steel (2012) | `ToS-4k-1920.mov`, 24 fps | download.blender.org/demo/movies/ToS/ |
| Sintel (2010) | `Sintel.2010.1080p.mkv` (5.1 AC-3), MD5 checked; its trailer, 1080p | download.blender.org/demo/movies/ |

- Use only the picture from Tears of Steel: its soundtrack files are a separate CC BY-ND licence.
- The work folder is `build/marketing-motion/` (git-ignored), with the downloads in `dl-blender/`.

## Steps

1. Build the renderer with `build.sh`. It writes `build/marketing-motion/v7_motion_render`.
2. Run `render_shots.sh build/marketing-motion` to render every shot in `shots.txt` with Motion Smoothing at 60 FPS.
   - Each shot starts one second early, as playback does after a seek, and that second is cut afterwards.
   - It writes `on.y4m` (V7 Player's output) and `off.y4m`: the same refreshes with the processing off, meaning the
     film frame a 59.94 Hz screen shows.
3. Run `compose_motion_video.py build/marketing-motion <out>`.
   - Both panels are composited 1:1 in YUV, and the lossless intermediate segments are bit-identical to the engine
     output.
   - It writes a 2160p60 master for YouTube and a 1080p60 copy.
4. Run `verify_motion_video.sh build/marketing-motion <video> <1|2>` to check:
   - frame timing (every frame 1001/60000 s apart);
   - per-panel cadence (the 24 FPS side repeats about 60% of refreshes, the 60 FPS side none);
   - per-panel PSNR against the engine output.
5. For Picture Restoration, encode a clip like a crowded IPTV channel (x264 veryfast, constant 2.5 Mbit/s, as
   `tests/v7-ng18/make_encodes.sh`), then run `v7_motion_render <clip.y4m> <dir> off 1`.
   - `v7_measure` gives V7 Player's own measurement: blocking, flat share and grain.
6. For audio, run the clip's 5.1 track through `plan(6, …)`'s graph with each setting, and measure EBU R128
   loudness with `ebur128`.
7. Run `compose_feature_video.py build/marketing-motion <out>` for the Picture & Sound video.
   - The sound is left exactly as the chain makes it.
8. Run `../make_premium_graphics.py build/marketing-motion/art <out>` for the still pictures.

## Known limits seen in these renders (say so, never hide them)

- Small, fast-flapping wings, such as the bird in the Sintel trailer at 0:26, tear in generated frames. That shot is
  not used.
- Thin edges passing behind nearer objects can show small notches for a frame, for example the bunny's chin behind
  the flowers.
- Picture Restoration is deliberately gentle. On these encodes it changes 10–25% of pixels, mostly by one or two
  levels, so the difference shows in gradients and dark areas, not across the whole frame.

## 1.1.x showcase (Patreon, GitHub)

The same tools, run on the published 1.1.1 engine (its Motion Smoothing changed after 1.0.0; Picture Restoration
and the audio chain did not). The work folder is `build/marketing-motion/v111/`, beside the 1.0.0 one.

1. Build the renderer from the 1.1.1 source: run this folder's `build.sh` from a checkout of tag v1.1.1, with
   `build/marketing-motion/v111` as its output folder. Link `dl-blender` into that folder.
2. Run `render_shots.sh build/marketing-motion/v111 shots-1.1.txt`.
   - These shots are fast camera moves, where 24 FPS judders most.
3. Picture Restoration: encode Sintel 4:16 (4 s) as MPEG-2 at 8 Mbit/s, the `mpeg2` rate of
   `tests/v7-ng18/make_encodes.sh` (older DVB / IPTV, no deblocking).
   - Decode it to `v111/restore/m2market.y4m`, then run `v7_motion_render m2market.y4m m2market off 1`.
   - On 2.5 Mbit/s x264 the change is real but too small to see in a compressed video. On MPEG-2 the blocking at
     8-pixel edges drops from 2.7 to 1.2 levels in the region shown.
   - For the GitHub picture, encode the same 4 s at 4 Mbit/s (the middle `mpeg2` rate; `-maxrate 4000k
     -bufsize 2000k -g 12 -bf 2`), decode it to `m2market4.y4m` and run `v7_motion_render m2market4.y4m m2market4 off 1`.
     Whole-picture block edges drop from 1.51 to 0.89.
4. Run `compose_premium_showcase.py build/marketing-motion <out> full` for `V7-Premium-Showcase-1080p60.mp4` (57 s:
   all four features, with sound). Run it with `motion` instead of `full` for `V7-Premium-Motion-Smoothing-1080p60.mp4`
   (21 s, Motion Smoothing only).
   - What the viewer sees:
     - real time, as a split screen;
     - half speed, side by side: each refresh is shown twice, and a strip lights up for every new picture;
     - voice and music meters (the clip's 5.1 channels at the downmix levels of `plan(6)`);
     - a loudness meter (400 ms).
   - Every frame is 1001/60000 s apart (MP4 timescale 60000). In the split section the 24 FPS half repeats 60% of
     refreshes and V7's half repeats none.
   - The slow motion survives a 30 FPS transcode, so the difference also shows on Patreon and on phones.
5. Run `../make_premium_graphics_1_1.py build/marketing-motion <out>` for the pictures:
   - the Motion Smoothing card: ten refreshes, plus the picture's position refresh by refresh;
   - the Patreon product picture, with the holiday price and with the regular price;
   - the video poster, and the README's version of it with a play button;
   - the Picture Restoration card, from the 4 Mbit/s clip.
6. Run `../make_store_logo.py <out>` for the PS4 Homebrew Store cover. It is drawn from the app's brand geometry.

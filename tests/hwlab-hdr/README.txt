V7 HDR DIAGNOSTIC (VHDR00001; VHDR00002 only if asked)
======================================================
Purpose (NEXT3, research): does the PS4's video output switch to HDR (BT.2020 PQ) for a homebrew process, and does
it show a 10-bit PQ picture? A measurement, not a V7 change. No decoding, no network, no user data, no V7 code.
An accepted request or a shown picture is NOT proof of HDR: only the TV switching to HDR is.

Before: the TV's HDR input is enabled; PS4 Settings > Sound and Screen > Video Output Settings > HDR = Automatic.
Run (USB stick inserted, V7 Player closed), ONE launch, about 25 seconds, then it returns to the home screen:
  1. ~4 s  grey bars, ONE white square at the top-left (SDR).
  2. ~15 s grey bars, TWO squares (the PQ picture). LOOK AT THE TV NOW: did it show its HDR sign / switch mode?
           Write down: HDR sign yes / no; picture: six grey steps / all black / all white / wrong colours / garbage.
  3. ~3 s  grey bars, THREE squares (back to SDR).
A black screen that stays, an error code (CE-xxxxx) or a crash is a RESULT too: write it down, close it from the
system menu.
Bring back the stick: V7-HDR-VHDR00001-run000001.log (a crashed run is copied from /data/V7HDR the next start).

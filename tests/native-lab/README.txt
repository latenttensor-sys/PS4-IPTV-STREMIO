V7 NATIVE LAB (NATIVE cycle, research - not V7 Player)
======================================================
What it measures: a video path for V7 Player without SDL and without Piglet, in the package category that gives
4608 MiB of direct memory (gd). The console's own video output (VideoOut) shows buffers that the GPU fills with
one compute pass (YUV to RGB, scaling, HDR tone mapping or PQ passthrough, the UI layer).

  VNAT00005  everything in one run: video output, GPU compositor (bit-exact check against the processor), refresh
             rates 23.98 / 50 / 59.94 Hz, HDR (BT.2020 PQ) output with X/O questions, 4K HEVC decoded by FFmpeg into a
             1.4 GiB direct-memory frame pool and shown natively (HDR, then SDR), decode speed, and last the steps
             that ask the system risky questions: Sony's HEVC modules and licence state (read only, nothing is
             activated), Piglet under gd step by step
  VNAT00006  4K only, with the package's "7 CPU" attribute
  VNAT00007  without the HDR package attribute and without 4K (only if VNAT00005 does not start)

VNAT00001-4 (NATIVE1) ended in their first memory allocation: PacBrew's malloc asks for 2560 MiB of system flexible
memory, which a gd process does not get. These programs bring their own heap (src/native/heap_ps4.c); the first lines
of every log and /data/V7NAT/V7-NATIVE-<title>-boot.txt say which memory it got.

Each step is journaled. A crash ends only its step: start the app again and it goes on with the next one.
Results: /data/V7NAT/ and the USB stick root, V7-NATIVE-<title>-run<number>.log and ...-summary.txt.
No network, no user data, no V7 Player files are touched. Nothing is activated or changed in the system.

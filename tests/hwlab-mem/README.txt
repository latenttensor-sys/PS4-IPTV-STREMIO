V7 HARDWARE LAB - MEMORY PROFILES (VLAB00001 A, VLAB00002 B, VLAB00003 C, VLAB00004 D)
=====================================================================================
Purpose (NEXT2, research): how much direct and flexible memory the PS4 gives a process under four package
profiles, and whether Piglet (the OpenGL ES renderer V7 Player uses) starts under each. A 4K hardware decoder needs
about 560-630 MB of direct memory; V7's profile gets 768 MiB in all, too little beside the renderer.
This is a measurement, not a V7 change. No decoding, no network, no user data, no V7 code.

  A  V7's own profile (PAID ...0035 + authinfo, category gde)
  B  the game profile homebrew games use (PAID ...0011, category gd)
  C  B, and the process asks the system for 512 MiB of flexible memory (process parameter)
  D  V7's PAID with the game category gd

Each installs beside V7 Player and beside the others (own title IDs). Each writes only /data/V7LAB/.

Run (USB stick inserted, V7 Player closed):
  1. Install the four packages.
  2. Start A. A dark blue screen for about 3 seconds means the renderer started; then it returns to the home
     screen by itself. A black screen that stays, an error code or a crash is a RESULT too: write down the error
     code (CE-xxxxx), close it from the system menu, go on with the next.
  3. Start B, then C, then D the same way. Once each. No need to repeat.
  4. Bring back the stick: V7-LAB-VLAB0000x-run000001.log, one per profile (a run that crashed is recovered from
     /data/V7LAB the next time any of the four starts with the stick inserted).

What each log says: the system software and model, the process parameter (C must show "flexible request 512
MiB"), direct memory total / largest free / flexible free, how much direct memory could really be allocated
(SWEEP, released again at once), whether Piglet started (PIGLET PASS / FAIL with the reason), the same figures with
Piglet running.
Nothing here claims that a profile is safe or suitable for V7 Player: changing V7's profile would be a separate,
tested step.

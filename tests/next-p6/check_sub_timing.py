#!/usr/bin/env python3
"""P6 §11.2, PC: V7's subtitle timing offset (mpv's sub-delay, set while the film plays, as the Timing adjuster does) in
the console's mpv 0.34.1 + FFmpeg (the next1 harness of check_sub_codepages.sh): every cue must appear at its time
plus the offset, also after a seek, after a resume (opening at a position), for a quarter-second step, and for
offsets beyond the old +/-60 s list. Expected times come from timing.srt written by sub_codepage_media.py (75 s film,
cue i at 2 + 6 i s, shown 4 s).
  check_sub_timing.py <next1 exe> <media dir> <log dir>"""
import os
import subprocess
import sys

exe, media, logs = sys.argv[1:4]
os.makedirs(logs, exist_ok=True)
film = os.path.join(media, "timing.mkv")
CUES = [2 + 6 * i for i in range(12)]
SLACK = 0.12
fails = 0


def run(name, steps):
    log = os.path.join(logs, f"timing-{name}.log")
    with open(log, "w") as f:
        subprocess.run(["timeout", "150", exe, film, "sid:1@load"] + steps, stdout=f, stderr=subprocess.STDOUT,
                       check=False)
    appear = []
    prev = "-"
    for line in open(log, encoding="utf-8", errors="replace"):
        if line.startswith("sub "):
            parts = line.rstrip("\n").split(" ", 2)
            text = parts[2] if len(parts) == 3 else "-"
            if text != "-" and text != prev:
                appear.append(float(parts[1]))
            prev = text
    return appear


def check(name, steps, delay, after, until, settle=0.0):
    """cues whose shifted time lies in [after + settle, until] must each appear within SLACK of it. A cue before
    after + settle is only measured: a large earlier offset needs the line's packet from far ahead in the file, which
    mpv reads only with its read-ahead (an embedded track is interleaved with the film)."""
    global fails
    got = run(name, steps)
    want = [c + delay for c in CUES if after + settle <= c + delay <= until]
    miss = [w for w in want if not any(abs(g - w) <= SLACK for g in got)]
    ok = bool(want) and not miss
    fails += 0 if ok else 1
    note = ""
    for w in [c + delay for c in CUES if after <= c + delay < after + settle]:
        late = [g - w for g in got if -SLACK <= g - w <= 3]
        note += f"; first cue after the change {'%.2f s late' % late[0] if late else 'not shown'} (measured)"
    print(f"{'ok  ' if ok else 'FAIL'}  {name}: {len(want) - len(miss)}/{len(want)} cues at time {delay:+.2f} s"
          + (f" (missing {miss}, seen {got})" if miss else "") + note)


check("offset-0", ["end@72"], 0.0, 0.5, 71)
check("later-2.25", ["set:sub-delay=2.25@0.3", "end@72"], 2.25, 0.5, 71)
check("earlier-0.25", ["set:sub-delay=-0.25@0.3", "end@72"], -0.25, 0.5, 71)
check("later-2.25-seek-forward", ["set:sub-delay=2.25@0.3", "seek:37@5", "end@72"], 2.25, 37.5, 71)
check("later-2.25-seek-back", ["set:sub-delay=2.25@0.3", "seek:10@40", "end@30"], 2.25, 10.5, 29)
check("earlier-1.5-resume", ["start:30", "set:sub-delay=-1.5@30.2", "end@72"], -1.5, 30.5, 71)
check("later-61.25-beyond-old-list", ["set:sub-delay=61.25@0.3", "end@74"], 61.25, 0.5, 73.5)
check("earlier-60.5-beyond-old-list", ["set:sub-delay=-60.5@0.3", "end@20"], -60.5, 0.5, 19, settle=3)
print(f"{fails} failure(s)")
sys.exit(1 if fails else 0)

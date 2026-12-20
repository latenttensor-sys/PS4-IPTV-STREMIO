#!/usr/bin/env python3
"""P6 §11.1: films with one embedded SubRip track per legacy code page, and the check (see check_sub_codepages.sh).
  sub_codepage_media.py make <dir>
  sub_codepage_media.py check <dir> <log dir> <stock exe> <v7 exe> <next1 exe>"""
import os
import subprocess
import sys

# (file tag, ISO 639-2, code page V7 gives the language, sentences written for this test)
CASES = [
    ("ell", "ell", 1253, ["Καλημέρα, πώς είσαι σήμερα;", "Η θάλασσα είναι ήρεμη το πρωί.", "Θα τα πούμε αύριο στο σταθμό."]),
    ("heb", "heb", 1255, ["שלום, מה שלומך היום?", "הים שקט מאוד בבוקר.", "נתראה מחר בתחנה."]),
    ("ara", "ara", 1256, ["مرحبا، كيف حالك اليوم؟", "البحر هادئ جدا في الصباح.", "نلتقي غدا في المحطة."]),
    ("fas", "fas", 1256, ["سلام، امروز حالت چطور است؟", "دريا صبح‌ها آرام است.", "فردا در ايستگاه مي‌بينمت."]),  # cp1256 writes yeh as U+064A
    ("lit", "lit", 1257, ["Labas, kaip šiandien sekasi?", "Jūra rytais labai rami.", "Susitiksime rytoj stotyje."]),
    ("tur", "tur", 1254, ["Günaydın, bugün nasılsın?", "Deniz sabahları çok sakin.", "Yarın istasyonda görüşürüz."]),
]
SECS = 40
CUE = [(2 + 6 * i, 6 + 6 * i) for i in range(6)]   # six cues, each sentence twice


def stamp(s):
    return "%02d:%02d:%02d,000" % (s // 3600, s // 60 % 60, s % 60)


def make(d):
    os.makedirs(d, exist_ok=True)
    base = os.path.join(d, "base.mkv")
    if not os.path.exists(base):
        subprocess.run(["nice", "ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i",
                        f"testsrc2=size=640x360:rate=24:duration={SECS}", "-f", "lavfi", "-i",
                        f"sine=frequency=330:sample_rate=48000:duration={SECS}", "-c:v", "libx264", "-preset", "veryfast",
                        "-crf", "30", "-g", "48", "-pix_fmt", "yuv420p", "-threads", "4", "-c:a", "ac3", "-b:a", "96k",
                        base], check=True)
    for tag, lang, cp, lines in CASES:
        srt = os.path.join(d, f"{tag}-cp{cp}.srt")
        with open(srt, "wb") as f:
            for i, (a, b) in enumerate(CUE):
                f.write(f"{i + 1}\n{stamp(a)} --> {stamp(b)}\n{lines[i % len(lines)]}\n\n".encode(f"cp{cp}"))
        raw = open(srt, "rb").read()
        try:
            raw.decode("utf-8")
            sys.exit(f"{srt}: the bytes are valid UTF-8, the case tests nothing")
        except UnicodeDecodeError:
            pass
        subprocess.run(["nice", "ffmpeg", "-nostdin", "-v", "error", "-y", "-i", base, "-i", srt, "-map", "0", "-map",
                        "1:s", "-c", "copy", "-metadata:s:s:0", f"language={lang}", os.path.join(d, f"{tag}.mkv")],
                       check=True)
    # P6 §11.2: a 75 s film with a UTF-8 track, cue i at 2 + 6 i s (check_sub_timing.py)
    timing = os.path.join(d, "timing.mkv")
    if not os.path.exists(timing):
        subprocess.run(["nice", "ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i",
                        "testsrc2=size=640x360:rate=24:duration=75", "-f", "lavfi", "-i",
                        "sine=frequency=330:sample_rate=48000:duration=75", "-c:v", "libx264", "-preset", "veryfast",
                        "-crf", "30", "-g", "48", "-pix_fmt", "yuv420p", "-threads", "4", "-c:a", "ac3", "-b:a", "96k",
                        os.path.join(d, "timing-base.mkv")], check=True)
        srt = os.path.join(d, "timing.srt")
        with open(srt, "w", encoding="utf-8") as f:
            for i in range(12):
                a = 2 + 6 * i
                f.write(f"{i + 1}\n{stamp(a)} --> {stamp(a + 4)}\nSatır {i + 1}: zamanlama denemesi\n\n")
        subprocess.run(["nice", "ffmpeg", "-nostdin", "-v", "error", "-y", "-i", os.path.join(d, "timing-base.mkv"), "-i",
                        srt, "-map", "0", "-map", "1:s", "-c", "copy", "-metadata:s:s:0", "language=tur", timing],
                       check=True)
    print(f"media in {d}")


def run(exe, film, cp, log):
    with open(log, "w") as f:
        subprocess.run(["timeout", "120", exe, film, "opt:speed=4", f"cp:{cp}", "sid:1@load", f"end@{SECS - 2}"],
                       stdout=f, stderr=subprocess.STDOUT, check=False)
    shown = set()
    for line in open(log, encoding="utf-8", errors="replace"):
        if line.startswith("sub "):
            parts = line.rstrip("\n").split(" ", 2)
            if len(parts) == 3 and parts[2] != "-":
                shown.add(parts[2])
    return shown


def check(d, logs, stock, v7, next1):
    os.makedirs(logs, exist_ok=True)
    fails = 0
    for tag, lang, cp, lines in CASES:
        film = os.path.join(d, f"{tag}.mkv")
        want = set(lines)
        res = {}
        for name, exe in (("stock", stock), ("v7", v7), ("next1", next1)):
            got = run(exe, film, cp, os.path.join(logs, f"{tag}-{name}.log"))
            res[name] = (want <= got, len(want & got))
        ok = res["next1"][0]
        expect_v7 = cp <= 1254
        fails += 0 if ok else 1
        if res["v7"][0] != expect_v7:
            fails += 1
        print(f"{'ok  ' if ok and res['v7'][0] == expect_v7 else 'FAIL'}  {lang} Windows-{cp}: next1 {res['next1'][1]}/3 exact, "
              f"v7 (NG23) {res['v7'][1]}/3, mpv stock {res['stock'][1]}/3")
    print(f"{fails} failure(s)")
    return 1 if fails else 0


if __name__ == "__main__":
    if sys.argv[1] == "make":
        make(sys.argv[2])
    else:
        sys.exit(check(*sys.argv[2:7]))

#!/usr/bin/env python3
"""P6 §11.1: V7's legacy code page tables checked against an independent implementation (Python's codecs).

Two places read subtitle bytes that are not UTF-8:
  - src/player/subtitle_text.cpp (external files, before mpv sees them): CP1250..CP1257, 0 = undefined byte
  - scripts/mpv-ps4/sd_ass-v7.patch + sd_ass-next1.patch (embedded tracks, inside the console's libmpv): v7_cp1250..
    v7_cp1257, applied here to mpv 0.34.1's sub/sd_ass.c as build-libmpv-v7.sh NEXT1 does
For every byte 0x80..0xFF the table must give Python's character; where Python has no character (undefined byte),
subtitle_text must give 0 (shown as U+FFFD) and the patch a C1 control (U+0080..U+009F, never drawn as a letter).
Also: every language V7's menu offers maps to a code page that writes its letters (codePageFor / subtitleCodepage).
Usage: audit_codepages.py REPO  -> prints the report, exit 1 on a mismatch."""
import re
import subprocess
import sys
import tarfile
import tempfile

repo = sys.argv[1]
fails = 0


def tables(text, prefix):
    out = {}
    for m in re.finditer(prefix + r"(\d{4})\[128\]\s*=\s*\{(.*?)\};", text, re.S):
        vals = [int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]+)", m.group(2))]
        out[int(m.group(1))] = vals
    return out


def python_char(cp, b):
    try:
        return ord(bytes([b]).decode("cp%d" % cp))
    except UnicodeDecodeError:
        return None


src = open(f"{repo}/src/player/subtitle_text.cpp", encoding="utf-8").read()
with tempfile.TemporaryDirectory() as tmp:
    with tarfile.open(f"{repo}/toolchain/downloads/libmpv-0.34.1.tar.gz") as tar:
        member = tar.getmember("mpv-0.34.1/sub/sd_ass.c")
        member.name = "sub/sd_ass.c"
        tar.extract(member, tmp, filter="data")
    for p in ("sd_ass-v7.patch", "sd_ass-next1.patch"):
        with open(f"{repo}/scripts/mpv-ps4/{p}", "rb") as f:
            subprocess.run(["patch", "-s", "-p1"], cwd=tmp, stdin=f, check=True)
    patch = open(f"{tmp}/sub/sd_ass.c", encoding="utf-8").read()
for name, tabs, undefined_ok in (("subtitle_text.cpp", tables(src, r"const char16_t CP"), lambda v: v == 0),
                                 ("sd_ass-v7.patch", tables(patch, r"static const unsigned short v7_cp"),
                                  lambda v: 0x80 <= v <= 0x9F or v == 0xFFFD)):
    for cp in sorted(tabs):
        t = tabs[cp]
        if len(t) != 128:
            print(f"FAIL  {name} CP{cp}: {len(t)} entries")
            fails += 1
            continue
        bad = []
        undefined = 0
        for i, v in enumerate(t):
            want = python_char(cp, 0x80 + i)
            if want is None:
                undefined += 1
                if not undefined_ok(v):
                    bad.append(f"0x{0x80 + i:02X}: U+{v:04X} for an undefined byte")
            elif v != want:
                bad.append(f"0x{0x80 + i:02X}: U+{v:04X}, Python U+{want:04X}")
        if bad:
            fails += 1
            print(f"FAIL  {name} Windows-{cp}: " + "; ".join(bad[:6]))
        else:
            print(f"ok    {name} Windows-{cp}: 128 bytes as Python's cp{cp} ({undefined} undefined)")

# languages: sample letters each language needs, encoded in the code page V7 picks for it
LANG = {  # ISO 639-2 -> (code page V7 uses for embedded tracks: tracks::subtitleCodepage, letters)
    "tur": (1254, "ğĞışŞİçÇöÖüÜ"), "rus": (1251, "жЖщЩъЪыЫэЭюЮяЯёЁ"), "ukr": (1251, "їЇєЄіІґҐ"),
    "deu": (1252, "äÄöÖüÜß"), "fra": (1252, "éèêëàâçîïôœŒùûüÿ«»"), "spa": (1252, "ñÑáéíóúü¿¡"),
    "por": (1252, "ãõáâêóôçÃÕ"), "pol": (1250, "ąćęłńóśźżĄĆĘŁŃŚŹŻ"), "ces": (1250, "čďěňřšťůžČŘŠŽ"),
    "hun": (1250, "őűŐŰ"), "ron": (1250, "ăâîşţĂÂÎŞŢ"), "ell": (1253, "αβγδεζηθλμξπσςφχψωΆΈΉΊΌΎΏ"),
    "heb": (1255, "אבגדהוזחטיכלמנסעפצקרשת"), "ara": (1256, "ابتثجحخدذرزسشصضطظعغفقكلمنهوي"),
    "fas": (1256, "پچژگک"), "urd": (1256, "ٹڈڑںہے"), "lit": (1257, "ąčęėįšųūžĄČĘĖĮŠŲŪŽ"), "lav": (1257, "āčēģīķļņšūžĀČĒĢĪĶĻŅŠŪŽ"),
    "est": (1257, "äõöüšžÄÕÖÜŠŽ"),
}
for lang, (cp, letters) in LANG.items():
    try:
        letters.encode("cp%d" % cp)
        print(f"ok    {lang}: Windows-{cp} writes {letters}")
    except UnicodeEncodeError as e:
        fails += 1
        print(f"FAIL  {lang}: Windows-{cp} cannot write {letters[e.start:e.end]}")

# the embedded-track path (libmpv) has a table for every code page tracks::subtitleCodepage picks
have = set(tables(patch, r"static const unsigned short v7_cp"))
for lang, (cp, _) in LANG.items():
    if cp not in have:
        fails += 1
        print(f"FAIL  embedded {lang}: the libmpv patch has no Windows-{cp}")
cases = re.search(r"int subtitleCodepage\(.*?\n    \}", open(f"{repo}/src/player/tracks.cpp", encoding="utf-8").read(), re.S)
for lang, (cp, _) in LANG.items():
    if f'"{lang}"' not in cases.group(0) and cp != 1252:
        fails += 1
        print(f"FAIL  tracks::subtitleCodepage does not name {lang} (Windows-{cp})")
print(f"{fails} failure(s)")
sys.exit(1 if fails else 0)

#!/usr/bin/env python3
"""P6 §11.1: which scripts the subtitle font (third_party/fonts-subtitles/V7Subtitles.ttf, the only font the PS4's
libass 0.14.0 has: no fontconfig, no fallback) can draw. Reads the font's cmap itself (formats 4 and 12) and checks the
letters each language needs. "ok" = every letter present; "MISSING" = drawn as boxes on the console.
Usage: audit_font.py FONT  -> report; exit 1 when a language V7 claims to cover lacks a letter."""
import struct
import sys

data = open(sys.argv[1], "rb").read()
num = struct.unpack(">H", data[4:6])[0]
tables = {data[12 + 16 * i:16 + 16 * i].decode("latin-1"): struct.unpack(">II", data[20 + 16 * i:28 + 16 * i])
          for i in range(num)}
off, _ = tables["cmap"]
cmap = set()
n = struct.unpack(">H", data[off + 2:off + 4])[0]
for i in range(n):
    pid, eid, sub = struct.unpack(">HHI", data[off + 4 + 8 * i:off + 12 + 8 * i])
    t = off + sub
    fmt = struct.unpack(">H", data[t:t + 2])[0]
    if fmt == 4:
        segx2 = struct.unpack(">H", data[t + 6:t + 8])[0]
        seg = segx2 // 2
        ends = struct.unpack(">%dH" % seg, data[t + 14:t + 14 + segx2])
        starts = struct.unpack(">%dH" % seg, data[t + 16 + segx2:t + 16 + 2 * segx2])
        deltas = struct.unpack(">%dh" % seg, data[t + 16 + 2 * segx2:t + 16 + 3 * segx2])
        ro_at = t + 16 + 3 * segx2
        ros = struct.unpack(">%dH" % seg, data[ro_at:ro_at + segx2])
        for k in range(seg):
            for c in range(starts[k], ends[k] + 1):
                if c == 0xFFFF:
                    continue
                if ros[k] == 0:
                    g = (c + deltas[k]) & 0xFFFF
                else:
                    a = ro_at + 2 * k + ros[k] + 2 * (c - starts[k])
                    g = struct.unpack(">H", data[a:a + 2])[0]
                    g = (g + deltas[k]) & 0xFFFF if g else 0
                if g:
                    cmap.add(c)
    elif fmt == 12:
        groups = struct.unpack(">I", data[t + 12:t + 16])[0]
        for k in range(groups):
            s, e, _g = struct.unpack(">III", data[t + 16 + 12 * k:t + 28 + 12 * k])
            cmap.update(range(s, e + 1))

# (language, letters, covered by design?) - the menu languages first, then common subtitle languages
LANGS = [
    ("English", "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,!?'\"-…–—‘’“”♪", True),
    ("Türkçe", "çÇğĞıİöÖşŞüÜâÂ", True), ("Español", "ñÑáéíóúüÁÉÍÓÚ¿¡", True),
    ("Français", "éèêëàâçîïôœŒùûüÿ«»", True), ("Deutsch", "äÄöÖüÜßẞ„“", True),
    ("Português", "ãõáâêóôçÃÕÁÂÊÓÔÇ", True), ("Русский", "абвгдеёжзийклмнопрстуфхцчшщъыьэюяЁЖЩЪЫЭЮЯ", True),
    ("Polski", "ąćęłńóśźżĄĆĘŁŃÓŚŹŻ", True), ("Čeština", "čďěňřšťůžČĎĚŇŘŠŤŮŽ", True),
    ("Română", "ăâîșțşţĂÂÎȘȚ", True), ("Magyar", "őűŐŰ", True), ("Hrvatski / Srpski", "čćđšžČĆĐŠŽ", True),
    ("Српски", "ђјљњћџЂЈЉЊЋЏ", True), ("Українська", "ґєіїҐЄІЇ", True), ("Ελληνικά", "αβγδεζηθικλμνξοπρσςτυφχψωάέήίόύώΆΈΉΊΌΎΏ", True),
    ("Tiếng Việt", "ăâđêôơưĂÂĐÊÔƠƯạảấầẩẫậắằẳẵặẹẻẽếềểễệỉịọỏốồổỗộớờởỡợụủứừửữựỳỵỷỹ", True),
    ("Lietuvių / Latviešu / Eesti", "ąčęėįšųūžāēģīķļņõ", True), ("Azərbaycan", "əƏ", True),
    ("العربية", "ابتثجحخدذرزسشصضطظعغفقكلمنهويءآأإؤئة", True), ("فارسی", "پچژگکی", True),
    ("اردو (U+06C1 / U+06D2 / U+06D3: known gap, third_party/fonts-subtitles/README.md)", "ٹڈڑںہےۓھ", False), ("עברית", "אבגדהוזחטיכלמנסעפצקרשתךםןףץ", True),
    ("中文", "的一是不了人我在有他这中大来上国个到说们为子和你地出道也时年", False),
    ("日本語", "あいうえおかきくけこアイウエオカキクケコ日本語", False), ("한국어", "가나다라마바사아자차카타파하", False),
    ("ไทย", "กขคงจฉชซญดตถทนบปผพฟมยรลวศษสหอ", False), ("हिन्दी", "अआइईउऊएऐओऔकखगघचछजझटठडढणतथदधनपफबभमयरलवशषसह", False),
    ("বাংলা", "অআইঈউঊএঐওঔকখগঘ", False),
]
fails = 0
for name, letters, claimed in LANGS:
    missing = [c for c in letters if ord(c) not in cmap]
    if not missing:
        print(f"ok       {name}: {len(letters)} letters")
    else:
        tag = "FAIL" if claimed else "MISSING"
        if claimed:
            fails += 1
        print(f"{tag:8} {name}: {len(missing)} of {len(letters)} absent: {''.join(missing[:20])}")
print(f"{len(cmap)} code points in the font; {fails} failure(s) among the covered languages")
sys.exit(1 if fails else 0)

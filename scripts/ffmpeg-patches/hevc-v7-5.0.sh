#!/usr/bin/env bash
# NATIVE4 (opt-in: scripts/build-ffmpeg-tls.sh --hevc-v7): the software HEVC decoder on the console's Jaguar cores (AVX,
# no AVX2), bit-exact. Run in the FFmpeg source folder, after hevc-speed-5.0.sh.
#   1 hevc_mc_v7.c       10-bit motion compensation of blocks 16 to 64 wide, row by row over the whole width; FFmpeg's
#                        SSE4 functions walk through a block once for every 8 columns (tests/ffmpeg-hevc/mc_check.c: every
#                        width, height, position and case gives FFmpeg's own result)
#   2 hevc-5.0.profdata  how often the decoder's branches are taken in V7's 4K films (clang's profile): the compiler
#                        lays the HEVC files out by it. Only speed depends on it; the HEVC objects only.
# Measured on the PC with the console's instruction sets, one thread: 4.0 to 4.6 % less processor time.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/hevc-v7-5.0"
cp "$here/hevc_mc_v7.c" libavcodec/x86/
cp "$here/hevc-5.0.profdata" hevc-5.0.profdata
python3 - <<'PY'
import sys
def change(path, old, new):
    s = open(path).read()
    if s.count(old) != 1:
        sys.exit(f"{path}: not the expected source ({s.count(old)} places)")
    open(path, "w").write(s.replace(old, new))
change("libavcodec/x86/Makefile", "x86/hevcdsp_init.o\n", "x86/hevcdsp_init.o x86/hevc_mc_v7.o\n")
change("libavcodec/x86/hevcdsp.h", "#endif // AVCODEC_X86_HEVCDSP_H",
       "/* V7 Player: row-by-row motion compensation for AVX without AVX2 (hevc_mc_v7.c) */\n"
       "void ff_hevc_mc_v7_init(HEVCDSPContext *c, int bit_depth, int cpu_flags);\n\n#endif // AVCODEC_X86_HEVCDSP_H")
p = "libavcodec/x86/hevcdsp_init.c"
s = open(p).read()
end = s.rindex("}")
assert "void ff_hevc_dsp_init_x86" in s and s[end:].strip() == "}"
open(p, "w").write(s[:end] + "    ff_hevc_mc_v7_init(c, bit_depth, cpu_flags);\n}\n")
with open("libavcodec/Makefile", "a") as m:
    m.write("\n# V7 Player: the HEVC decoder's C files are compiled with its profile\n"
            "libavcodec/hevc%.o libavcodec/x86/hevc%.o: CFLAGS += -fprofile-instr-use=$(SRC_PATH)/hevc-5.0.profdata "
            "-Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date\n")
PY
echo "FFmpeg: V7's HEVC motion compensation and profile applied"

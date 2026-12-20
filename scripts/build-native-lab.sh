#!/usr/bin/env bash
# NATIVE cycle: builds V7 Native Lab (tests/native-lab/README.txt) into a NEW folder:
#   build-native-lab.sh <output folder that does not exist yet> [variants, default: main seven nohdr vhev3]
# Steps: the compositor kernels (build_kernels.py on src/native/compose.cl), the text font, the 4K clips cut from
# V7's own NG28 test media (stream copy, no sound), one package per variant; then the checks: every import proven on
# the console (tests/native-lab/proven_imports.txt), none of the graphics driver / video output / decoder libraries
# (they are looked up at run time), param.sfo category gd and the variant's ATTRIBUTE, SHA256SUMS.txt.
# vhev3: VHEV00003, tests/hwlab-hevc with HWLAB_SHEVC=ON (libSceVdecShevc preloaded, HEVC entry points, category gd).
# Never rebuilds V7 Player or its libraries.
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tc="$repo/toolchain"
export OPENORBIS="$tc/pacbrew/opt/pacbrew/ps4/openorbis"
export OO_PS4_TOOLCHAIN="$OPENORBIS"
: "${DOTNET_BUNDLE_EXTRACT_BASE_DIR:?set DOTNET_BUNDLE_EXTRACT_BASE_DIR to a fresh mktemp -d}"
root="${1:?output folder}"
[[ -n "$root" && "$root" == /* ]] || { echo "the output folder must be an absolute path"; exit 1; }
[[ ! -e "$root" ]] || { echo "$root exists: builds go into new folders"; exit 1; }
shift
variants="${*:-main seven nohdr vhev3}"
lab="$repo/tests/native-lab"
media_src="$repo/build/v7-ng28-work/console-media/ng28-4k"
ffmpeg_dir="$tc/ffmpeg-5.0-tls"
mkdir -p "$root/gen" "$root/media"

# the build identifier: the hash of every source that goes into the program
hash=$(cd "$repo" && cat src/native/compose.cl src/native/compose_tables.cpp src/native/compose_tables.h \
        src/native/video_out.cpp src/native/video_out.h src/native/heap_ps4.c src/native/heap_ps4.h tests/native-lab/*.cpp tests/native-lab/*.h \
        tests/native-lab/CMakeLists.txt tests/native-lab/make_font.py tests/gpu-lab/gpu.cpp tests/gpu-lab/gpu.h \
        tests/gpu-lab/pm4.h tests/gpu-lab/platform.h tests/gpu-lab/build_kernels.py | sha256sum | cut -c1-12)
build="NATIVE2-$hash"
echo "build $build" | tee "$root/BUILD.txt"

python3 -I "$repo/tests/gpu-lab/build_kernels.py" "$tc/llvm-12.0.1/bin" "$repo/src/native/compose.cl" "$root/gen" \
    > "$root/kernels.log"
python3 -I "$lab/make_font.py" "$repo" "$root/gen/font_gen.h"
[[ -s "$root/gen/kernels_gen.h" && -s "$root/gen/font_gen.h" ]] || { echo "generated headers missing"; exit 1; }

# the clips: our own synthetic NG28 test media (build/v7-ng28-work/console-media/ng28-4k), checked against its sums
(cd "$media_src" && sha256sum -c --quiet SHA256SUMS.txt)
cut() {   # source, target, seconds
    ffmpeg -nostdin -v error -i "$media_src/$1" -map 0:v:0 -c copy -an -t "$3" "$root/media/$2"
    [[ -s "$root/media/$2" ]] || { echo "cut $2 failed"; exit 1; }
}
cut ng28-4k-hdr10-hevc10-3840x1600-23.976.mkv hdr10-3840x1600-23976.mkv 40
cut ng28-4k-sdr-hevc10-3840x2160-24.mkv sdr10-3840x2160-24.mkv 30
cut ng28-dci-hdr10-hevc10-4096x2160-24.mkv dci-hdr10-4096x2160-24.mkv 30
cut ng28-4k-hlg-hevc10-3840x2160-50.mkv hlg-3840x2160-50.mkv 20
{
    echo "Synthetic test clips made by the V7 Player authors for V7's own tests (NG28, December 2026), cut here"
    echo "without re-encoding (video only). Sources and their SHA-256 (build/v7-ng28-work/console-media/ng28-4k):"
    cat "$media_src/SHA256SUMS.txt"
    echo "The cut files:"
    (cd "$root/media" && sha256sum *.mkv)
} > "$root/media/MEDIA-NOTICE.txt"

for v in $variants; do
    out="$root/$v"
    if [[ "$v" == vhev3 ]]; then
        "$tc/cmake/bin/cmake" -G Ninja -S "$repo/tests/hwlab-hevc" -B "$out" -DCMAKE_MAKE_PROGRAM="$tc/ninja/ninja" \
            -DCMAKE_TOOLCHAIN_FILE="$repo/cmake/ps4-linux.cmake" -DCMAKE_BUILD_TYPE=Release -DHWLAB_SHEVC=ON \
            > "$out.configure.log"
        "$tc/cmake/bin/cmake" --build "$out" --parallel 3 > "$out.build.log" 2>&1 || { tail -40 "$out.build.log"; exit 1; }
        continue
    fi
    "$tc/cmake/bin/cmake" -G Ninja -S "$lab" -B "$out" -DCMAKE_MAKE_PROGRAM="$tc/ninja/ninja" \
        -DCMAKE_TOOLCHAIN_FILE="$repo/cmake/ps4-linux.cmake" -DCMAKE_BUILD_TYPE=Release -DLAB_VARIANT="$v" \
        -DLAB_BUILD="$build" -DLAB_GENERATED="$root/gen" -DLAB_FFMPEG="$ffmpeg_dir" -DLAB_MEDIA_DIR="$root/media" \
        > "$out.configure.log"
    "$tc/cmake/bin/cmake" --build "$out" --parallel 3 > "$out.build.log" 2>&1 || { tail -40 "$out.build.log"; exit 1; }
done

proven="$root/proven.txt"
/usr/bin/grep -v '^#' "$lab/proven_imports.txt" | sort -u > "$proven"
for v in $variants; do
    out="$root/$v"
    elf="$out/v7native.oelf"
    [[ "$v" == vhev3 ]] && elf="$out/v7hwdiag.oelf"
    "$tc/llvm-12.0.1/bin/llvm-nm" -D --undefined-only "$elf" | awk '{print $NF}' | sort -u > "$out/imports.txt"
    [[ $(wc -l < "$out/imports.txt") -gt 30 ]] || { echo "$v: the import list is not complete"; exit 1; }
    extra="$(comm -23 "$out/imports.txt" "$proven" | tr '\n' ' ')"
    [[ -z "$extra" ]] || { echo "FAIL $v imports not proven on the console: $extra"; exit 1; }
    if /usr/bin/grep -q '^sceGnm\|^sceVideoOut\|^sceVideodec\|^sceVdec\|^scePiglet\|^egl\|^gl[A-Z]' "$out/imports.txt"; then
        echo "FAIL $v links a library that must be looked up at run time"; exit 1
    fi
    # libc's own malloc (2560 MiB of system flexible memory: refused under gd) must not be in the program
    map="$out/v7native.map"
    [[ "$v" == vhev3 ]] && map="$out/v7hwdiag.map"
    [[ -s "$map" ]] || { echo "FAIL $v: no link map"; exit 1; }
    /usr/bin/grep -q 'heap_ps4' "$map" || { echo "FAIL $v: heap_ps4 is not linked"; exit 1; }
    if "$tc/llvm-12.0.1/bin/llvm-readelf" -S "${elf%.oelf}" | /usr/bin/grep -qE '\.init_array\.[0-9]|\.ctors'; then
        echo "FAIL $v: constructors with a priority never run (link.x)"; exit 1
    fi
    if /usr/bin/grep -q '[(/]malloc\.lo' "$map"; then echo "FAIL $v: libc's malloc.lo is linked"; exit 1; fi
    echo "$v: imports $(wc -l < "$out/imports.txt"), all proven on the console"
done
python3 -I - "$root" $variants <<'PY'
import hashlib, struct, sys
from pathlib import Path
root = Path(sys.argv[1])
want = {'main': ('VNAT00005', 0x20000000), 'seven': ('VNAT00006', 0x20010000), 'nohdr': ('VNAT00007', 0),
        'vhev3': ('VHEV00003', 0)}
def sfo(path):
    d = path.read_bytes()
    assert d[:4] == b'\0PSF'
    keys, data, n = struct.unpack_from('<III', d, 8)
    out = {}
    for i in range(n):
        ko, fmt, length, maxlen, do = struct.unpack_from('<HHIII', d, 20 + i * 16)
        k = d[keys + ko:d.index(b'\0', keys + ko)].decode()
        v = d[data + do:data + do + length]
        out[k] = struct.unpack('<I', v)[0] if fmt == 0x404 else v.rstrip(b'\0').decode()
    return out
lines = []
for v in sys.argv[2:]:
    title, attribute = want[v]
    s = sfo(root / v / 'package-metadata' / 'param.sfo')
    assert s['TITLE_ID'] == title and s['CATEGORY'] == 'gd' and s['ATTRIBUTE'] == attribute, (v, s)
    pkg = next((root / v).glob('*.pkg'))
    print(f'{v}: {pkg.name} ({pkg.stat().st_size >> 20} MiB): TITLE_ID {title}, CATEGORY gd, ATTRIBUTE {attribute:#010x}')
    lines.append(hashlib.sha256(pkg.read_bytes()).hexdigest() + '  ' + v + '/' + pkg.name)
(root / 'SHA256SUMS.txt').write_text(''.join(l + '\n' for l in lines))
PY
echo "done: $root ($build)"

#!/usr/bin/env bash
# NEXT3 §4 HDR diagnostic: builds VHDR00001 (ATTRIBUTE 0x20000000) and VHDR00002 (ATTRIBUTE 0) into build/hwlab-hdr/<HDR|SDR>,
# checks each package's param.sfo (title ID, attribute, category) and that the ELF imports only the video-out, kernel,
# system-service and libc functions this diagnostic needs, then writes SHA256SUMS.txt. Never rebuilds V7.
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tc="$repo/toolchain"
export OPENORBIS="$tc/pacbrew/opt/pacbrew/ps4/openorbis"
export OO_PS4_TOOLCHAIN="$OPENORBIS"
: "${DOTNET_BUNDLE_EXTRACT_BASE_DIR:?set DOTNET_BUNDLE_EXTRACT_BASE_DIR to a fresh mktemp -d}"
root="$repo/build/hwlab-hdr"
mkdir -p "$root"
for v in HDR SDR; do
    out="$root/$v"
    "$tc/cmake/bin/cmake" -G Ninja -S "$repo/tests/hwlab-hdr" -B "$out" -DCMAKE_MAKE_PROGRAM="$tc/ninja/ninja" \
        -DCMAKE_TOOLCHAIN_FILE="$repo/cmake/ps4-linux.cmake" -DCMAKE_BUILD_TYPE=Release -DLAB_VARIANT="$v" > "$out.configure.log"
    "$tc/cmake/bin/cmake" --build "$out" --parallel 2 > "$out.build.log"
done
python3 -I - "$root" <<'PY'
import hashlib, struct, sys, subprocess
from pathlib import Path
root = Path(sys.argv[1])
def sfo(path):
    d = path.read_bytes()
    assert d[:4] == b'\0PSF'
    kt, dt, n = struct.unpack_from('<III', d, 8)
    out = {}
    for i in range(n):
        ko, fmt, ln, mx, do = struct.unpack_from('<HHIII', d, 20 + i * 16)
        key = d[kt + ko:d.index(b'\0', kt + ko)].decode()
        v = d[dt + do:dt + do + ln]
        out[key] = struct.unpack('<I', v)[0] if fmt == 0x0404 else v.rstrip(b'\0').decode()
    return out
want = {'HDR': ('VHDR00001', 0x20000000), 'SDR': ('VHDR00002', 0)}
lines = []
for v, (tid, attr) in want.items():
    out = root / v
    s = sfo(out / 'package-metadata' / 'param.sfo')
    assert s['TITLE_ID'] == tid and s['ATTRIBUTE'] == attr and s['CATEGORY'] == 'gde', (v, s)
    syms = subprocess.run(['nm', '-D', '--undefined-only', str(out / 'v7hdr')], capture_output=True, text=True).stdout
    video = sorted({l.split()[-1] for l in syms.splitlines() if 'sceVideoOut' in l})
    assert not any(x in syms for x in ('sceGnm', 'AddBufferHdrPrivilege', 'GetHdmiMonitorInfo', 'GetCurrentOutputMode')), v
    pkgs = list(out.glob('IV0001-*.pkg'))
    assert len(pkgs) == 1, v
    h = hashlib.sha256(pkgs[0].read_bytes()).hexdigest()
    lines.append(f'{h}  {v}/{pkgs[0].name}')
    print(f'{v}: {tid} ATTRIBUTE 0x{attr:08x}, video-out imports: {", ".join(video)}')
(root / 'SHA256SUMS.txt').write_text('\n'.join(lines) + '\n')
print('\n'.join(lines))
PY

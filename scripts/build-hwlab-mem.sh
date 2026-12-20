#!/usr/bin/env bash
# NEXT2 Hardware Lab, memory profiles: builds the four packages (tests/hwlab-mem/README.txt) into build/hwlab-mem/<A-D>,
# checks each ELF's process parameter (C must carry the flexible request, A / B / D must not) and each package's
# param.sfo (category), then writes SHA256SUMS.txt. Never rebuilds V7 or its libraries.
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tc="$repo/toolchain"
export OPENORBIS="$tc/pacbrew/opt/pacbrew/ps4/openorbis"
export OO_PS4_TOOLCHAIN="$OPENORBIS"
: "${DOTNET_BUNDLE_EXTRACT_BASE_DIR:?set DOTNET_BUNDLE_EXTRACT_BASE_DIR to a fresh mktemp -d}"
root="${HWLAB_OUT:-$repo/build/hwlab-mem}"   # NEXT3: HWLAB_OUT = a new folder (keeps NEXT2's builds)
mkdir -p "$root"
for p in ${LAB_PROFILES:-A B C D}; do
    out="$root/$p"
    "$tc/cmake/bin/cmake" -G Ninja -S "$repo/tests/hwlab-mem" -B "$out" -DCMAKE_MAKE_PROGRAM="$tc/ninja/ninja" \
        -DCMAKE_TOOLCHAIN_FILE="$repo/cmake/ps4-linux.cmake" -DCMAKE_BUILD_TYPE=Release -DLAB_PROFILE_ID="$p" > "$out.configure.log"
    "$tc/cmake/bin/cmake" --build "$out" --parallel 2 > "$out.build.log"
done
python3 -I - "$root" ${LAB_PROFILES:-A B C D} <<'PY'
import hashlib, struct, sys
from pathlib import Path
root = Path(sys.argv[1])
def section(elf, name):
    d = elf.read_bytes()
    shoff, = struct.unpack_from('<Q', d, 0x28); shentsize, shnum, shstrndx = struct.unpack_from('<HHH', d, 0x3a)
    sh = [struct.unpack_from('<IIQQQQIIQQ', d, shoff + i * shentsize) for i in range(shnum)]
    strtab = sh[shstrndx]
    names = {d[strtab[4] + s[0]:d.index(b'\0', strtab[4] + s[0])].decode(): s for s in sh}
    return d, names
lines = []
for p in sys.argv[2:]:
    out = root / p
    d, names = section(out / 'v7lab', '')
    pp = names['.data.sce_process_param']
    param = d[pp[4]:pp[4] + pp[5]]
    assert param[8:12] == b'ORBI', p
    # the kernel memory parameter's address (a relocation in a PIE: read it from .rela.dyn)
    rela = names['.rela.dyn']
    relocs = {}
    for i in range(rela[5] // 24):
        off, info, add = struct.unpack_from('<QQq', d, rela[4] + i * 24)
        relocs[off] = add
    mem_addr = relocs[pp[3] + 0x40]
    # file offset of an address (sections: addr -> offset)
    def at(addr):
        for s in names.values():
            if s[3] <= addr < s[3] + s[5] and s[1] != 8:
                return s[4] + addr - s[3]
        raise KeyError(hex(addr))
    mem_size, = struct.unpack_from('<Q', d, at(mem_addr))
    flex_ptr = relocs.get(mem_addr + 0x10)
    flex = struct.unpack_from('<Q', d, at(flex_ptr))[0] if flex_ptr else None
    want = p == 'C'
    assert (flex is not None) == want, f'{p}: flexible request {flex}'
    if want:
        assert flex == int(__import__("os").environ.get("LAB_FLEX_MIB", "256")) << 20, f"{p}: {flex}"   # NEXT4: 256 MiB
    sfo = (out / 'package-metadata' / 'param.sfo').read_bytes()
    cat = b'gde' if p == 'A' else b'gd'
    assert cat + b'\0' in sfo, p
    pkg = next(out.glob('*.pkg'))
    lines.append(f'{p}: {pkg.name}: process parameter ok (memory param size {mem_size:#x}, flexible request '
                 f'{(flex >> 20) if flex else "none"}{" MiB" if flex else ""}), category {cat.decode()}')
    lines.append(hashlib.sha256(pkg.read_bytes()).hexdigest() + '  ' + p + '/' + pkg.name)
(root / 'SHA256SUMS.txt').write_text(''.join(l + '\n' for l in lines if '  ' in l))
print('\n'.join(lines))
PY

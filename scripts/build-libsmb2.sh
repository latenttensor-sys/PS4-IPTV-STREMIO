#!/usr/bin/env bash
# libsmb2 6.3 (LGPL-2.1-or-later: compatible with V7 Player's GPL-3.0) for the SMB / NAS shares of Local Media
# (src/smb). SMB2 and SMB3 only: the library has no SMB1 at all. No Kerberos (NTLMSSP user / password or guest).
#   scripts/build-libsmb2.sh          -> toolchain/libsmb2-ps4   (OpenOrbis clang, the console)
#   scripts/build-libsmb2.sh --host   -> toolchain/libsmb2-host  (gcc, the PC tests; --san address for ASan)
# The tarball comes from https://github.com/sahlberg/libsmb2/archive/refs/tags/libsmb2-6.3.tar.gz (its SHA-256 below).
set -euo pipefail
export LC_ALL=C
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TAR="$ROOT/toolchain/downloads/libsmb2-6.3.tar.gz"
SHA=5011003fd091513f897e1ebbb8e1a40af634386df7199716348b7f77569a2790
CONFIG="$ROOT/scripts/libsmb2-ps4/config.h"
COMPAT="$ROOT/scripts/libsmb2-ps4/ps4_compat.h"
JOBS="${JOBS:-4}"
HOST=0; SAN=""
while [ $# -gt 0 ]; do
    case "$1" in
        --host) HOST=1 ;;
        --san) SAN="$2"; shift ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
    shift
done
if [ "$HOST" = 1 ]; then PREFIX="$ROOT/toolchain/libsmb2-host${SAN:+-$SAN}"; else PREFIX="$ROOT/toolchain/libsmb2-ps4"; fi
[ -f "$TAR" ] || { echo "missing $TAR" >&2; exit 1; }
echo "$SHA  $TAR" | sha256sum -c --quiet - || { echo "SHA-256 mismatch: $TAR" >&2; exit 1; }
WORK="$PREFIX/work"
rm -rf "$PREFIX"
mkdir -p "$WORK" "$PREFIX/lib" "$PREFIX/obj" "$PREFIX/include"
tar -xzf "$TAR" -C "$WORK"
SRC="$WORK/libsmb2-libsmb2-6.3"
cp "$CONFIG" "$SRC/lib/config.h"
mapfile -t SRCS < <(python3 -I - "$SRC/lib/CMakeLists.txt" <<'PY'
import re, sys
s = open(sys.argv[1]).read()
# the generic list (the last "set(SOURCES aes.c ...)" of the file: not the ESP / PS2 / Pico ones)
body = re.findall(r'set\(SOURCES (aes\.c.*?)\)', s, re.S)[-1]
for w in body.split():
    if w.endswith('.c'):
        print(w)
PY
)
if [ "$HOST" = 1 ]; then
    CC=(gcc); AR=(ar)
    SANF=(); [ -n "$SAN" ] && SANF=(-fsanitize="$SAN" -fno-omit-frame-pointer)
    FLAGS=(-std=gnu99 -O2 -g -fPIC "${SANF[@]}" -DHAVE_CONFIG_H "-D_U_=__attribute__((unused))" -D_GNU_SOURCE -I"$SRC/include" -I"$SRC/include/smb2" -I"$SRC/lib")
else
    OO="$ROOT/toolchain/pacbrew/opt/pacbrew/ps4/openorbis"
    LLVM="$ROOT/toolchain/llvm-12.0.1/bin"
    CC=("$LLVM/clang"); AR=("$LLVM/llvm-ar")
    FLAGS=(--target=x86_64-pc-freebsd12-elf "-fmacro-prefix-map=$SRC/=libsmb2/" -D__PS4__ -D__OPENORBIS__ -D__ORBIS__ -DPS4
           -DPS4_PLATFORM -DV7_SMB_FREEBSD -D__BSD_VISIBLE -D_BSD_SOURCE -fPIC -funwind-tables -isysroot "$OO"
           -isystem "$OO/include" -I"$OO/usr/include" -std=gnu99 -O2 -DHAVE_CONFIG_H "-D_U_=__attribute__((unused))"
           -include "$COMPAT" -I"$SRC/include" -I"$SRC/include/smb2" -I"$SRC/lib")
fi
echo "building ${#SRCS[@]} sources -> $PREFIX ($JOBS jobs)"
fail=0; pids=()
for s in "${SRCS[@]}"; do
    o="$PREFIX/obj/${s%.c}.o"
    "${CC[@]}" "${FLAGS[@]}" -c "$SRC/lib/$s" -o "$o" 2> "$o.log" &
    pids+=($!)
    if [ "${#pids[@]}" -ge "$JOBS" ]; then wait "${pids[0]}" || fail=$((fail + 1)); pids=("${pids[@]:1}"); fi
done
for p in "${pids[@]}"; do wait "$p" || fail=$((fail + 1)); done
if [ "$fail" != 0 ]; then
    for l in "$PREFIX"/obj/*.log; do /usr/bin/grep -l "error" "$l" || true; done | head >&2
    echo "FAILED: $fail sources" >&2
    exit 1
fi
"${AR[@]}" rcs "$PREFIX/lib/libsmb2.a" "$PREFIX"/obj/*.o
cp -r "$SRC/include/smb2" "$PREFIX/include/smb2"
cp "$SRC/COPYING" "$PREFIX/COPYING.libsmb2"
cp "$SRC/LICENCE-LGPL-2.1.txt" "$PREFIX/LICENCE-LGPL-2.1.txt"
warnings=$(cat "$PREFIX"/obj/*.log | /usr/bin/grep -c "warning:" || true)
cat "$PREFIX"/obj/*.log > "$PREFIX/build-warnings.log"
rm -rf "$WORK" "$PREFIX/obj"
{
    echo "libsmb2 6.3 $SHA"
    echo "config $(sha256sum "$CONFIG" | cut -d' ' -f1)"
    echo "compat $(sha256sum "$COMPAT" | cut -d' ' -f1)"
    echo "script $(sha256sum "$0" | cut -d' ' -f1)"
    echo "target $([ "$HOST" = 1 ] && echo "host${SAN:+-$SAN}" || echo ps4)"
} > "$PREFIX/STAMP"
echo "done: $PREFIX/lib/libsmb2.a ($(du -h "$PREFIX/lib/libsmb2.a" | cut -f1)), $warnings compiler warnings"

#!/usr/bin/env bash
# run_parts.sh <build folder of build-native-lab.sh> <simconsole> <new result folder> <part>...: runs the lab's real
# programs in parallel, every part with only its own steps (the journal marks the others as done). Parts:
#   core (nohdr's program, HDR display), play-hdr, play-sdr, cores, decode-6, decode-7 (main), seven, vhev3
# At most 3 at once. Result folders: <part>/sim.txt (the simulation), usb0/ (the lab's records).
set -euo pipefail
build="${1:?build}"; sim="${2:?simconsole}"; out="${3:?result folder}"; shift 3
[[ ! -e "$out" ]] || { echo "$out exists"; exit 1; }
mkdir -p "$out"
all="vo-cpu gpu-card gpu-compose refresh hdr play-hdr play-sdr cores decode-6 decode-7 old-heap vo-mode-probe sony-modules sony-activation sony-hevc-query vdecsw-query pg-steps pg-config-sdl pg-config-small pg-config-flex pg-egl"
part() {
    local p="$1" elf title args=() skip=1 rc=0
    local root="$out/$p"
    mkdir -p "$root/data/V7NAT" "$root/usb0"
    case "$p" in
        core) elf="$build/nohdr/v7native"; title=VNAT00007; skip=0 ;;
        seven) elf="$build/seven/v7native"; title=VNAT00006; skip=0; args=(--app0 "$build/seven/pkg_romfs") ;;
        vhev3) elf="$build/vhev3/v7hwdiag"; title=""; skip=0; args=(--app0 "$build/vhev3/pkg_romfs") ;;
        *) elf="$build/main/v7native"; title=VNAT00005; args=(--app0 "$build/main/pkg_romfs") ;;
    esac
    if [[ "$skip" == 1 ]]; then
        for s in $all; do
            [[ "$s" == "$p" ]] || printf 'BEGIN %s\nEND %s SKIP another part of the simulation\n' "$s" "$s"
        done > "$root/data/V7NAT/V7-NATIVE-$title-journal.txt"
    fi
    nice "$sim" "$elf" --root "$root" --category gd --shots --seconds "${SIM_SECONDS:-400}" "${args[@]}" > "$root/sim.txt" 2>&1 || rc=$?
    echo "$p: exit $rc: $(tail -1 "$root/sim.txt")"
}
running=0
for p in "$@"; do
    part "$p" &
    running=$((running + 1))
    if [[ "$running" -ge 3 ]]; then wait -n; running=$((running - 1)); fi
done
wait

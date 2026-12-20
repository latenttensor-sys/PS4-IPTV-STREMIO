#!/usr/bin/env bash
# SMB / NAS integration test (PC only): src/smb against a stock Samba 4.17 in Docker (tests/smb/Dockerfile).
#   tests/smb/run-smb-it.sh            builds libsmb2 for the PC when needed, the test image, starts two servers
#                                      (SMB2/3 on 127.0.0.1:14450, SMB1-only on 127.0.0.1:14451), runs, stops them
# The media folder (build/v7-next-work/smb-media) is made from the validation media (hard links) and a sparse file.
set -euo pipefail
export LC_ALL=C
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
out="${V7_TEST_OUT:-$repo/build/v7-next-work/smb-it}"
mkdir -p "$out"
[[ -f "$repo/toolchain/libsmb2-host/lib/libsmb2.a" ]] || nice bash "$repo/scripts/build-libsmb2.sh" --host
m="$repo/build/v7-next-work/smb-media"
v="$repo/build/v7-next-work/validation-media-audio"
mkdir -p "$m/media/Filmler/Çocuk Filmleri" "$m/media/Series/Show S01" "$m/public"
ln -f "$v/film/film-audio.mkv" "$m/media/Filmler/film-audio.mkv"
ln -f "$v/load-1080/film-1080.mkv" "$m/media/Filmler/film-1080.mkv"
cp "$v/film/film-audio.en.srt" "$m/media/Filmler/film-audio.en.srt"
echo "not media" > "$m/media/Filmler/Çocuk Filmleri/notes.txt"
echo "public share" > "$m/public/readme.txt"
python3 -I - "$m/media/Series/Show S01/big-5g.bin" <<'PY'
import os, sys
p = sys.argv[1]
size = 5 * 1024 ** 3 + 4096
if not os.path.exists(p) or os.path.getsize(p) != size:
    with open(p, 'wb') as f:
        f.truncate(size)
        for g in range(6):
            f.seek(g * 1024 ** 3 if g < 5 else size - 64)
            f.write(('V7MARK%02d' % g).encode() * 8)
PY
docker build -q -t v7-smb-test "$repo/tests/smb" > /dev/null
docker rm -f v7-smb-it v7-smb-it-nt1 > /dev/null 2>&1 || true
docker run -d --name v7-smb-it --cap-add NET_ADMIN -p 127.0.0.1:14450:445 -v "$m/media:/srv/media:ro" \
    -v "$m/public:/srv/public:ro" v7-smb-test > /dev/null
docker run -d --name v7-smb-it-nt1 -e V7_SMB1=1 -p 127.0.0.1:14451:445 -v "$m/media:/srv/media:ro" \
    -v "$m/public:/srv/public:ro" v7-smb-test > /dev/null
trap 'docker rm -f v7-smb-it v7-smb-it-nt1 > /dev/null 2>&1 || true' EXIT
s="$repo/src"
lib="$repo/toolchain/libsmb2-host"
g++ -std=c++17 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -Wno-missing-field-initializers -pthread \
    ${SANITIZE:-} -I "$s" -I "$repo/tests/host" -I "$lib/include" -I "$repo/toolchain/pacbrew/opt/pacbrew/ps4/openorbis/usr/include" \
    -o "$out/smb_it" "$repo/tests/host/test_main.cpp" "$repo/tests/smb/smb_it.cpp" "$s/smb/smb_share.cpp" \
    "$s/smb/smb_client.cpp" "$s/smb/smb_reader.cpp" "$s/smb/mpv_bridge.cpp" "$s/platform/clock.cpp" \
    "$s/platform/log.cpp" "$s/platform/redact.cpp" "$s/platform/fs.cpp" "$s/i18n/i18n.cpp" "$s/i18n/strings_en.cpp" \
    "$s/i18n/strings_tr.cpp" "$s/i18n/strings_es.cpp" "$s/i18n/strings_fr.cpp" "$s/i18n/strings_de.cpp" "$s/i18n/strings_pt.cpp" \
    "$s/i18n/strings_ru.cpp" "$s/core/utf8.cpp" "$s/media/network_media.cpp" "$s/media/local_media.cpp" \
    "$s/player/subtitle_files.cpp" "$s/player/tracks.cpp" "$lib/lib/libsmb2.a"
for _ in $(seq 50); do
    smbclient -p 14450 -U v7user%v7-test-pass -L //127.0.0.1 > /dev/null 2>&1 && break
    sleep 0.2
done
cd "$repo"
export PS4IPTV_TEST_TMP="$out/tmp"
mkdir -p "$PS4IPTV_TEST_TMP"
V7_SMB_CONTAINER=v7-smb-it V7_SMB_MEDIA="$m/media" "$out/smb_it"

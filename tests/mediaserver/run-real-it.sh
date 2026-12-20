#!/usr/bin/env bash
# next cycle P8 (§16): the app's Jellyfin / Emby client against the real servers' official Docker images.
# run-real-it.sh [jellyfin|emby|both]   (images: jellyfin/jellyfin:latest, emby/embyserver:latest, pulled beforehand)
# Each server starts empty (no volume: nothing kept), on 127.0.0.1 only, with one Movies library of a test film from
# the validation media (hard links) and every internet metadata fetcher off. The containers are removed afterwards.
set -euo pipefail
repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
out="${V7_TEST_OUT:-$repo/build/v7-next-work/mediaserver-it}"
which="${1:-both}"
mkdir -p "$out"
v="$repo/build/v7-next-work/smb-media/media/Filmler"
m="$repo/build/v7-next-work/mediaserver-media"
mkdir -p "$m/movies/Test Film (2020)"
ln -f "$v/film-audio.mkv" "$m/movies/Test Film (2020)/Test Film (2020).mkv"
cp "$v/film-audio.en.srt" "$m/movies/Test Film (2020)/Test Film (2020).en.srt"

s="$repo/src"
inc="$out/curl-include"
mkdir -p "$inc"
ln -sfn "$repo/toolchain/pacbrew/opt/pacbrew/ps4/openorbis/usr/include/curl" "$inc/curl"
libcurl="$(ls /usr/lib/x86_64-linux-gnu/libcurl.so.4 /usr/lib64/libcurl.so.4 2>/dev/null | head -1 || true)"
[[ -n "$libcurl" ]] || { echo "libcurl.so.4 not found" >&2; exit 1; }
g++ -std=c++17 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -Wno-missing-field-initializers -pthread \
    -I "$s" -I "$inc" -I "$repo/tests/host" -o "$out/real_it" "$repo/tests/host/test_main.cpp" "$repo/tests/mediaserver/real_it.cpp" \
    "$s/app/mediabrowser_service.cpp" "$s/iptv/mediabrowser.cpp" "$s/iptv/catalog.cpp" "$s/iptv/search_index.cpp" \
    "$s/iptv/xtream.cpp" "$s/network/http.cpp" "$s/network/http_policy.cpp" "$s/network/jobs.cpp" \
    "$s/storage/catalog_cache.cpp" "$s/platform/fs.cpp" "$s/platform/log.cpp" "$s/platform/redact.cpp" \
    "$s/platform/clock.cpp" "$s/core/json.cpp" "$s/core/utf8.cpp" "$s/core/url.cpp" "$s/core/hash.cpp" \
    "$s/i18n/i18n.cpp" "$s/i18n/strings_en.cpp" "$s/i18n/strings_tr.cpp" "$s/i18n/strings_es.cpp" "$s/i18n/strings_fr.cpp" \
    "$s/i18n/strings_de.cpp" "$s/i18n/strings_pt.cpp" "$s/i18n/strings_ru.cpp" "$libcurl"

rc=0
run() {   # kind image port
    local kind=$1 image=$2 port=$3 name="v7-real-$1"
    docker rm -f "$name" > /dev/null 2>&1 || true
    docker run -d --name "$name" -p "127.0.0.1:$port:8096" -v "$m:/media:ro" "$image" > /dev/null
    trap 'docker rm -f v7-real-jellyfin v7-real-emby > /dev/null 2>&1 || true' EXIT
    local base="http://127.0.0.1:$port"
    python3 -I "$repo/tests/mediaserver/setup_server.py" "$base" v7admin "V7-real-pass-1" "$out/$kind.json"
    local film
    film="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["film"])' "$out/$kind.json")"
    rm -rf "$out/tmp-$kind" "$out/logs-$kind"
    mkdir -p "$out/tmp-$kind" "$out/logs-$kind"
    PS4IPTV_TEST_TMP="$out/tmp-$kind" PS4IPTV_TEST_LOG="$out/logs-$kind" PS4IPTV_REAL_SERVER="$base" PS4IPTV_REAL_KIND="$kind" \
        PS4IPTV_REAL_USER=v7admin PS4IPTV_REAL_PASS="V7-real-pass-1" PS4IPTV_REAL_FILM="$film" \
        PS4IPTV_REAL_FILE="$m/movies/Test Film (2020)/Test Film (2020).mkv" \
        PS4IPTV_REAL_SUB="$m/movies/Test Film (2020)/Test Film (2020).en.srt" "$out/real_it" || rc=1
    docker logs "$name" > "$out/$kind-server.log" 2>&1 || true
    docker rm -f "$name" > /dev/null
}
[[ "$which" == jellyfin || "$which" == both ]] && run jellyfin jellyfin/jellyfin:latest 18096
[[ "$which" == emby || "$which" == both ]] && run emby emby/embyserver:latest 18097
exit $rc

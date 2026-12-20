#!/bin/bash
# same.sh <build a> <build b> <pictures>: every decoded picture of the 4K films compared by its MD5; an empty list is a failure
# (SAME_MEDIA: the folder of the 4K test films; default: build/v7-ng28-work/console-media/ng28-4k in this repository)
M="${SAME_MEDIA:-$(cd "$(dirname "$0")/../.." && pwd)/build/v7-ng28-work/console-media/ng28-4k}"; F="sse+sse2+sse3+ssse3+sse4.1+sse4.2+avx+mmx+mmxext"; O=$(mktemp -d ./same.XXXX)
for f in ng28-4k-hdr10-hevc10-3840x1600-23.976 ng28-4k-hlg-hevc10-3840x2160-50 ng28-4k-sdr-hevc10-3840x2160-24 ng28-dci-hdr10-hevc10-4096x2160-24; do
 for b in $1 $2; do ./$b/ffmpeg -nostdin -v fatal -cpuflags $F -threads 2 -i $M/$f.mkv -map 0:v -frames:v $3 -f framemd5 file:$O/$b.$f.txt & done; wait
 n=$(/usr/bin/grep -vc "^#" $O/$1.$f.txt); m=$(/usr/bin/grep -vc "^#" $O/$2.$f.txt)
 if [[ $n -ge $3 && $n == "$m" ]] && cmp -s $O/$1.$f.txt $O/$2.$f.txt; then echo "SAME $n pictures $f"; else echo "DIFFERENT OR EMPTY ($n, $m) $f"; fi
done

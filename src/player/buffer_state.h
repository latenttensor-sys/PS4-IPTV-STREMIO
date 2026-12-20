// Next cycle §8.3: what mpv has buffered, as mpv itself reports it (the demuxer-cache-state property), and the parts
// of the progress bar it covers.
//
// mpv 0.34.1 (player/command.c, mp_property_demuxer_cache_state): seekable-ranges = the stretches of packets held in
// the demuxer cache (mpv seeks inside them without reading the source again: cache=yes makes the cache seekable),
// cache-end, reader-pts, cache-duration (seconds ahead of the reader), fw-bytes (bytes ahead), raw-input-rate (bytes
// a second read from the source, over mpv's last second), underrun, idle (the cache is full or at the end), eof,
// eof-cached. Nothing here is estimated: a range is shown only where mpv holds the packets. Host-testable; the
// mpv_node reading is in buffer_state.cpp.

#ifndef PS4IPTV_PLAYER_BUFFER_STATE_H
#define PS4IPTV_PLAYER_BUFFER_STATE_H

#include <cstdint>
#include <vector>

struct mpv_node;

namespace bufferstate {

    struct Range {
        double start = 0, end = 0;
    };

    struct CacheState {
        bool known = false;           // mpv answered (a stream with a demuxer)
        std::vector<Range> ranges;    // seekable-ranges, as mpv gives them
        double cacheEnd = -1;         // -1: not given
        double readerPts = -1;
        double cacheDuration = -1;    // seconds ahead of the reader
        int64_t fwBytes = 0, totalBytes = 0;
        int64_t inputRate = 0;        // bytes / s (0: not given: nothing read in the last second)
        bool underrun = false, idle = false, eof = false, eofCached = false, bofCached = false;
    };

    // the property's node (MPV_FORMAT_NODE_MAP); false: not a map (nothing changed in out)
    bool fromNode(const mpv_node &node, CacheState &out);

    constexpr int MAX_BAR_RANGES = 8;

    // The stretches of the bar to mark as buffered, as fractions 0..1 of the duration: sorted, joined where they touch
    // (gaps under `joinSeconds`), cut to the duration, at most MAX_BAR_RANGES (the smallest gaps joined first is not
    // done: the ranges nearest the position are kept). Nothing for an unknown duration (live) or an unknown state.
    std::vector<Range> barRanges(const CacheState &s, double duration, double position, double joinSeconds = 0.5);

    // seconds buffered from `position` on: the end of the range that holds it (tolerance: a picture or two, as the
    // reader is a little ahead of what is shown), 0 when none does
    double aheadOf(const CacheState &s, double position, double tolerance = 0.25);
}

#endif // PS4IPTV_PLAYER_BUFFER_STATE_H

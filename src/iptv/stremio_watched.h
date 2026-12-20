// NATIVE6: a series' watched episodes in the Stremio account (LibraryItem.state.watched), as stremio-core keeps them
// (stremio-watched-bitfield, Stremio/stremio-core development branch, read 2026-12-19).
//
// The field is "<anchor video id>:<anchor length>:<bits>". <bits> is the standard base64 (with padding) of the zlib
// stream of the bit bytes; bit i is byte i / 8, bit i % 8 (the lowest first), true = video i watched. The positions are
// those of the series' videos ordered by season, then episode, then release time (a value that is missing sorts
// first); the anchor is the last watched video and its 1-based position when it was written. Read against a newer
// list of videos (an episode added), the bits move by the anchor's change of place: offset = anchor length - the
// anchor's new index - 1, new bit i = old bit i + offset; an anchor that is no longer listed: nothing watched. A video
// id the list does not hold is ignored. An anchor id may itself contain ':' (the last two parts are length and bits).
//
// Pure (host-tested, tests/host/test_stremio_watched.cpp). Never logs an id.

#ifndef PS4IPTV_IPTV_STREMIO_WATCHED_H
#define PS4IPTV_IPTV_STREMIO_WATCHED_H

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "models.h"

namespace stremiowatched {

    // a video's place in stremio-core's order; a missing value is the smallest
    struct VideoKey {
        std::string id;
        int64_t season = std::numeric_limits<int64_t>::min();
        int64_t episode = std::numeric_limits<int64_t>::min();
        int64_t releasedMs = std::numeric_limits<int64_t>::min();
    };

    // the ids in stremio-core's order (season, episode, release; stable otherwise)
    std::vector<std::string> orderedIds(std::vector<VideoKey> videos);

    // a Stremio series' video ids (stremio::parseSeriesMeta) in that order: the positions of its watched episodes
    std::vector<std::string> watchedOrder(const iptv::SeriesInfo &info);

    std::string base64Encode(const std::string &bytes);
    bool base64Decode(const std::string &text, std::string &bytes);   // false: not standard base64

    class Bitfield {

    public:

        // nothing watched
        explicit Bitfield(std::vector<std::string> videoIds = {});

        // the account's field read against `videoIds` (stremio-core construct_and_resize). false: the field is
        // unreadable (then nothing is watched; the caller keeps the account's field untouched)
        static bool read(const std::string &field, std::vector<std::string> videoIds, Bitfield &out);

        bool watched(const std::string &videoId) const;

        // false: the id is not in the list (nothing changed)
        bool set(const std::string &videoId, bool watched);

        size_t size() const { return ids.size(); }

        size_t count() const;   // watched videos

        // the field as stremio-core writes it ("undefined:1:..." when the list is empty)
        std::string text() const;

        const std::vector<std::string> &videoIds() const { return ids; }

    private:

        int position(const std::string &videoId) const;   // the first index of the id, -1 when none
        bool bit(size_t i) const;
        void setBit(size_t i, bool on);

        std::vector<std::string> ids;
        std::vector<uint8_t> bytes;
    };

    // zlib (RFC 1950) at level 6, and back (at most maxOutput bytes)
    bool compress(const std::string &in, std::string &out);
    bool uncompress(const std::string &in, std::string &out, size_t maxOutput);
}

#endif // PS4IPTV_IPTV_STREMIO_WATCHED_H

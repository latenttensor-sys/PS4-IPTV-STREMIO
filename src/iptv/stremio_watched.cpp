// NATIVE6: see stremio_watched.h

#include "stremio_watched.h"

#include <algorithm>
#include <cstring>

#include <zlib.h>

#include "stremio_api.h"

namespace stremiowatched {

    namespace {
        const char *ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        constexpr size_t MAX_VIDEOS = 1u << 20;   // a damaged field can not ask for more than this
        constexpr size_t MAX_BYTES = MAX_VIDEOS / 8;

        int value(char c) {
            if (c >= 'A' && c <= 'Z') return c - 'A';
            if (c >= 'a' && c <= 'z') return c - 'a' + 26;
            if (c >= '0' && c <= '9') return c - '0' + 52;
            if (c == '+') return 62;
            if (c == '/') return 63;
            return -1;
        }
    }

    std::vector<std::string> orderedIds(std::vector<VideoKey> videos) {
        std::stable_sort(videos.begin(), videos.end(), [](const VideoKey &a, const VideoKey &b) {
            if (a.season != b.season) return a.season < b.season;
            if (a.episode != b.episode) return a.episode < b.episode;
            return a.releasedMs < b.releasedMs;
        });
        std::vector<std::string> out;
        out.reserve(videos.size());
        for (auto &v: videos) {
            out.push_back(std::move(v.id));
        }
        return out;
    }

    std::vector<std::string> watchedOrder(const iptv::SeriesInfo &info) {
        std::vector<VideoKey> keys;
        for (const iptv::Season &s: info.seasons) {
            for (const iptv::Episode &e: s.episodes) {
                VideoKey k;
                k.id = e.id;
                if (e.stremioNumbered) {
                    k.season = e.season;
                    k.episode = e.number;
                }
                const int64_t ms = e.released.empty() ? 0 : stremio_api::parseIsoTime(e.released);
                if (ms != 0) {
                    k.releasedMs = ms;
                }
                keys.push_back(std::move(k));
            }
        }
        return orderedIds(std::move(keys));
    }

    std::string base64Encode(const std::string &bytes) {
        std::string out;
        out.reserve((bytes.size() + 2) / 3 * 4);
        size_t i = 0;
        for (; i + 3 <= bytes.size(); i += 3) {
            const uint32_t n = (uint32_t) (uint8_t) bytes[i] << 16 | (uint32_t) (uint8_t) bytes[i + 1] << 8
                               | (uint8_t) bytes[i + 2];
            out += ALPHABET[n >> 18 & 63];
            out += ALPHABET[n >> 12 & 63];
            out += ALPHABET[n >> 6 & 63];
            out += ALPHABET[n & 63];
        }
        const size_t rest = bytes.size() - i;
        if (rest > 0) {
            uint32_t n = (uint32_t) (uint8_t) bytes[i] << 16;
            if (rest == 2) n |= (uint32_t) (uint8_t) bytes[i + 1] << 8;
            out += ALPHABET[n >> 18 & 63];
            out += ALPHABET[n >> 12 & 63];
            out += rest == 2 ? ALPHABET[n >> 6 & 63] : '=';
            out += '=';
        }
        return out;
    }

    bool base64Decode(const std::string &text, std::string &bytes) {
        bytes.clear();
        if (text.size() % 4 != 0) {
            return false;
        }
        for (size_t i = 0; i < text.size(); i += 4) {
            int v[4];
            int pad = 0;
            for (int k = 0; k < 4; k++) {
                const char c = text[i + k];
                if (c == '=') {
                    if (i + 4 != text.size() || k < 2) return false;
                    v[k] = 0;
                    pad++;
                } else {
                    if (pad > 0) return false;   // data after padding
                    v[k] = value(c);
                    if (v[k] < 0) return false;
                }
            }
            const uint32_t n = (uint32_t) v[0] << 18 | (uint32_t) v[1] << 12 | (uint32_t) v[2] << 6 | (uint32_t) v[3];
            bytes += (char) (n >> 16 & 255);
            if (pad < 2) bytes += (char) (n >> 8 & 255);
            if (pad < 1) bytes += (char) (n & 255);
        }
        return true;
    }

    bool compress(const std::string &in, std::string &out) {
        uLongf size = compressBound((uLong) in.size());
        out.assign(size, '\0');
        if (compress2(reinterpret_cast<Bytef *>(&out[0]), &size, reinterpret_cast<const Bytef *>(in.data()),
                      (uLong) in.size(), 6) != Z_OK) {
            out.clear();
            return false;
        }
        out.resize(size);
        return true;
    }

    bool uncompress(const std::string &in, std::string &out, size_t maxOutput) {
        out.clear();
        z_stream z;
        std::memset(&z, 0, sizeof(z));
        if (inflateInit(&z) != Z_OK) {
            return false;
        }
        z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(in.data()));
        z.avail_in = (uInt) in.size();
        char buffer[4096];
        int rc = Z_OK;
        while (rc == Z_OK) {
            z.next_out = reinterpret_cast<Bytef *>(buffer);
            z.avail_out = sizeof(buffer);
            rc = inflate(&z, Z_NO_FLUSH);
            const size_t got = sizeof(buffer) - z.avail_out;
            if (out.size() + got > maxOutput) {
                rc = Z_DATA_ERROR;
                break;
            }
            out.append(buffer, got);
            if (rc == Z_BUF_ERROR && z.avail_in == 0) {
                break;   // truncated
            }
        }
        inflateEnd(&z);
        return rc == Z_STREAM_END;
    }

    Bitfield::Bitfield(std::vector<std::string> videoIds) : ids(std::move(videoIds)) {
        if (ids.size() > MAX_VIDEOS) {
            ids.resize(MAX_VIDEOS);
        }
        bytes.assign((ids.size() + 7) / 8, 0);
    }

    bool Bitfield::bit(size_t i) const {
        return i / 8 < bytes.size() && (bytes[i / 8] >> (i % 8) & 1) != 0;
    }

    void Bitfield::setBit(size_t i, bool on) {
        if (i / 8 >= bytes.size()) {
            bytes.resize(i / 8 + 1, 0);
        }
        if (on) {
            bytes[i / 8] = (uint8_t) (bytes[i / 8] | 1u << (i % 8));
        } else {
            bytes[i / 8] = (uint8_t) (bytes[i / 8] & ~(1u << (i % 8)));
        }
    }

    bool Bitfield::read(const std::string &field, std::vector<std::string> videoIds, Bitfield &out) {
        out = Bitfield(std::move(videoIds));
        const size_t last = field.rfind(':');
        if (last == std::string::npos || last == 0) {
            return false;
        }
        const size_t second = field.rfind(':', last - 1);
        if (second == std::string::npos || second == 0) {
            return false;
        }
        const std::string anchor = field.substr(0, second);
        const std::string lengthText = field.substr(second + 1, last - second - 1);
        if (lengthText.empty() || lengthText.size() > 9
            || !std::all_of(lengthText.begin(), lengthText.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            return false;
        }
        const int64_t anchorLength = std::stoll(lengthText);
        std::string packed, raw;
        if (!base64Decode(field.substr(last + 1), packed) || !uncompress(packed, raw, MAX_BYTES)) {
            return false;
        }
        const int anchorAt = out.position(anchor);
        if (anchorAt < 0) {
            return true;   // the anchor is gone from the list: nothing watched (stremio-core)
        }
        const int64_t offset = anchorLength - anchorAt - 1;
        const size_t oldBits = raw.size() * 8;
        auto oldBit = [&raw](size_t i) { return ((uint8_t) raw[i / 8] >> (i % 8) & 1) != 0; };
        for (size_t i = 0; i < out.ids.size(); i++) {
            const int64_t from = (int64_t) i + offset;
            if (from >= 0 && (size_t) from < oldBits && oldBit((size_t) from)) {
                out.setBit(i, true);
            }
        }
        out.bytes.resize((out.ids.size() + 7) / 8);
        return true;
    }

    int Bitfield::position(const std::string &videoId) const {
        for (size_t i = 0; i < ids.size(); i++) {
            if (ids[i] == videoId) {
                return (int) i;
            }
        }
        return -1;
    }

    bool Bitfield::watched(const std::string &videoId) const {
        const int at = position(videoId);
        return at >= 0 && bit((size_t) at);
    }

    bool Bitfield::set(const std::string &videoId, bool watched) {
        const int at = position(videoId);
        if (at < 0) {
            return false;
        }
        setBit((size_t) at, watched);
        return true;
    }

    size_t Bitfield::count() const {
        size_t n = 0;
        for (size_t i = 0; i < ids.size(); i++) {
            n += bit(i);
        }
        return n;
    }

    std::string Bitfield::text() const {
        size_t last = 0;
        for (size_t i = ids.size(); i-- > 0;) {
            if (bit(i)) {
                last = i;
                break;
            }
        }
        const std::string anchor = last < ids.size() ? ids[last] : "undefined";
        std::string packed;
        std::string data(bytes.begin(), bytes.end());
        if (!compress(data, packed)) {
            return std::string();
        }
        return anchor + ":" + std::to_string(last + 1) + ":" + base64Encode(packed);
    }
}

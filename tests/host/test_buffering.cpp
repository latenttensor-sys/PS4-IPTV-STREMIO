// Next cycle §8: the buffered-range indicator (player/buffer_state.h) and buffering by source type
// (player/buffer_policy.h). The real-mpv check under controlled network conditions is build/v7-next-work/tools/nethost.
#include "check.h"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include <mpv/client.h>

#include "../../src/player/buffer_policy.h"
#include "../../src/player/buffer_state.h"

using namespace bufferstate;
using namespace bufferpolicy;

namespace {

    // a demuxer-cache-state node as mpv 0.34.1 builds it (player/command.c)
    struct NodeMaker {
        std::vector<mpv_node> values;
        std::vector<char *> keys;
        std::vector<std::vector<mpv_node>> rangeValues;
        std::vector<std::vector<char *>> rangeKeys;
        std::vector<mpv_node_list> rangeLists;
        std::vector<mpv_node> ranges;
        mpv_node_list rangeArray{}, map{};
        mpv_node root{};
        std::vector<std::string> names;

        void add(const char *k, mpv_node v) {
            keys.push_back(const_cast<char *>(k));
            values.push_back(v);
        }

        static mpv_node real(double d) {
            mpv_node n{};
            n.format = MPV_FORMAT_DOUBLE;
            n.u.double_ = d;
            return n;
        }

        static mpv_node whole(int64_t i) {
            mpv_node n{};
            n.format = MPV_FORMAT_INT64;
            n.u.int64 = i;
            return n;
        }

        static mpv_node flag(bool b) {
            mpv_node n{};
            n.format = MPV_FORMAT_FLAG;
            n.u.flag = b;
            return n;
        }

        mpv_node &build(const std::vector<Range> &rs) {
            rangeValues.assign(rs.size(), {});
            rangeKeys.assign(rs.size(), {});
            rangeLists.assign(rs.size(), {});
            ranges.assign(rs.size(), {});
            for (size_t i = 0; i < rs.size(); i++) {
                rangeValues[i] = {real(rs[i].start), real(rs[i].end)};
                rangeKeys[i] = {const_cast<char *>("start"), const_cast<char *>("end")};
                rangeLists[i].num = 2;
                rangeLists[i].values = rangeValues[i].data();
                rangeLists[i].keys = rangeKeys[i].data();
                ranges[i].format = MPV_FORMAT_NODE_MAP;
                ranges[i].u.list = &rangeLists[i];
            }
            rangeArray.num = (int) ranges.size();
            rangeArray.values = ranges.data();
            mpv_node a{};
            a.format = MPV_FORMAT_NODE_ARRAY;
            a.u.list = &rangeArray;
            add("seekable-ranges", a);
            map.num = (int) values.size();
            map.values = values.data();
            map.keys = keys.data();
            root.format = MPV_FORMAT_NODE_MAP;
            root.u.list = &map;
            return root;
        }
    };

    Sample sample(double now, bool paused, int64_t rateBytes, double ahead, int64_t fwBytes, bool idle = false) {
        Sample s;
        s.now = now;
        s.position = now;
        s.started = true;
        s.cachePaused = paused;
        s.cache.known = true;
        s.cache.inputRate = rateBytes;
        s.cache.cacheDuration = ahead;
        s.cache.fwBytes = fwBytes;
        s.cache.idle = idle;
        s.cache.underrun = paused;
        return s;
    }
}

TEST(buffer_state_reads_mpvs_node) {
    NodeMaker m;
    m.add("cache-end", NodeMaker::real(95.5));
    m.add("reader-pts", NodeMaker::real(60.2));
    m.add("cache-duration", NodeMaker::real(35.3));
    m.add("fw-bytes", NodeMaker::whole(17000000));
    m.add("raw-input-rate", NodeMaker::whole(1250000));
    m.add("underrun", NodeMaker::flag(false));
    m.add("idle", NodeMaker::flag(true));
    m.add("eof-cached", NodeMaker::flag(false));
    m.add("debug-low-level-seeks", NodeMaker::whole(3));
    // mpv lists the newest range first; an empty and a backwards range are not playable
    const mpv_node &n = m.build({{40, 95.5}, {0, 12.25}, {20, 20}, {30, 29}});
    CacheState s;
    CHECK(fromNode(n, s));
    CHECK(s.known && s.cacheEnd == 95.5 && s.readerPts == 60.2 && s.cacheDuration == 35.3);
    CHECK(s.fwBytes == 17000000 && s.inputRate == 1250000 && s.idle && !s.underrun);
    CHECK_EQ(s.ranges.size(), (size_t) 2);
    mpv_node notMap{};
    notMap.format = MPV_FORMAT_STRING;
    CacheState untouched;
    CHECK(!fromNode(notMap, untouched) && !untouched.known);
}

TEST(buffer_bar_shows_only_what_mpv_holds) {
    CacheState s;
    s.known = true;
    s.ranges = {{40, 95.5}, {0, 12.25}, {12.5, 13}, {500, 900}};
    std::vector<Range> bar = barRanges(s, 600, 60);
    // joined where they touch (12.25 -> 12.5), cut at the duration, as fractions
    CHECK_EQ(bar.size(), (size_t) 3);
    CHECK(bar.size() == 3 && std::fabs(bar[0].start) < 1e-12 && std::fabs(bar[0].end - 13.0 / 600) < 1e-12);
    CHECK(bar.size() == 3 && std::fabs(bar[1].start - 40.0 / 600) < 1e-12 && std::fabs(bar[1].end - 95.5 / 600) < 1e-12);
    CHECK(bar.size() == 3 && std::fabs(bar[2].start - 500.0 / 600) < 1e-12 && bar[2].end == 1.0);
    // live / unknown duration, unknown state: nothing (never invented)
    CHECK(barRanges(s, 0, 60).empty());
    CHECK(barRanges(CacheState(), 600, 60).empty());
    // more ranges than the bar shows: the nearest to the position are kept
    CacheState many;
    many.known = true;
    for (int i = 0; i < 20; i++) {
        many.ranges.push_back({i * 10.0, i * 10.0 + 2});
    }
    bar = barRanges(many, 200, 101);
    CHECK_EQ((int) bar.size(), MAX_BAR_RANGES);
    bool holds = false;
    for (const Range &r: bar) {
        holds = holds || (r.start <= 100.0 / 200 && r.end >= 101.0 / 200);
    }
    CHECK(holds);
    // seconds ahead of the position
    CHECK(aheadOf(s, 60) == 35.5);
    CHECK(aheadOf(s, 39.9) == 55.6 || std::fabs(aheadOf(s, 39.9) - 55.6) < 1e-9);   // the reader is a little ahead
    CHECK(aheadOf(s, 30) == 0);
}

TEST(buffer_start_options_per_source_kind) {
    auto value = [](const stability::Options &o, const std::string &k) {
        for (const auto &x: o) {
            if (x.first == k) return x.second;
        }
        return std::string();
    };
    // Live: exactly the stability preset (the recovery machine and the live edge depend on it)
    CHECK(startOptions(Kind::Live, StabilityPreset::Balanced) == stability::mpvOptions(StabilityPreset::Balanced));
    stability::Options vod = startOptions(Kind::Vod, StabilityPreset::Balanced);
    CHECK(value(vod, "demuxer-max-bytes") == "96MiB" && value(vod, "cache-secs") == "30" && value(vod, "cache-pause-wait") == "3");
    stability::Options local = startOptions(Kind::Local, StabilityPreset::Balanced);
    CHECK(value(local, "demuxer-max-bytes") == "32MiB" && value(local, "cache-secs") == "20"
          && value(local, "cache-pause-initial") == "no" && value(local, "cache-pause-wait") == "1");
    CHECK(value(startOptions(Kind::Torrent, StabilityPreset::Fast), "cache-pause-wait") == "8");
    // every option name is one the build was checked for
    for (Kind k: {Kind::Live, Kind::Vod, Kind::Torrent, Kind::Local}) {
        for (const auto &o: startOptions(k, StabilityPreset::MaxStability)) {
            bool known = false;
            for (const auto &n: stability::verifiedOptionNames()) known = known || n == o.first;
            CHECK(known);
        }
    }
}

TEST(buffer_adaptive_vod_slow_source) {
    Adaptive a;
    a.begin(Kind::Vod, StabilityPreset::Balanced, 0);
    CHECK(a.readahead() == 30 && a.wait() == 3);
    // a 4 Mbit/s film (10 s ahead = 5 MB), the source gives 3 Mbit/s (375000 bytes/s): ratio 0.75
    Decision d;
    for (int i = 0; i < 40; i++) {
        d = a.update(sample(4 + i * 0.25, false, 375000, 10, 5000000));
    }
    CHECK(std::fabs(a.mediaBits() - 4e6) < 1e4 && std::fabs(a.inputBits() - 3e6) < 3e4);
    CHECK(a.readahead() == EXTENDED_READAHEAD);   // not clearly fast enough: read further ahead
    // the buffer runs dry: a wait for data; the source still sends: network slower than the video
    d = a.update(sample(20, true, 375000, 0, 0));
    CHECK(a.cause() == Cause::NetworkSlow && a.waits() == 1 && a.lastWaitCause() == Cause::NetworkSlow);
    // hold 60 * (1 - 0.75) = 15 s before playing on (about a minute of playback before the next wait)
    CHECK(d.waitChanged && a.wait() == 15);
    a.update(sample(35, false, 375000, 15, 7500000));
    CHECK(a.waitedSeconds() == 15);
    // nothing arrives at all for 2 s while waiting: the source stopped sending
    a.update(sample(500, true, 0, 0, 0));
    a.update(sample(502.5, true, 0, 0, 0));
    CHECK(a.cause() == Cause::SourceStopped);
    CHECK(a.summary().find("input 3.0 Mbit/s") != std::string::npos);
    CHECK(a.summary().find("http") == std::string::npos);
}

TEST(buffer_adaptive_fast_source_and_calm) {
    Adaptive a;
    a.begin(Kind::Vod, StabilityPreset::Balanced, 0);
    // 4 Mbit/s film, 40 Mbit/s source: the preset's read-ahead is enough, nothing changes
    for (int i = 0; i < 40; i++) {
        Decision d = a.update(sample(4 + i * 0.25, false, 5000000, 10, 5000000));
        CHECK(!d.readaheadChanged && !d.waitChanged);
    }
    CHECK(a.readahead() == 30 && a.wait() == 3 && a.cause() == Cause::None);
    // a full cache: the rate is not sampled (mpv is not reading)
    const double before = a.inputBits();
    a.update(sample(20, false, 10000, 30, 15000000, true));
    CHECK(a.inputBits() == before);
    // repeated short waits with a fast source (bursts): the resume threshold doubles
    a.update(sample(30, true, 5000000, 0, 0));
    a.update(sample(31, false, 5000000, 3, 1500000));
    CHECK(a.wait() == 3);
    a.update(sample(60, true, 5000000, 0, 0));
    CHECK(a.wait() == 6 && a.readahead() == EXTENDED_READAHEAD);
    a.update(sample(66, false, 5000000, 6, 3000000));
    // calm for CALM s: back to the preset
    a.update(sample(60 + CALM + 1, false, 5000000, 10, 5000000));
    CHECK(a.wait() == 3 && a.readahead() == 30);
}

TEST(buffer_causes_per_kind_and_moment) {
    Adaptive local;
    local.begin(Kind::Local, StabilityPreset::Balanced, 0);
    local.update(sample(10, true, 0, 0, 0));
    CHECK(local.cause() == Cause::StorageSlow && local.wait() == 1);   // never adapted: no network
    Adaptive t;
    t.begin(Kind::Torrent, StabilityPreset::Balanced, 0);
    CHECK(t.wait() == TORRENT_WAIT);
    t.update(sample(10, true, 200000, 0, 0));
    CHECK(t.cause() == Cause::PeersSlow);
    // a seek: its wait is not counted as a problem
    Adaptive v;
    v.begin(Kind::Vod, StabilityPreset::Balanced, 0);
    v.seeked(50);
    v.update(sample(51, true, 1000000, 0, 0));
    CHECK(v.cause() == Cause::Seeking && v.waits() == 0);
    // the first pictures
    Sample first = sample(1, true, 1000000, 0, 0);
    first.started = false;
    v.update(first);
    CHECK(v.cause() == Cause::Starting);
    // a full buffer and pictures dropped: decoding, not the network
    Adaptive dec;
    dec.begin(Kind::Vod, StabilityPreset::Balanced, 0);
    Sample s = sample(10, false, 0, 20, 10000000, true);
    s.dropped = 0;
    dec.update(s);
    s.now = 12.5;
    s.dropped = 9;
    dec.update(s);
    CHECK(dec.cause() == Cause::Decoder && dec.waits() == 0);
    // Live: measured and explained, never adapted
    Adaptive live;
    live.begin(Kind::Live, StabilityPreset::Balanced, 0);
    for (int i = 0; i < 40; i++) live.update(sample(4 + i * 0.25, false, 100000, 2, 1000000));
    Decision d = live.update(sample(20, true, 100000, 0, 0));
    CHECK(!d.readaheadChanged && !d.waitChanged && live.cause() == Cause::NetworkSlow && live.waits() == 1);
    CHECK(std::strcmp(causeKey(Cause::Decoder), "buffer.cause.decoder") == 0);
}

// nethost outage2: mpv's raw-input-rate keeps its last value while a read is held up; the cache's end standing still
// while mpv wants more is the sign that nothing arrives (and a stale rate is not taken as a measurement)
TEST(buffer_source_stopped_from_the_cache_end) {
    Adaptive a;
    a.begin(Kind::Vod, StabilityPreset::Balanced, 0);
    double end = 20;
    for (int i = 0; i < 40; i++) {
        Sample s = sample(4 + i * 0.25, false, 1000000, 10, 5000000);
        end += 0.25;
        s.cache.cacheEnd = end;
        a.update(s);
    }
    const double before = a.inputBits();
    // the outage: the end stands still, mpv still reports 8 Mbit/s
    for (int i = 0; i < 12; i++) {
        Sample s = sample(14 + i * 0.25, false, 1000000, 8 - i * 0.25, 4000000);
        s.cache.cacheEnd = end;
        a.update(s);
    }
    CHECK(a.inputBits() == before);   // the stale rate was not sampled
    Sample w = sample(17.25, true, 1000000, 0, 0);
    w.cache.cacheEnd = end;
    Decision d = a.update(w);
    CHECK(a.cause() == Cause::SourceStopped && a.lastWaitCause() == Cause::SourceStopped && a.waits() == 1);
    CHECK(!d.waitChanged && a.wait() == 3);   // a source that stopped: no larger threshold (the outage decides)
    // a full cache does not count as "nothing arrives"
    Adaptive full;
    full.begin(Kind::Vod, StabilityPreset::Balanced, 0);
    for (int i = 0; i < 20; i++) {
        Sample s = sample(4 + i * 0.25, false, 1000000, 30, 15000000, true);
        s.cache.cacheEnd = 34;
        full.update(s);
    }
    Sample again = sample(9.25, false, 1000000, 29.75, 14800000);
    again.cache.cacheEnd = 34;
    full.update(again);
    Sample wait = sample(9.5, true, 1000000, 0, 0);
    wait.cache.cacheEnd = 34.1;
    full.update(wait);
    CHECK(full.cause() == Cause::NetworkSlow);
}

// NEXT1-FIX1 §5: while the read-ahead is extended, its memory follows the video's rate (Vod only), within bounds
TEST(buffer_extended_readahead_memory_follows_the_video_rate) {
    CHECK(presetMaxBytes(Kind::Vod, StabilityPreset::Balanced) == 96LL << 20);
    CHECK(presetMaxBytes(Kind::Local, StabilityPreset::Balanced) == 32LL << 20);
    // a 16.6 Mbit/s film (10 s ahead = 20.75 MB), the source gives 25 Mbit/s: ratio 1.5, extended; 120 s of it +10 %
    // would be 261 MiB: capped at 256 MiB
    Adaptive a;
    a.begin(Kind::Vod, StabilityPreset::Balanced, 0);
    CHECK(a.maxBytes() == 96LL << 20);
    bool changed = false;
    for (int i = 0; i < 80; i++) {
        changed |= a.update(sample(4 + i * 0.25, false, 3125000, 10, 20750000)).bytesChanged;
    }
    CHECK(changed && a.readahead() == EXTENDED_READAHEAD && a.maxBytes() == EXTENDED_MAX_BYTES);
    CHECK(a.summary().find("read-ahead 120 s in 256 MiB") != std::string::npos);
    // a 10 Mbit/s film: 120 s +10 % = 165 MB = 157.4 MiB -> 158 MiB (whole MiB, rounded up)
    Adaptive b;
    b.begin(Kind::Vod, StabilityPreset::Balanced, 0);
    for (int i = 0; i < 120; i++) {
        b.update(sample(4 + i * 0.25, false, 1875000, 10, 12500000));
    }
    CHECK(b.maxBytes() == 158LL << 20);
    // a 5 Mbit/s film: 120 s fit in the preset's 96 MiB: never more
    Adaptive c;
    c.begin(Kind::Vod, StabilityPreset::Balanced, 0);
    for (int i = 0; i < 80; i++) {
        CHECK(!c.update(sample(4 + i * 0.25, false, 937500, 10, 6250000)).bytesChanged);
    }
    CHECK(c.readahead() == EXTENDED_READAHEAD && c.maxBytes() == 96LL << 20);
    // a fast source (ratio 4): the preset's read-ahead and memory
    Adaptive f;
    f.begin(Kind::Vod, StabilityPreset::Balanced, 0);
    for (int i = 0; i < 80; i++) {
        CHECK(!f.update(sample(4 + i * 0.25, false, 8300000, 10, 20750000)).bytesChanged);
    }
    CHECK(f.readahead() == 30 && f.maxBytes() == 96LL << 20);
    // back to the preset's memory with the read-ahead (calm, a clearly fast source again)
    for (int i = 0; i < 40; i++) {
        a.update(sample(30 + CALM + i * 0.25, false, 12500000, 10, 20750000));
    }
    CHECK(a.readahead() == 30 && a.maxBytes() == 96LL << 20);
    // Torrent (pieces kept on the console's storage) and Live (latency): the preset's memory always
    Adaptive t;
    t.begin(Kind::Torrent, StabilityPreset::Balanced, 0);
    for (int i = 0; i < 80; i++) {
        CHECK(!t.update(sample(4 + i * 0.25, false, 3125000, 10, 20750000)).bytesChanged);
    }
    CHECK(t.readahead() == EXTENDED_READAHEAD && t.maxBytes() == 96LL << 20);
    Adaptive l;
    l.begin(Kind::Live, StabilityPreset::Balanced, 0);
    for (int i = 0; i < 40; i++) {
        CHECK(!l.update(sample(4 + i * 0.25, false, 3125000, 10, 20750000)).bytesChanged);
    }
}

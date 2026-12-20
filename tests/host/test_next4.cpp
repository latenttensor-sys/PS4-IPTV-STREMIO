// NEXT4 §8 / §9 (host): the Stremio source list without V7's 60 cap (parse, per add-on bound, merge counts, the
// automatic order at real scale) and when the account is asked (app/stremio_sync_policy.h).

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "check.h"
#include "../../src/app/source_filter.h"
#include "../../src/app/stream_choice.h"
#include "../../src/app/stremio_sync_policy.h"
#include "../../src/iptv/stream_quality.h"
#include "../../src/iptv/stremio.h"

namespace {
    // a Torrentio-shaped answer (synthetic: no real titles, hashes made up): `n` torrents with the fields real
    // answers carry (name, multi-line title, infoHash, fileIdx, sources, behaviorHints)
    std::string torrentAnswer(int n, int extraDirect = 0) {
        static const char *res[] = {"2160p", "1080p", "720p", "480p", ""};
        std::string body = "{\"streams\":[";
        for (int i = 0; i < n + extraDirect; i++) {
            if (i) body += ",";
            char hash[41];
            std::snprintf(hash, sizeof(hash), "%040x", i + 1);
            const std::string r = res[i % 5];
            if (i >= n) {
                body += "{\"name\":\"Direct\\n" + r + "\",\"title\":\"Film " + std::to_string(i) +
                        "\",\"url\":\"https://cdn.example.invalid/f" + std::to_string(i) + ".mkv\"}";
                continue;
            }
            body += "{\"name\":\"Torrent\\n" + r + "\",\"title\":\"Film.2026." + r + ".WEB-DL.x264-GRP" +
                    std::to_string(i) + "\\n\xF0\x9F\x91\xA4 " + std::to_string(i % 90) +
                    " \xF0\x9F\x92\xBE 2.1 GB\",\"infoHash\":\"" + hash + "\",\"fileIdx\":0,\"sources\":["
                    "\"tracker:udp://tracker.example.invalid:1337/announce\",\"dht:" + hash + "\"],"
                    "\"behaviorHints\":{\"bingeGroup\":\"t|" + r + "\",\"filename\":\"Film.2026." + r + ".mkv\"}}";
        }
        // two that are not playable here: counted, never shown
        body += ",{\"name\":\"YT\",\"ytId\":\"abc\"},{\"name\":\"Ext\",\"externalUrl\":\"https://example.invalid/\"}]}";
        return body;
    }

    std::vector<sources::StreamOption> options(const stremio::Streams &s, const std::string &addon) {
        std::vector<sources::StreamOption> out;
        for (const auto &st: s.playable) {
            sources::StreamOption o;
            o.url = st.url;
            o.name = st.name;
            o.description = st.description;
            o.filename = st.filename;
            o.addon = addon;
            o.addonId = "org." + addon;
            o.torrent = st.torrent;
            o.bingeGroup = st.bingeGroup;
            out.push_back(std::move(o));
        }
        return out;
    }

    double ms(std::chrono::steady_clock::time_point a) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    }
}

// the owner's "60 sources": every playable stream of an answer is read and kept (the cap is far above real answers)
TEST(next4_stremio_answer_is_read_whole) {
    stremio::Streams s;
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(stremio::parseStreams(torrentAnswer(1500, 20), s));
    const double parseMs = ms(t0);
    CHECK_EQ(s.playable.size(), (size_t) 1520);
    CHECK_EQ(s.skipped, 2);
    CHECK(s.skippedYouTube == 1 && s.skippedExternal == 1);
    // the per-add-on bound (StremioService::MAX_STREAM_OPTIONS = 1000): over it a share of each resolution
    std::vector<sources::StreamOption> all = options(s, "torrents");
    const std::vector<size_t> kept = streamchoice::keepBalanced(all, 1000);
    CHECK_EQ(kept.size(), (size_t) 1000);
    // 482 (Torrentio's largest answer seen, 2026-12-12) stays whole
    CHECK_EQ(streamchoice::keepBalanced(std::vector<sources::StreamOption>(all.begin(), all.begin() + 482), 1000).size(),
             (size_t) 482);
    std::printf("  parse of 1520 streams: %.1f ms (PC)\n", parseMs);
}

// several add-ons: 1.1.0 each add-on keeps its rows (the same torrent from two add-ons twice, trackers shared, counted),
// nothing dropped below MAX_OPTIONS, the console ranking (the marks) at real scale
TEST(next4_stremio_merge_counts_and_scale) {
    CHECK(streamchoice::MAX_OPTIONS >= 3000);
    stremio::Streams a, b;
    CHECK(stremio::parseStreams(torrentAnswer(900), a));
    CHECK(stremio::parseStreams(torrentAnswer(600, 300), b));   // the first 600 torrents are a's again
    std::vector<sources::StreamOption> all;
    auto t0 = std::chrono::steady_clock::now();
    const streamchoice::MergeCounts n1 = streamchoice::merge(all, options(a, "one"));
    const streamchoice::MergeCounts n2 = streamchoice::merge(all, options(b, "two"));
    const double mergeMs = ms(t0);
    CHECK(n1.added == 900 && n1.duplicates == 0 && n1.dropped == 0);
    CHECK(n2.added == 900 && n2.shared == 600 && n2.duplicates == 0 && n2.dropped == 0);
    CHECK_EQ(all.size(), (size_t) 1800);
    // the same torrent from two add-ons: two rows (add-on one's first, in the add-ons' order), each with every tracker
    size_t copy = all.size();
    for (size_t i = 900; i < all.size() && copy == all.size(); i++) {
        if (all[i].url == all[0].url) {
            copy = i;
        }
    }
    CHECK(copy < all.size() && all[copy].addon == "two" && all[0].addon == "one");
    CHECK(!all[0].torrent.trackers.empty() && all[0].torrent.trackers.size() == all[copy].torrent.trackers.size());

    // over the total bound: a balanced share stays, the count says how many went
    std::vector<sources::StreamOption> big;
    stremio::Streams c;
    CHECK(stremio::parseStreams(torrentAnswer(3400), c));
    const streamchoice::MergeCounts n3 = streamchoice::merge(big, options(c, "huge"));
    CHECK_EQ(big.size(), streamchoice::MAX_OPTIONS);
    CHECK_EQ(n3.dropped, (size_t) 3400 - streamchoice::MAX_OPTIONS);

    // the console ranking (the marks) over 1800 streams
    streamchoice::Context ctx;
    ctx.audioLanguage = "eng";
    t0 = std::chrono::steady_clock::now();
    const std::vector<size_t> order = streamchoice::rank(all, ctx);
    const double orderMs = ms(t0);
    CHECK_EQ(order.size(), all.size());
    std::vector<bool> seen(all.size(), false);
    for (size_t i: order) {
        CHECK(i < all.size() && !seen[i]);
        seen[i] = true;
    }
    std::printf("  merge 900 + 900 (600 shared): %.1f ms; console ranking of 1800: %.1f ms (PC; the console's "
                "Jaguar core measured ~5.4x slower on the limiter bench)\n", mergeMs, orderMs);
    CHECK(orderMs < 2000);   // a gross regression only: the PC figure is printed for the record
}

TEST(next4_stremio_sync_policy) {
    using namespace stremiosync;
    State s;
    // nothing pulled in this run: every reason asks
    CHECK(decide(s, Reason::Startup, 100) == Decision::Start);
    CHECK(decide(s, Reason::TitleOpened, 100) == Decision::Start);
    started(s, 100);
    // one at a time: a second caller joins
    CHECK(decide(s, Reason::Manual, 101) == Decision::Join);
    CHECK(decide(s, Reason::Foreground, 101) == Decision::Join);
    finished(s, true, 102);
    // fresh: automatic reasons skip, the user's sync always asks
    CHECK(decide(s, Reason::Startup, 130) == Decision::Skip);              // within MIN_GAP
    CHECK(decide(s, Reason::Manual, 130) == Decision::Start);
    CHECK(decide(s, Reason::SignedIn, 130) == Decision::Start);   // 1.1.0: a sign-in always pulls
    CHECK(decide(s, Reason::Startup, 102 + MIN_GAP) == Decision::Start);   // a source opened again later
    CHECK(decide(s, Reason::Foreground, 102 + FOREGROUND_FRESH - 1) == Decision::Skip);
    CHECK(decide(s, Reason::Foreground, 102 + FOREGROUND_FRESH) == Decision::Start);
    CHECK(decide(s, Reason::TitleOpened, 102 + TITLE_FRESH - 1) == Decision::Skip);
    CHECK(decide(s, Reason::TitleOpened, 102 + TITLE_FRESH) == Decision::Start);
    // failures: automatic pulls back off 30, 60, 120 ... 600 s; the saved data stays usable (Failed, not Never)
    CHECK(backoff(0) == 0 && backoff(1) == 30 && backoff(2) == 60 && backoff(3) == 120 && backoff(9) == BACKOFF_MAX);
    started(s, 1000);
    finished(s, false, 1001);
    CHECK(decide(s, Reason::Startup, 1000 + 29) == Decision::Skip);
    CHECK(decide(s, Reason::Startup, 1000 + 30) == Decision::Start);
    CHECK(decide(s, Reason::Manual, 1002) == Decision::Start);
    CHECK(decide(s, Reason::SignedIn, 1002) == Decision::Start);
    CHECK(freshness(s, 1700000000, 1700000100) == Freshness::Failed);
    started(s, 1030);
    finished(s, false, 1031);
    CHECK(decide(s, Reason::TitleOpened, 1030 + 59) == Decision::Skip);
    CHECK(decide(s, Reason::TitleOpened, 1030 + 60) == Decision::Start);
    started(s, 1100);
    finished(s, true, 1101);
    CHECK(s.failures == 0);
    CHECK(freshness(s, 1700000000, 1700000100) == Freshness::Fresh);
    CHECK(freshness(s, 1700000000, 1700000000 + STALE_AFTER + 1) == Freshness::Stale);
    CHECK(freshness(State(), 0, 1700000000) == Freshness::Never);
}

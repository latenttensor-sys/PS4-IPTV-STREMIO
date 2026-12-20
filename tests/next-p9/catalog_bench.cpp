// next cycle P9 (§18): the costs of a large IPTV catalog on the host, before / after a change. A synthetic Xtream
// panel (60,000 movies in 300 categories, 30,000 live channels; titles with Turkish letters, years, "TR:" prefixes,
// as real panels write them): parse, catalog, search index, sort keys, typing a search letter by letter, the sorts.
// Host numbers only (a Jaguar core is several times slower); the point is the ratio before / after.
//   catalog_bench [movies] [channels] [repeats]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <sys/resource.h>

#include "iptv/catalog.h"
#include "iptv/search_index.h"
#include "iptv/xtream.h"

namespace {
    double now() {
        using namespace std::chrono;
        return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
    }

    long peakKb() {
        rusage u{};
        getrusage(RUSAGE_SELF, &u);
        return u.ru_maxrss;
    }

    const char *const WORDS[] = {"Aşk", "Gece", "Kara", "Şehir", "Yolculuk", "Dünya", "Son", "Büyük", "Gölge",
                                 "Batman", "Return", "Kayıp", "İstanbul", "Çocuk", "Öfke", "Rüya", "Ölüm", "Kral",
                                 "Mavi", "Deniz", "Star", "Wars", "Love", "Night", "Dark", "Fast", "Furious", "Matrix"};
    const char *const PREFIX[] = {"", "TR: ", "EN: ", "4K | ", "[DE] ", ""};

    std::string title(unsigned &seed, int i) {
        auto r = [&seed]() { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7fff; };
        std::string t = PREFIX[r() % 6];
        const int words = 1 + (int) (r() % 4);
        for (int w = 0; w < words; w++) {
            t += (w ? " " : "") + std::string(WORDS[r() % (sizeof WORDS / sizeof *WORDS)]);
        }
        if (getenv("BENCH_VOCAB") != nullptr) {   // a real panel's vocabulary: thousands of distinct words
            static const char *const SYL[] = {"ka", "ra", "me", "lo", "zi", "tu", "an", "be", "çe", "şa", "go", "ri", "ön", "us"};
            std::string w;
            const unsigned v = r() % 20000;
            for (unsigned x = v; ; x /= 14) { w += SYL[x % 14]; if (x < 14) break; }
            t += " " + w;
        }
        if (r() % 3) t += " " + std::to_string(1960 + (int) (r() % 66));
        if (r() % 5 == 0) t += " " + std::to_string(i % 7 + 2);
        return t;
    }

    std::string vodJson(int n) {
        std::string s = "[";
        unsigned seed = 7;
        for (int i = 0; i < n; i++) {
            s += (i ? "," : "");
            s += "{\"num\":" + std::to_string(i + 1) + ",\"name\":\"" + title(seed, i) + "\",\"stream_type\":\"movie\",\"stream_id\":"
                 + std::to_string(100000 + i) + ",\"stream_icon\":\"http://img.example.com/p/" + std::to_string(i)
                 + ".jpg\",\"rating\":\"" + std::to_string(i % 10) + ".4\",\"rating_5based\":3.2,\"added\":\""
                 + std::to_string(1600000000 + i * 97) + "\",\"category_id\":\"" + std::to_string(1 + i % 300)
                 + "\",\"container_extension\":\"mkv\",\"custom_sid\":\"\",\"direct_source\":\"\"}";
        }
        return s + "]";
    }

    std::string liveJson(int n) {
        std::string s = "[";
        unsigned seed = 11;
        for (int i = 0; i < n; i++) {
            s += (i ? "," : "");
            s += "{\"num\":" + std::to_string(i + 1) + ",\"name\":\"" + title(seed, i) + " HD\",\"stream_type\":\"live\",\"stream_id\":"
                 + std::to_string(500000 + i) + ",\"stream_icon\":\"http://img.example.com/l/" + std::to_string(i)
                 + ".png\",\"epg_channel_id\":\"ch" + std::to_string(i) + ".tr\",\"added\":\"1600000000\",\"category_id\":\""
                 + std::to_string(1 + i % 120) + "\",\"tv_archive\":0,\"direct_source\":\"\",\"tv_archive_duration\":0}";
        }
        return s + "]";
    }

    template<typename F>
    double timed(int repeats, F f) {
        double best = 1e300;
        for (int i = 0; i < repeats; i++) {
            const double t0 = now();
            f();
            best = std::min(best, now() - t0);
        }
        return best;
    }
}

int main(int argc, char **argv) {
    const int movies = argc > 1 ? atoi(argv[1]) : 60000, channels = argc > 2 ? atoi(argv[2]) : 30000,
              repeats = argc > 3 ? atoi(argv[3]) : 5;
    const std::string vod = vodJson(movies), live = liveJson(channels);
    std::vector<iptv::Category> cats;
    for (int c = 1; c <= 300; c++) cats.push_back({std::to_string(c), "Kategori " + std::to_string(c), ""});
    printf("input: %d movies (%.1f MB JSON), %d channels (%.1f MB JSON); best of %d runs, ms\n", movies,
           vod.size() / 1048576.0, channels, live.size() / 1048576.0, repeats);
    std::vector<iptv::Movie> parsed;
    std::string err;
    printf("parse movies        %8.1f\n", timed(repeats, [&] { parsed.clear(); xtream::parseVodStreams(vod, parsed, err); }));
    std::vector<iptv::LiveChannel> chans;
    printf("parse channels      %8.1f\n", timed(repeats, [&] { chans.clear(); xtream::parseLiveStreams(live, chans, err); }));
    iptv::MovieCatalog cat;
    printf("assign              %8.1f\n", timed(repeats, [&] { cat.assign(cats, parsed); }));
    size_t chars = 0;
    printf("  of it: normalize  %8.1f (names and titles: the index normalizes both)\n", timed(repeats, [&] {
        for (const auto &m: parsed) chars += search::normalize(m.name).size() + search::normalize(m.title).size();
    }));
    printf("search index        %8.1f\n", timed(repeats, [&] { cat.buildSearch(); }));
    printf("sort keys           %8.1f\n", timed(repeats, [&] { cat.buildSortKeys(); }));
    double typing = 0;
    size_t hits = 0;
    for (const char *q: {"b", "ba", "bat", "batm", "batma", "batman", "batman r", "batman re", "istanbul", "cocuk 19", "matirx", "kayip dunya"}) {
        typing += timed(repeats, [&] { hits += cat.searchRanked(q, 200).hits.size(); });
    }
    printf("typing 12 queries   %8.1f (%zu hits)\n", typing, hits / (size_t) repeats);
    for (auto mode: {iptv::SortMode::TitleAZ, iptv::SortMode::AddedNewest, iptv::SortMode::YearNewest, iptv::SortMode::RatingHigh}) {
        printf("sort mode %d         %8.1f\n", (int) mode, timed(repeats, [&] { std::vector<int> v = cat.all(); cat.sort(v, mode); }));
    }
    // BENCH_DUMP=<file>: every result of 600 queries (prefixes, whole titles, typos) for comparing two builds
    if (const char *dump = getenv("BENCH_DUMP")) {
        FILE *f = fopen(dump, "w");
        unsigned seed = 99;
        auto r = [&seed]() { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7fff; };
        for (int q = 0; q < 600; q++) {
            std::string t = parsed[(size_t) (r() % parsed.size())].name;
            if (q % 3 == 0) t = t.substr(0, 1 + r() % std::max<size_t>(1, t.size()));
            if (q % 3 == 1 && t.size() > 4) std::swap(t[2], t[3]);   // a typo
            const search::Result res = cat.searchRanked(t, 200);
            fprintf(f, "%s|%d:", t.c_str(), res.total);
            for (const auto &h: res.hits) fprintf(f, " %d/%d", h.item, h.score);
            fprintf(f, "\n");
        }
        fclose(f);
    }
    printf("index memory        %8.1f MB\n", cat.diagnostics().indexBytes / 1048576.0);
    printf("peak RSS            %8.1f MB\n", peakKb() / 1024.0);
    return 0;
}

// §7 (next cycle): adult categories and channels are ordinary categories to V7: every source type keeps them exactly
// like the others (no name or flag filter anywhere, no provider-specific rule). Fixtures in the providers' own shapes:
// Xtream (is_adult streams, numeric and string ids, a sub-category with parent_id), M3U (group-title), Stalker
// (censored channels, an adult genre).
#include "check.h"

#include <string>
#include <vector>

#include "../../src/iptv/catalog.h"
#include "../../src/iptv/m3u.h"
#include "../../src/iptv/stalker.h"
#include "../../src/iptv/xtream.h"

TEST(adult_xtream_categories_and_streams_are_kept) {
    std::vector<iptv::Category> cats;
    std::string err;
    CHECK(xtream::parseCategories(R"([{"category_id":"1","category_name":"NEWS","parent_id":0},
        {"category_id":77,"category_name":"XXX | ADULTS 18+","parent_id":0},
        {"category_id":"78","category_name":"Adult VOD","parent_id":"77"}])", cats, err));
    CHECK_EQ(cats.size(), (size_t) 3);
    CHECK(cats.size() == 3 && cats[1].id == "77" && cats[2].id == "78");
    std::vector<iptv::LiveChannel> live;
    iptv::ParseStats stats;
    CHECK(xtream::parseLiveStreams(R"([{"num":1,"name":"News 1","stream_id":10,"category_id":"1","is_adult":"0"},
        {"num":2,"name":"Adult 1","stream_id":11,"category_id":"77","is_adult":"1"},
        {"num":3,"name":"Adult 2","stream_id":12,"category_id":77,"is_adult":1},
        {"num":4,"name":"Adult 3","stream_id":13,"category_id":"78","is_adult":true}])", live, err, &stats));
    CHECK_EQ(live.size(), (size_t) 4);
    iptv::LiveCatalog catalog;
    catalog.assign(cats, live);
    CHECK_EQ(catalog.inCategory("77").size(), (size_t) 2);
    CHECK_EQ(catalog.inCategory("78").size(), (size_t) 1);
    bool listed77 = false, listed78 = false;
    for (const auto &c: catalog.categories()) {
        listed77 = listed77 || c.id == "77";
        listed78 = listed78 || c.id == "78";
    }
    CHECK(listed77 && listed78);
    std::vector<iptv::Movie> movies;
    CHECK(xtream::parseVodStreams(R"([{"name":"A","stream_id":5,"category_id":"78","is_adult":"1","container_extension":"mp4"}])",
                                  movies, err));
    CHECK(movies.size() == 1 && movies[0].categoryId == "78");
}

TEST(adult_m3u_groups_are_kept) {
    m3u::Result r = m3u::parse("#EXTM3U\n#EXTINF:-1 group-title=\"News\",N1\nhttp://example.invalid/1.ts\n"
                               "#EXTINF:-1 group-title=\"XXX Adult 18+\",A1\nhttp://example.invalid/2.ts\n");
    CHECK_EQ(r.entries.size(), (size_t) 2);
    CHECK(r.entries.size() == 2 && r.entries[1].group == "XXX Adult 18+");
}

TEST(adult_stalker_censored_channels_are_kept) {
    std::vector<iptv::Category> cats;
    std::string err;
    CHECK(stalker::parseCategories(R"({"js":[{"id":"*","title":"All"},{"id":"1","title":"News"},
        {"id":"9","title":"Adult","censored":"1"}]})", cats, err));
    bool genre = false;
    for (const auto &c: cats) {
        genre = genre || (c.id == "9" && c.name == "Adult");
    }
    CHECK(genre);
    std::vector<iptv::LiveChannel> live;
    stalker::Page page;
    CHECK(stalker::parseChannels(R"({"js":{"total_items":2,"max_page_items":2,"data":[
        {"id":"1","name":"N","cmd":"ffmpeg http://example.invalid/1","tv_genre_id":"1","censored":"0"},
        {"id":"2","name":"A","cmd":"ffmpeg http://example.invalid/2","tv_genre_id":"9","censored":"1"}]}})",
                                 "http://portal.example.invalid", live, &page, err));
    CHECK(live.size() == 2 && live[1].categoryId == "9");
}

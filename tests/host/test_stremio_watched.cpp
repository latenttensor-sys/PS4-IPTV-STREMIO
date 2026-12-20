// NATIVE6: a series' watched episodes in the Stremio account (iptv/stremio_watched.h), read and written as
// stremio-core's stremio-watched-bitfield does; the account field kept as it was unless V7 marks an episode.

#include <string>
#include <vector>

#include "check.h"
#include "../../src/core/json.h"
#include "../../src/iptv/models.h"
#include "../../src/iptv/stremio.h"
#include "../../src/iptv/stremio_api.h"
#include "../../src/iptv/stremio_watched.h"

namespace {
    std::vector<std::string> episodes(const std::string &series, int season, int count) {
        std::vector<std::string> out;
        for (int e = 1; e <= count; e++) {
            out.push_back(series + ":" + std::to_string(season) + ":" + std::to_string(e));
        }
        return out;
    }
}

TEST(stremio_watched_base64_native6) {
    CHECK_EQ(stremiowatched::base64Encode(""), std::string(""));
    CHECK_EQ(stremiowatched::base64Encode("f"), std::string("Zg=="));
    CHECK_EQ(stremiowatched::base64Encode("fo"), std::string("Zm8="));
    CHECK_EQ(stremiowatched::base64Encode("foo"), std::string("Zm9v"));
    CHECK_EQ(stremiowatched::base64Encode(std::string("\xff\xfe", 2)), std::string("//4="));
    std::string b;
    CHECK(stremiowatched::base64Decode("Zm9vYg==", b) && b == "foob");
    CHECK(stremiowatched::base64Decode("//4=", b) && b == std::string("\xff\xfe", 2));
    CHECK(!stremiowatched::base64Decode("Zm9", b));      // not a multiple of 4
    CHECK(!stremiowatched::base64Decode("Zm=v", b));     // data after padding
    CHECK(!stremiowatched::base64Decode("Z-9v", b));     // URL-safe alphabet: not stremio-core's
    CHECK(!stremiowatched::base64Decode("=AAA", b));
}

TEST(stremio_watched_reads_stremio_core_example_native6) {
    // stremio-core's own example (watched_bitfield.rs): the anchor id holds ':' itself, length 5, bits 0x1f 0x00
    const std::string field = "tt2934286:1:5:5:eJyTZwAAAEAAIA==";
    std::vector<std::string> ids = episodes("tt2934286", 1, 9);
    stremiowatched::Bitfield bits;
    CHECK(stremiowatched::Bitfield::read(field, ids, bits));
    CHECK_EQ(bits.count(), (size_t) 5);
    for (int e = 1; e <= 9; e++) {
        CHECK_EQ(bits.watched(ids[(size_t) e - 1]), e <= 5);
    }
    // an episode inserted before the anchor (a special listed first): every bit moves one place on
    std::vector<std::string> more = ids;
    more.insert(more.begin(), "tt2934286:0:1");
    CHECK(stremiowatched::Bitfield::read(field, more, bits));
    CHECK(!bits.watched("tt2934286:0:1"));
    CHECK(bits.watched("tt2934286:1:1") && bits.watched("tt2934286:1:5") && !bits.watched("tt2934286:1:6"));
    // the anchor no longer listed: nothing watched (stremio-core), but the field was readable
    std::vector<std::string> other = episodes("tt2934286", 2, 4);
    CHECK(stremiowatched::Bitfield::read(field, other, bits));
    CHECK_EQ(bits.count(), (size_t) 0);
}

TEST(stremio_watched_writes_what_it_reads_native6) {
    std::vector<std::string> ids = episodes("tt0000001", 1, 20);
    stremiowatched::Bitfield bits(ids);
    CHECK(bits.set("tt0000001:1:2", true));
    CHECK(bits.set("tt0000001:1:11", true));
    CHECK(!bits.set("tt9999999:1:1", true));   // not in the list: ignored
    const std::string text = bits.text();
    CHECK(text.rfind("tt0000001:1:11:11:", 0) == 0);   // anchor = last watched, length = its 1-based place
    stremiowatched::Bitfield back;
    CHECK(stremiowatched::Bitfield::read(text, ids, back));
    CHECK_EQ(back.count(), (size_t) 2);
    CHECK(back.watched("tt0000001:1:2") && back.watched("tt0000001:1:11") && !back.watched("tt0000001:1:1"));
    // a new episode appended after the anchor keeps every mark in place
    std::vector<std::string> longer = episodes("tt0000001", 1, 21);
    CHECK(stremiowatched::Bitfield::read(text, longer, back));
    CHECK_EQ(back.count(), (size_t) 2);
    CHECK(back.watched("tt0000001:1:11") && !back.watched("tt0000001:1:21"));
    // nothing watched / an empty list: stremio-core's "undefined:1:eJwDAAAAAAE=" for the empty one
    CHECK_EQ(stremiowatched::Bitfield().text(), std::string("undefined:1:eJwDAAAAAAE="));
    CHECK(stremiowatched::Bitfield(ids).text().rfind("tt0000001:1:1:1:", 0) == 0);
    // unmarking
    CHECK(back.set("tt0000001:1:11", false));
    CHECK(back.text().rfind("tt0000001:1:2:2:", 0) == 0);
}

TEST(stremio_watched_refuses_damaged_fields_native6) {
    std::vector<std::string> ids = episodes("tt0000001", 1, 4);
    stremiowatched::Bitfield bits;
    CHECK(!stremiowatched::Bitfield::read("", ids, bits));
    CHECK(!stremiowatched::Bitfield::read("tt0000001:1:1", ids, bits));            // no bits (":" in the id only)
    CHECK(!stremiowatched::Bitfield::read("tt0000001:1:1:x:eJyTBwAAIAAg", ids, bits));   // length not a number
    CHECK(!stremiowatched::Bitfield::read("tt0000001:1:1:1:not-base64", ids, bits));
    CHECK(!stremiowatched::Bitfield::read("tt0000001:1:1:1:Zm9vYg==", ids, bits));        // base64, not zlib
    CHECK(!stremiowatched::Bitfield::read("tt0000001:1:1:1:eJyTBwAA", ids, bits));        // zlib cut short
    CHECK_EQ(bits.count(), (size_t) 0);
    // a zlib stream that would expand past the limit is refused, not allocated
    std::string huge(1u << 18, '\xff'), packed;
    CHECK(stremiowatched::compress(huge, packed));
    CHECK(!stremiowatched::Bitfield::read("tt0000001:1:1:1:" + stremiowatched::base64Encode(packed), ids, bits));
}

TEST(stremio_watched_order_is_stremio_cores_native6) {
    std::vector<stremiowatched::VideoKey> v(5);
    v[0].id = "s1e2"; v[0].season = 1; v[0].episode = 2;
    v[1].id = "s0e1"; v[1].season = 0; v[1].episode = 1;
    v[2].id = "s1e1"; v[2].season = 1; v[2].episode = 1;
    v[3].id = "plain-late"; v[3].releasedMs = 2000;   // no numbers: sorted first, by release
    v[4].id = "plain-early"; v[4].releasedMs = 1000;
    std::vector<std::string> order = stremiowatched::orderedIds(v);
    CHECK_EQ(order.size(), (size_t) 5);
    CHECK_EQ(order[0], std::string("plain-early"));
    CHECK_EQ(order[1], std::string("plain-late"));
    CHECK_EQ(order[2], std::string("s0e1"));
    CHECK_EQ(order[3], std::string("s1e1"));
    CHECK_EQ(order[4], std::string("s1e2"));

    // from a meta answer: the parser's order of episodes, then stremio-core's order of the account's positions
    const char *meta = R"({"meta":{"id":"tt0000002","type":"series","name":"X","videos":[
        {"id":"tt0000002:2:1","season":2,"episode":1,"released":"2020-02-01T00:00:00.000Z"},
        {"id":"tt0000002:1:2","season":1,"episode":2,"released":"2020-01-08T00:00:00.000Z"},
        {"id":"tt0000002:1:1","season":1,"episode":1,"released":"2020-01-01T00:00:00.000Z"},
        {"id":"tt0000002:0:1","season":0,"episode":1}]}})";
    iptv::SeriesInfo info;
    CHECK(stremio::parseSeriesMeta(meta, info));
    std::vector<std::string> ids = stremiowatched::watchedOrder(info);
    CHECK_EQ(ids.size(), (size_t) 4);
    CHECK_EQ(ids[0], std::string("tt0000002:0:1"));
    CHECK_EQ(ids[1], std::string("tt0000002:1:1"));
    CHECK_EQ(ids[2], std::string("tt0000002:1:2"));
    CHECK_EQ(ids[3], std::string("tt0000002:2:1"));
}

TEST(stremio_watched_field_kept_through_the_library_native6) {
    // the account's field is read, compared and written back untouched; an item without one gets none
    const char *body = R"({"result":[{"_id":"tt0000003","name":"Y","type":"series","removed":false,"temp":false,
        "_ctime":"2026-01-01T00:00:00.000Z","_mtime":"2026-01-02T00:00:00.000Z",
        "state":{"lastWatched":null,"timeWatched":0,"timeOffset":0,"overallTimeWatched":0,"timesWatched":0,
                 "flaggedWatched":0,"duration":0,"video_id":null,"watched":"tt0000003:1:1:1:eJxjBAAAAgAC","noNotif":false}},
        {"_id":"tt0000004","name":"Z","type":"movie","removed":false,"temp":false,
        "_ctime":"2026-01-01T00:00:00.000Z","_mtime":"2026-01-02T00:00:00.000Z",
        "state":{"lastWatched":null,"timeWatched":0,"timeOffset":0,"overallTimeWatched":0,"timesWatched":0,
                 "flaggedWatched":0,"duration":0,"video_id":null,"watched":null,"noNotif":false}}]})";
    std::vector<stremio_api::LibraryItem> items;
    json::Value root;
    CHECK(json::parse(body, root));
    CHECK(stremio_api::parseLibrary(root["result"], items));
    CHECK_EQ(items.size(), (size_t) 2);
    CHECK_EQ(items[0].state.watched, std::string("tt0000003:1:1:1:eJxjBAAAAgAC"));
    CHECK_EQ(items[1].state.watched, std::string());
    json::Value a = stremio_api::toJson(items[0]);
    CHECK_EQ(a["state"]["watched"].asString(), std::string("tt0000003:1:1:1:eJxjBAAAAgAC"));
    json::Value b = stremio_api::toJson(items[1]);
    CHECK(b["state"]["watched"].isNull());   // the account's own null stays null
    stremio_api::LibraryItem changed = items[0];
    CHECK(stremio_api::sameExceptMtime(changed, items[0]));
    changed.state.watched = "tt0000003:1:2:2:eJxjAgAAAwAD";
    CHECK(!stremio_api::sameExceptMtime(changed, items[0]));   // a marked episode is a change to push
}

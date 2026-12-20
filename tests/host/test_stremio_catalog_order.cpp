// 1.1.0: a Stremio account's catalog order, hidden catalogs and custom names on the board (iptv/stremio_catalog_order.h),
// read as stremio-core 5cddc90 reads premiumPrefs.catalogWeights, never written; kept in the Stremio source's data
// (app/stremio_hub.h) and applied to Movies / Series (stremio_order::arrange).

#include <string>
#include <vector>

#include "check.h"
#include "../../src/app/stremio_hub.h"
#include "../../src/core/json.h"
#include "../../src/iptv/stremio_catalog_order.h"

namespace {
    json::Value user(const std::string &text) {
        json::Value v;
        json::parse(text, v);
        return v;
    }

    // 2026-12-20T00:00:00Z
    const int64_t NOW_MS = 1797724800000LL;

    // Cinemeta-like: two board catalogs, one with a required genre (not on the board; counted by the legacy rule),
    // a search-only one (on neither), one that lists only with lastVideosIds (Stremio's calendar: never on the board)
    const char *CINEMETA = R"({"id":"cinemeta","name":"Cinemeta","resources":["catalog","meta"],"types":["movie","series"],
        "catalogs":[{"type":"movie","id":"top","name":"Popular","extra":[{"name":"genre"},{"name":"skip"}]},
                    {"type":"movie","id":"year","name":"New","extra":[{"name":"genre","isRequired":true}]},
                    {"type":"series","id":"top","name":"Popular","extra":[{"name":"skip"}]},
                    {"type":"movie","id":"search","name":"Search","extra":[{"name":"search","isRequired":true}]},
                    {"type":"series","id":"last","name":"Last","extra":[{"name":"lastVideosIds","isRequired":false}]},
                    {"type":"movie","id":"top","name":"Duplicate"}]})";
    // legacy manifest form, a channel catalog (counted: stremio-core numbers every type)
    const char *OTHER = R"({"id":"other","name":"Other","resources":[{"name":"catalog","types":["movie"]}],
        "catalogs":[{"type":"channel","id":"yt","name":"Channels"},
                    {"type":"movie","id":"trending","name":"Trending","extraSupported":["skip","genre"]},
                    {"type":"movie","id":"needs","name":"Needs","extraSupported":["genre"],"extraRequired":["genre"]}]})";
    // streams only: no board catalogs even if it declared one
    const char *STREAMS = R"({"id":"streams","name":"Streams","resources":["stream"],
        "catalogs":[{"type":"movie","id":"x","name":"X"}]})";

    std::vector<stremio_order::AddonManifest> account() {
        return {{"https://a.example/manifest.json", CINEMETA}, {"https://s.example/manifest.json", STREAMS},
                {"https://o.example/manifest.json", OTHER}};
    }

    std::string A(const char *type, const char *id) { return stremio_order::key("https://a.example/manifest.json", type, id); }

    std::string O(const char *type, const char *id) { return stremio_order::key("https://o.example/manifest.json", type, id); }
}

TEST(stremio_order_board_numbering_follows_stremio_core) {
    std::vector<std::string> k = stremio_order::boardKeys(account());
    // the account's add-on order, each manifest's catalog order; required extra, lastVideosIds, a repeated
    // (id, type) and a streams-only add-on left out; every type counted
    CHECK_EQ(k.size(), (size_t) 4);
    CHECK_EQ(k[0], A("movie", "top"));
    CHECK_EQ(k[1], A("series", "top"));
    CHECK_EQ(k[2], O("channel", "yt"));
    CHECK_EQ(k[3], O("movie", "trending"));
    // the older count: catalogs with a required extra stay unless the required one is "search"
    std::vector<std::string> legacy = stremio_order::boardKeys(account(), true);
    CHECK_EQ(legacy.size(), (size_t) 6);
    CHECK_EQ(legacy[1], A("movie", "year"));
    CHECK_EQ(legacy[5], O("movie", "needs"));
}

TEST(stremio_order_reads_the_account_only_when_allowed) {
    const std::string weights = R"("premiumPrefs":{"catalogWeights":{"board":[2,[-1,"Mine"],3,4],"search":[],"streams":[1]}})";
    stremio_order::Weights w;
    // Stremio Premium until later: read
    CHECK(stremio_order::fromUser(user(R"({"_id":"u","premium_expire":"2027-01-01T00:00:00.000Z",)" + weights + "}"), NOW_MS, w));
    CHECK_EQ(w.board.size(), (size_t) 4);
    CHECK_EQ(w.board[1].id, -1);
    CHECK(w.board[1].titled && w.board[1].title == "Mine");
    CHECK(!w.board[0].titled);
    // expired, no features: Stremio's apps ignore the weights, so does V7
    CHECK(!stremio_order::fromUser(user(R"({"_id":"u","premium_expire":"2026-01-01T00:00:00Z",)" + weights + "}"), NOW_MS, w));
    CHECK(w.board.empty());
    CHECK(!stremio_order::fromUser(user(R"({"_id":"u","premium_expire":null,)" + weights + "}"), NOW_MS, w));
    // the catalogWeights feature (a complete UserFeatures)
    CHECK(stremio_order::fromUser(user(R"({"_id":"u","features":{"profiles":1,"catalogWeights":true,"streamPresets":false,"downloads":false},)" + weights + "}"), NOW_MS, w));
    CHECK(!stremio_order::fromUser(user(R"({"_id":"u","features":{"profiles":1,"catalogWeights":false,"streamPresets":false,"downloads":false},)" + weights + "}"), NOW_MS, w));
    // DefaultOnError: an incomplete features object is no features
    CHECK(!stremio_order::fromUser(user(R"({"_id":"u","features":{"catalogWeights":true},)" + weights + "}"), NOW_MS, w));
    // unreadable weights: nothing (serde refuses the whole value)
    const std::string premium = R"({"_id":"u","premium_expire":"2027-01-01T00:00:00Z",)";
    CHECK(!stremio_order::fromUser(user(premium + R"("premiumPrefs":{"catalogWeights":{"board":[1,"x"],"search":[],"streams":[]}}})"), NOW_MS, w));
    CHECK(!stremio_order::fromUser(user(premium + R"("premiumPrefs":{"catalogWeights":{"board":[1.5],"search":[],"streams":[]}}})"), NOW_MS, w));
    CHECK(!stremio_order::fromUser(user(premium + R"("premiumPrefs":{"catalogWeights":{"board":[1]}}})"), NOW_MS, w));
    CHECK(!stremio_order::fromUser(user(premium + R"("premiumPrefs":null})"), NOW_MS, w));
    CHECK(!stremio_order::fromUser(user(premium + R"("email":"e"})"), NOW_MS, w));
}

TEST(stremio_order_applies_order_hidden_and_titles) {
    stremio_order::Weights none;
    auto plain = stremio_order::board(account(), none);
    CHECK_EQ(plain.size(), (size_t) 4);
    CHECK_EQ(plain[A("movie", "top")].position, (size_t) 0);
    CHECK_EQ(plain[O("movie", "trending")].position, (size_t) 3);

    stremio_order::Weights w;
    w.board = {{4, false, ""}, {-1, true, "Mine"}, {2, false, ""}, {3, true, "Videos"}};
    auto looks = stremio_order::board(account(), w);
    CHECK_EQ(looks[O("movie", "trending")].position, (size_t) 0);
    CHECK(looks[A("movie", "top")].hidden);
    CHECK_EQ(looks[A("movie", "top")].title, std::string("Mine"));
    CHECK_EQ(looks[A("series", "top")].position, (size_t) 2);
    CHECK(!looks[A("series", "top")].hidden);
    CHECK_EQ(looks[O("channel", "yt")].title, std::string("Videos"));

    // an unknown id changes nothing; a catalog without a weight keeps its place (as stremio-core: no reset)
    w.board = {{9, false, ""}, {2, false, ""}};
    looks = stremio_order::board(account(), w);
    CHECK_EQ(looks[A("series", "top")].position, (size_t) 1);
    CHECK_EQ(looks[A("movie", "top")].position, (size_t) 0);
    CHECK(!looks[A("movie", "top")].hidden);
}

TEST(stremio_order_migrates_the_older_numbering) {
    // weights saved when the required-genre catalogs were counted (6 catalogs): New (2) and Needs (6) are gone now
    stremio_order::Weights w;
    w.board = {{5, false, ""}, {1, false, ""}, {-3, false, ""}, {4, true, "Ch"}, {2, false, ""}, {6, false, ""}};
    auto looks = stremio_order::board(account(), w);
    // all-or-nothing: the 6 legacy weights become 4 (the two catalogs gone are dropped); 4 = the current count, so
    // the renumbered weights are used: [4, 1, -2, [3, "Ch"]]
    CHECK_EQ(looks[O("movie", "trending")].position, (size_t) 0);
    CHECK_EQ(looks[A("movie", "top")].position, (size_t) 1);
    CHECK(looks[A("series", "top")].hidden);
    CHECK_EQ(looks[O("channel", "yt")].title, std::string("Ch"));
    CHECK_EQ(looks[O("channel", "yt")].position, (size_t) 3);
    // weights that fit neither count: used as they are (ids 5 and 6 are unknown: ignored)
    w.board = {{5, false, ""}, {2, false, ""}};
    looks = stremio_order::board(account(), w);
    CHECK_EQ(looks[A("series", "top")].position, (size_t) 1);
}

TEST(stremio_order_arrange_for_the_lists) {
    stremio_order::Weights w;
    w.board = {{4, false, ""}, {-1, false, ""}, {2, true, "Shows"}, {3, false, ""}};
    auto looks = stremio_order::board(account(), w);
    // V7 lists: the account's movie catalogs, then a console add-on's
    std::vector<std::string> keys = {A("movie", "top"), O("movie", "trending"),
                                     stremio_order::key("https://console.example/manifest.json", "movie", "c"), A("series", "top")};
    auto placed = stremio_order::arrange(keys, looks);
    CHECK_EQ(placed.size(), (size_t) 3);   // the hidden one left out
    CHECK_EQ(placed[0].index, (size_t) 1);  // trending first
    CHECK_EQ(placed[1].index, (size_t) 3);
    CHECK_EQ(placed[1].title, std::string("Shows"));
    CHECK_EQ(placed[2].index, (size_t) 2);  // unknown to the board: after
    // no weights: the account's add-on and catalog order (Stremio's numbering), the console's add-on after it
    placed = stremio_order::arrange(keys, stremio_order::board(account(), stremio_order::Weights()));
    CHECK_EQ(placed.size(), (size_t) 4);
    CHECK_EQ(placed[0].index, (size_t) 0);
    CHECK_EQ(placed[1].index, (size_t) 3);
    CHECK_EQ(placed[2].index, (size_t) 1);
    CHECK_EQ(placed[3].index, (size_t) 2);
    CHECK(placed[0].title.empty());
    // nothing known at all (an add-on source): unchanged
    placed = stremio_order::arrange(keys, {});
    CHECK_EQ(placed.size(), (size_t) 4);
    CHECK_EQ(placed[2].index, (size_t) 2);
}

TEST(stremio_order_kept_in_the_source_data) {
    stremio_order::Weights w;
    w.board = {{2, false, ""}, {-1, true, "My \"list\""}};
    stremio_order::Weights back;
    CHECK(stremio_order::fromJson(stremio_order::toJson(w), back));
    CHECK_EQ(back.board.size(), (size_t) 2);
    CHECK_EQ(back.board[1].title, std::string("My \"list\""));
    CHECK_EQ(back.board[1].id, -1);

    hub::HubData d;
    std::vector<stremio_api::Descriptor> acc(2);
    acc[0].transportUrl = "https://a.example/manifest.json";
    acc[0].manifestJson = CINEMETA;
    acc[1].transportUrl = "https://o.example/manifest.json";
    acc[1].manifestJson = OTHER;
    d.mergeAccount(acc);
    d.addConsole("https://console.example/manifest.json", OTHER);
    d.boardWeights.board = {{3, false, ""}, {1, false, ""}, {2, false, ""}};
    hub::HubData e;
    CHECK(e.deserialize(d.serialize()));
    CHECK_EQ(e.boardWeights.board.size(), (size_t) 3);
    auto looks = e.boardLooks();
    // the account's add-ons only (Stremio knows nothing of the console's)
    CHECK_EQ(looks.size(), (size_t) 4);
    CHECK_EQ(looks[O("channel", "yt")].position, (size_t) 0);
    CHECK(looks.count(stremio_order::key("https://console.example/manifest.json", "movie", "trending")) == 0);
    // no weights: not written at all; signing out forgets them
    e.dropAccount();
    CHECK(e.boardWeights.board.empty());
    CHECK(e.serialize().find("boardOrder") == std::string::npos);
}

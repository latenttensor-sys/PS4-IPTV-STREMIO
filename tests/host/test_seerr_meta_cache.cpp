#include <cstdlib>
#include <string>

#include "check.h"
#include "../../src/platform/fs.h"
#include "../../src/storage/seerr_meta_cache.h"

namespace {
    std::string tempCachePath(const char *name) {
        const char *base = std::getenv("PS4IPTV_TEST_TMP");
        std::string dir = fs::join(base ? base : ".", "seerr_meta_cache_test");
        fs::ensureDir(dir);
        std::string path = fs::join(dir, name);
        fs::removeFile(path);
        fs::removeFile(path + ".bak");
        fs::removeFile(path + ".tmp");
        return path;
    }
}

TEST(seerr_meta_cache_key_of) {
    CHECK_EQ(seerr::MetaCache::keyOf(false, 550), std::string("movie:550"));
    CHECK_EQ(seerr::MetaCache::keyOf(true, 1396), std::string("tv:1396"));
}

TEST(seerr_meta_cache_roundtrip_and_missing) {
    const std::string path = tempCachePath("roundtrip.json");
    seerr::MetaCache cache;
    CHECK_EQ(cache.size(), (size_t) 0);
    CHECK(cache.find(false, 550) == nullptr);

    seerr::CachedMeta movie;
    movie.title = "Fight Club";
    movie.year = 1999;
    movie.posterPath = "/pB8BM7pdSp6B6Ih7QZ4DrQ3PmJK.jpg";
    movie.updatedAt = 1700000001;
    cache.put(false, 550, movie);

    seerr::CachedMeta tv;
    tv.title = "Breaking Bad";
    tv.year = 2008;
    tv.posterPath = "/ggFHVNu6YYI5L9pCfOacjizRGt.jpg";
    tv.updatedAt = 1700000002;
    cache.put(true, 1396, tv);

    CHECK_EQ(cache.size(), (size_t) 2);
    CHECK(cache.save(path));
    CHECK(fs::exists(path));

    seerr::MetaCache loaded;
    CHECK(loaded.load(path));
    CHECK_EQ(loaded.size(), (size_t) 2);

    const seerr::CachedMeta *m = loaded.find(false, 550);
    CHECK(m != nullptr);
    if (m) {
        CHECK_EQ(m->title, std::string("Fight Club"));
        CHECK_EQ(m->year, 1999);
        CHECK_EQ(m->posterPath, std::string("/pB8BM7pdSp6B6Ih7QZ4DrQ3PmJK.jpg"));
        CHECK_EQ(m->updatedAt, (int64_t) 1700000001);
    }

    const seerr::CachedMeta *t = loaded.find(true, 1396);
    CHECK(t != nullptr);
    if (t) {
        CHECK_EQ(t->title, std::string("Breaking Bad"));
        CHECK_EQ(t->year, 2008);
        CHECK_EQ(t->posterPath, std::string("/ggFHVNu6YYI5L9pCfOacjizRGt.jpg"));
        CHECK_EQ(t->updatedAt, (int64_t) 1700000002);
    }

    // Wrong media type or missing ID returns nullptr
    CHECK(loaded.find(true, 550) == nullptr);
    CHECK(loaded.find(false, 1396) == nullptr);
    CHECK(loaded.find(false, 999999) == nullptr);
}

TEST(seerr_meta_cache_missing_and_corrupt_recovery) {
    const std::string missingPath = tempCachePath("does_not_exist.json");
    seerr::MetaCache cache;
    CHECK(!cache.load(missingPath));
    CHECK_EQ(cache.size(), (size_t) 0);

    // Invalid JSON
    const std::string badJsonPath = tempCachePath("corrupt.json");
    CHECK(fs::writeFileAtomic(badJsonPath, "{not valid json"));
    CHECK(!cache.load(badJsonPath));
    CHECK_EQ(cache.size(), (size_t) 0);

    // Unsupported version
    const std::string badVerPath = tempCachePath("bad_version.json");
    CHECK(fs::writeFileAtomic(badVerPath, "{\"version\":2,\"entries\":{}}"));
    CHECK(!cache.load(badVerPath));
    CHECK_EQ(cache.size(), (size_t) 0);

    // Valid version 1 with mix of valid and corrupt entries
    const std::string mixedPath = tempCachePath("mixed.json");
    const std::string mixedJson =
        "{\"version\":1,\"entries\":{"
        "\"movie:100\":{\"title\":\"Valid Movie\",\"year\":2020,\"posterPath\":\"/a.jpg\",\"updatedAt\":10},"
        "\"movie:101\":{\"title\":\"\",\"year\":2021},"
        "\"movie:102\":\"not_an_object\","
        "\"bad:103\":{\"title\":\"Bad Prefix\"},"
        "\"movie:-5\":{\"title\":\"Negative Id\"},"
        "\"tv:abc\":{\"title\":\"Non Numeric Id\"},"
        "\"tv:200\":{\"title\":\"Valid Show\",\"year\":2022,\"updatedAt\":20}"
        "}}";
    CHECK(fs::writeFileAtomic(mixedPath, mixedJson));
    CHECK(cache.load(mixedPath));
    CHECK_EQ(cache.size(), (size_t) 2);
    CHECK(cache.find(false, 100) != nullptr);
    CHECK(cache.find(true, 200) != nullptr);
    CHECK(cache.find(false, 101) == nullptr);
    CHECK(cache.find(false, 102) == nullptr);
}

TEST(seerr_meta_cache_rejects_invalid_inputs) {
    seerr::MetaCache cache;
    seerr::CachedMeta valid;
    valid.title = "Valid";
    valid.year = 2024;
    valid.updatedAt = 100;

    cache.put(false, 0, valid);
    cache.put(false, -42, valid);
    cache.put(true, -1, valid);

    seerr::CachedMeta emptyTitle;
    emptyTitle.year = 2024;
    emptyTitle.updatedAt = 100;
    cache.put(false, 123, emptyTitle);
    cache.put(true, 456, emptyTitle);

    CHECK_EQ(cache.size(), (size_t) 0);
    CHECK(cache.find(false, 0) == nullptr);
    CHECK(cache.find(false, -42) == nullptr);
    CHECK(cache.find(false, 123) == nullptr);
}

TEST(seerr_meta_cache_bounded_eviction) {
    seerr::MetaCache cache;
    for (int64_t i = 1; i <= 2000; ++i) {
        seerr::CachedMeta m;
        m.title = "Item " + std::to_string(i);
        m.year = 2000;
        m.updatedAt = i;
        cache.put(false, i, m);
    }
    CHECK_EQ(cache.size(), (size_t) 2000);
    CHECK(cache.find(false, 1) != nullptr);

    // Updating an existing key at capacity must not evict other entries
    seerr::CachedMeta updated;
    updated.title = "Item 2 Updated";
    updated.year = 2025;
    updated.updatedAt = 9999;
    cache.put(false, 2, updated);
    CHECK_EQ(cache.size(), (size_t) 2000);
    CHECK(cache.find(false, 1) != nullptr);
    CHECK_EQ(cache.find(false, 2)->title, std::string("Item 2 Updated"));

    // Inserting a new key at capacity evicts the oldest updatedAt (tmdbId=1, updatedAt=1)
    seerr::CachedMeta newest;
    newest.title = "Newest";
    newest.year = 2026;
    newest.updatedAt = 10000;
    cache.put(true, 3000, newest);
    CHECK_EQ(cache.size(), (size_t) 2000);
    CHECK(cache.find(false, 1) == nullptr);
    CHECK(cache.find(true, 3000) != nullptr);
    CHECK_EQ(cache.find(true, 3000)->title, std::string("Newest"));
}

#ifndef PS4IPTV_STORAGE_SEERR_META_CACHE_H
#define PS4IPTV_STORAGE_SEERR_META_CACHE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace seerr {

    struct CachedMeta {
        std::string title;
        int year = 0;
        std::string posterPath;
        int64_t updatedAt = 0;
    };

    class MetaCache {
    public:
        static std::string keyOf(bool isTv, int64_t tmdbId);
        bool load(const std::string &path);
        bool save(const std::string &path) const;
        const CachedMeta *find(bool isTv, int64_t tmdbId) const;
        void put(bool isTv, int64_t tmdbId, const CachedMeta &meta);
        size_t size() const { return entries.size(); }

    private:
        std::unordered_map<std::string, CachedMeta> entries;
    };
}

#endif

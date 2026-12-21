#include "seerr_meta_cache.h"

#include <cstdlib>
#include <utility>

#include "../core/json.h"
#include "../platform/fs.h"

namespace seerr {

    namespace {
        constexpr int FORMAT_VERSION = 1;
        constexpr size_t MAX_ENTRIES = 2000;
        constexpr size_t MAX_FILE_BYTES = 4 * 1024 * 1024;

        bool isValidKey(const std::string &key) {
            size_t prefixLen = 0;
            if (key.compare(0, 6, "movie:") == 0) {
                prefixLen = 6;
            } else if (key.compare(0, 3, "tv:") == 0) {
                prefixLen = 3;
            } else {
                return false;
            }
            if (key.size() <= prefixLen) {
                return false;
            }
            for (size_t i = prefixLen; i < key.size(); ++i) {
                if (key[i] < '0' || key[i] > '9') {
                    return false;
                }
            }
            char *end = nullptr;
            long long id = std::strtoll(key.c_str() + prefixLen, &end, 10);
            return end != nullptr && *end == '\0' && id > 0;
        }
    }

    std::string MetaCache::keyOf(bool isTv, int64_t tmdbId) {
        return std::string(isTv ? "tv:" : "movie:") + std::to_string(tmdbId);
    }

    bool MetaCache::load(const std::string &path) {
        entries.clear();
        if (path.empty() || !fs::exists(path)) {
            return false;
        }
        std::string text;
        if (!fs::readFile(path, text, MAX_FILE_BYTES)) {
            return false;
        }
        json::Value root;
        if (!json::parse(text, root) || !root.isObject()) {
            return false;
        }
        if (root["version"].asInt(0) != FORMAT_VERSION) {
            return false;
        }
        const json::Value &map = root["entries"];
        if (!map.isObject()) {
            return false;
        }
        for (const auto &kv : map.members()) {
            if (!isValidKey(kv.first) || !kv.second.isObject()) {
                continue;
            }
            CachedMeta meta;
            meta.title = kv.second["title"].asString("");
            if (meta.title.empty()) {
                continue;
            }
            meta.year = static_cast<int>(kv.second["year"].asInt(0));
            meta.posterPath = kv.second["posterPath"].asString("");
            meta.updatedAt = kv.second["updatedAt"].asInt(0);
            entries[kv.first] = std::move(meta);
        }
        while (entries.size() > MAX_ENTRIES) {
            auto oldest = entries.begin();
            for (auto it = entries.begin(); it != entries.end(); ++it) {
                if (it->second.updatedAt < oldest->second.updatedAt) {
                    oldest = it;
                }
            }
            entries.erase(oldest);
        }
        return true;
    }

    bool MetaCache::save(const std::string &path) const {
        if (path.empty()) {
            return false;
        }
        const size_t slash = path.find_last_of("/\\");
        if (slash != std::string::npos && slash > 0) {
            std::string dir = path.substr(0, slash);
            if (!(dir.size() == 2 && dir[1] == ':')) {
                if (!fs::ensureDir(dir)) {
                    return false;
                }
            }
        }
        json::Value root = json::Value::makeObject();
        root.set("version", json::Value::makeInt(FORMAT_VERSION));
        json::Value map = json::Value::makeObject();
        for (const auto &kv : entries) {
            json::Value item = json::Value::makeObject();
            item.set("title", json::Value::makeString(kv.second.title));
            item.set("year", json::Value::makeInt(kv.second.year));
            if (!kv.second.posterPath.empty()) {
                item.set("posterPath", json::Value::makeString(kv.second.posterPath));
            }
            item.set("updatedAt", json::Value::makeInt(kv.second.updatedAt));
            map.set(kv.first, std::move(item));
        }
        root.set("entries", std::move(map));
        return fs::writeFileAtomic(path, json::write(root, false));
    }

    const CachedMeta *MetaCache::find(bool isTv, int64_t tmdbId) const {
        if (tmdbId <= 0) {
            return nullptr;
        }
        auto it = entries.find(keyOf(isTv, tmdbId));
        return it == entries.end() ? nullptr : &it->second;
    }

    void MetaCache::put(bool isTv, int64_t tmdbId, const CachedMeta &meta) {
        if (tmdbId <= 0 || meta.title.empty()) {
            return;
        }
        const std::string key = keyOf(isTv, tmdbId);
        if (entries.find(key) == entries.end()) {
            while (entries.size() >= MAX_ENTRIES) {
                auto oldest = entries.begin();
                for (auto it = entries.begin(); it != entries.end(); ++it) {
                    if (it->second.updatedAt < oldest->second.updatedAt) {
                        oldest = it;
                    }
                }
                entries.erase(oldest);
            }
        }
        entries[key] = meta;
    }

}

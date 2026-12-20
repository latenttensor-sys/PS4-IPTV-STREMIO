#include "iptv/stremio_catalog_order.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>
#include <utility>

#include "core/json.h"
#include "iptv/stremio_api.h"

namespace stremio_order {

    namespace {

        constexpr size_t MAX_WEIGHTS = 2000;   // a bound for the saved copy (Stremio's own limit is the add-ons')

        // an integer that fits an i32 (stremio-core's CatalogWeight id)
        bool readId(const json::Value &v, int &out) {
            if (!v.isNumber()) {
                return false;
            }
            double d = v.asDouble(0);
            if (!(d >= -2147483647.0 && d <= 2147483647.0) || d != std::floor(d)) {
                return false;
            }
            out = (int) d;
            return true;
        }

        // CatalogWeight: n | [n, "title"] (untagged)
        bool readWeight(const json::Value &v, Weight &out) {
            out = Weight();
            if (readId(v, out.id)) {
                return true;
            }
            if (v.isArray() && v.size() == 2 && readId(v.at(0), out.id) && v.at(1).isString()) {
                out.titled = true;
                out.title = v.at(1).asString();
                return true;
            }
            return false;
        }

        // a Vec<CatalogWeight>: one unreadable entry makes the whole value unreadable (serde)
        bool readWeights(const json::Value &v, std::vector<Weight> &out) {
            out.clear();
            if (!v.isArray()) {
                return false;
            }
            for (const auto &e: v.items()) {
                Weight w;
                if (!readWeight(e, w) || out.size() >= MAX_WEIGHTS) {
                    out.clear();
                    return false;
                }
                out.push_back(std::move(w));
            }
            return true;
        }

        // UserFeatures {profiles: u32, catalogWeights, streamPresets, downloads: bool}; DefaultOnError: anything
        // else is no features at all
        bool featureCatalogWeights(const json::Value &user) {
            const json::Value &f = user["features"];
            if (!f.isObject()) {
                return false;
            }
            const json::Value &profiles = f["profiles"];
            if (!profiles.isNumber() || profiles.asDouble(-1) < 0 || profiles.asDouble(0) != std::floor(profiles.asDouble(0))
                || profiles.asDouble(0) > 4294967295.0) {
                return false;
            }
            for (const char *name: {"catalogWeights", "streamPresets", "downloads"}) {
                if (!f[name].isBool()) {
                    return false;
                }
            }
            return f["catalogWeights"].asBool(false);
        }

        // premium_expire later than now (User::has_premium)
        bool premium(const json::Value &user, int64_t nowMs) {
            const json::Value &e = user["premium_expire"];
            if (!e.isString()) {
                return false;
            }
            int64_t at = stremio_api::parseIsoTime(e.asString());
            return at > 0 && at > nowMs;
        }

        // one catalog of a manifest, as stremio-core reads it
        struct ManifestCatalog {
            std::string type;
            std::string id;
            bool full = false;                      // an "extra" array (else extraRequired / extraSupported)
            std::vector<std::pair<std::string, bool>> props;   // name, required (Full; Short: the supported ones)
            bool shortRequiredAny = false;          // Short: extraRequired not empty
        };

        bool parseCatalog(const json::Value &c, ManifestCatalog &out) {
            if (!c.isObject() || !c["id"].isString() || !c["type"].isString()) {
                return false;
            }
            out.type = c["type"].asString();
            out.id = c["id"].asString();
            if (c.has("extra") && c["extra"].isArray()) {
                out.full = true;
                for (const auto &e: c["extra"].items()) {
                    if (!e.isObject() || !e["name"].isString()) {
                        continue;
                    }
                    out.props.emplace_back(e["name"].asString(), e["isRequired"].asBool(false));
                }
            } else {
                std::set<std::string> required;
                for (const auto &e: c["extraRequired"].items()) {
                    if (e.isString()) {
                        required.insert(e.asString());
                    }
                }
                out.shortRequiredAny = !required.empty();
                for (const auto &e: c["extraSupported"].items()) {
                    if (e.isString()) {
                        out.props.emplace_back(e.asString(), required.count(e.asString()) > 0);
                    }
                }
            }
            return true;
        }

        bool anyExtra(const ManifestCatalog &c, std::initializer_list<const char *> names) {
            for (const auto &p: c.props) {
                for (const char *n: names) {
                    if (p.first == n) {
                        return true;
                    }
                }
            }
            return false;
        }

        bool hasRequiredExtra(const ManifestCatalog &c) {
            if (!c.full) {
                return c.shortRequiredAny;
            }
            for (const auto &p: c.props) {
                if (p.second) {
                    return true;
                }
            }
            return false;
        }

        bool extraRequired(const ManifestCatalog &c, const char *name) {
            for (const auto &p: c.props) {
                if (p.first == name && p.second) {
                    return true;
                }
            }
            return false;
        }

        bool boardCatalog(const ManifestCatalog &c, bool legacy) {
            if (anyExtra(c, {"lastVideosIds", "calendarVideosIds"})) {
                return false;
            }
            return legacy ? !extraRequired(c, "search") : !hasRequiredExtra(c);
        }

        // an add-on with a "catalog" or "meta" resource (a resource is a name or {name, ...})
        bool listsOrDetails(const json::Value &manifest) {
            for (const auto &r: manifest["resources"].items()) {
                std::string name = r.isString() ? r.asString() : r["name"].asString();
                if (name == "catalog" || name == "meta") {
                    return true;
                }
            }
            return false;
        }

        // has_catalog_weight_ids: as many weights as catalogs, every |id| in 1..count, none twice
        bool validFor(const std::vector<Weight> &w, size_t count) {
            if (w.size() != count) {
                return false;
            }
            std::set<int> seen;
            for (const auto &x: w) {
                long long a = std::llabs((long long) x.id);
                if (a < 1 || (size_t) a > count || !seen.insert((int) a).second) {
                    return false;
                }
            }
            return true;
        }

        // CatalogWeights::migrate_board_required_extra_catalogs
        void migrate(std::vector<Weight> &board, const std::vector<std::string> &legacy,
                     const std::vector<std::string> &current) {
            if (legacy == current || board.empty() || validFor(board, current.size()) || !validFor(board, legacy.size())) {
                return;
            }
            std::vector<Weight> moved;
            for (const auto &w: board) {
                long long a = std::llabs((long long) w.id);
                const std::string &catalog = legacy[(size_t) a - 1];
                auto at = std::find(current.begin(), current.end(), catalog);
                if (at == current.end()) {
                    continue;
                }
                Weight n = w;
                int id = (int) (at - current.begin()) + 1;
                n.id = w.id < 0 ? -id : id;
                moved.push_back(std::move(n));
            }
            if (moved.size() == current.size()) {
                board = std::move(moved);
            }
        }

    }

    bool fromUser(const json::Value &user, int64_t nowMs, Weights &out) {
        out = Weights();
        if (!user.isObject() || !(premium(user, nowMs) || featureCatalogWeights(user))) {
            return false;
        }
        const json::Value &prefs = user["premiumPrefs"];
        if (!prefs.isObject()) {
            return false;
        }
        const json::Value &cw = prefs["catalogWeights"];
        if (!cw.isObject()) {
            return false;
        }
        // CatalogWeights {board, search, streams}: all three are needed for the value to be read at all
        std::vector<Weight> board, other;
        if (!readWeights(cw["board"], board) || !readWeights(cw["search"], other) || !readWeights(cw["streams"], other)) {
            return false;
        }
        out.board = std::move(board);
        return !out.board.empty();
    }

    std::string toJson(const Weights &w) {
        json::Value list = json::Value::makeArray();
        for (const auto &x: w.board) {
            if (x.titled) {
                json::Value pair = json::Value::makeArray();
                pair.push(json::Value::makeInt(x.id));
                pair.push(json::Value::makeString(x.title));
                list.push(pair);
            } else {
                list.push(json::Value::makeInt(x.id));
            }
        }
        return json::write(list, false);
    }

    bool fromJson(const std::string &text, Weights &out) {
        out = Weights();
        json::Value v;
        if (text.empty() || !json::parse(text, v)) {
            return false;
        }
        return readWeights(v, out.board);
    }

    std::string key(const std::string &url, const std::string &type, const std::string &id) {
        return url + "|" + type + "|" + id;
    }

    std::vector<std::string> boardKeys(const std::vector<AddonManifest> &addons, bool legacy) {
        std::vector<std::string> keys;
        std::set<std::string> seen;
        for (const auto &a: addons) {
            json::Value m;
            if (a.manifestJson.empty() || !json::parse(a.manifestJson, m) || !m.isObject() || !listsOrDetails(m)) {
                continue;
            }
            std::set<std::pair<std::string, std::string>> inManifest;   // Manifest::catalogs: unique by (id, type)
            for (const auto &c: m["catalogs"].items()) {
                ManifestCatalog mc;
                if (!parseCatalog(c, mc) || !inManifest.insert({mc.id, mc.type}).second || !boardCatalog(mc, legacy)) {
                    continue;
                }
                std::string k = key(a.url, mc.type, mc.id);
                if (seen.insert(k).second) {
                    keys.push_back(std::move(k));
                }
            }
        }
        return keys;
    }

    std::map<std::string, Look> board(const std::vector<AddonManifest> &addons, const Weights &w) {
        std::vector<std::string> keys = boardKeys(addons, false);
        std::map<std::string, Look> out;
        // a fresh bucket: each catalog at its place, weight id = place + 1
        for (size_t i = 0; i < keys.size(); i++) {
            out[keys[i]].position = i;
        }
        if (w.board.empty()) {
            return out;
        }
        std::vector<Weight> weights = w.board;
        migrate(weights, boardKeys(addons, true), keys);
        // apply_weights_for_group: each weight finds the catalog with its |id|; an unknown id changes nothing
        for (size_t index = 0; index < weights.size(); index++) {
            long long a = std::llabs((long long) weights[index].id);
            if (a < 1 || (size_t) a > keys.size()) {
                continue;
            }
            Look &look = out[keys[(size_t) a - 1]];
            look.position = index;
            look.hidden = weights[index].id < 0;
            if (weights[index].titled) {
                look.title = weights[index].title;
            }
        }
        return out;
    }

    std::vector<Placed> arrange(const std::vector<std::string> &keys, const std::map<std::string, Look> &looks) {
        struct Row {
            bool known;
            size_t position;
            size_t index;
            std::string title;
        };
        std::vector<Row> rows;
        for (size_t i = 0; i < keys.size(); i++) {
            auto it = looks.find(keys[i]);
            if (it == looks.end()) {
                rows.push_back({false, 0, i, ""});
            } else if (!it->second.hidden) {
                rows.push_back({true, it->second.position, i, it->second.title});
            }
        }
        std::stable_sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
            if (a.known != b.known) {
                return a.known;
            }
            return a.known && a.position < b.position;
        });
        std::vector<Placed> out;
        for (auto &r: rows) {
            out.push_back({r.index, std::move(r.title)});
        }
        return out;
    }

}

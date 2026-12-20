// 1.1.0: a Stremio account's catalog order, hidden catalogs and custom catalog names on the Home board, read (never
// written) as Stremio's own apps read them.
//
// stremio-core (commit 5cddc90aa0a4ad28184422963a2aad42b63fe72c, read 2026-12-20):
//   - getUser's user has premiumPrefs.catalogWeights {board, search, streams}; each entry is a number n or a pair
//     [n, "title"]. |n| is a catalog's weight id, a negative n hides it, the array's order is the display order, the
//     title (when there is one) is the viewer's own name for the catalog (types/content_settings/
//     content_settings_bucket.rs CatalogWeight).
//   - The apps use them only when the account may (Profile::has_feature(catalog_weights)): a Stremio Premium account
//     (premium_expire later than now) or one whose user.features.catalogWeights is true. Otherwise they are ignored.
//   - The weight ids are not stored with the catalogs: at sign-in a fresh bucket numbers the board's catalogs 1, 2, ...
//     in the account's add-on order and each manifest's catalog order (collect_new_catalogs_from_profile: an add-on
//     with a "catalog" or "meta" resource; a catalog with neither a lastVideosIds / calendarVideosIds extra nor a
//     required extra), then the weights are matched to those ids (apply_weights_for_group: position = the weight's
//     index, hidden = its sign, title when given). An older account whose weights counted the catalogs with a
//     required extra (but not a required search) is renumbered first (migrate_board_required_extra_catalogs).
//   - The board shows the catalogs not hidden, sorted (stably) by position.
// V7 reads the board group only (its Movies / Series lists; its search and source lists keep their own rules) and
// never sends anything back (no saveCatalogWeights): the viewer's preferences in the account are never changed.
//
// Pure (no network, no clock of its own), host-tested (tests/host/test_stremio_catalog_order.cpp).

#ifndef PS4IPTV_IPTV_STREMIO_CATALOG_ORDER_H
#define PS4IPTV_IPTV_STREMIO_CATALOG_ORDER_H

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace json {
    class Value;
}

namespace stremio_order {

    struct Weight {
        int id = 0;               // |id| the catalog's weight id; negative: hidden
        bool titled = false;      // [id, "title"]
        std::string title;
    };

    // the board's weights, when the account may use them (else empty)
    struct Weights {
        std::vector<Weight> board;
    };

    // from getUser's result (the user object): premiumPrefs.catalogWeights.board, if the account has the feature at
    // `nowMs` (unix milliseconds). False (and `out` empty) when it has none or may not use them.
    bool fromUser(const json::Value &user, int64_t nowMs, Weights &out);

    // the weights as saved (the hub's file) and back: [n, [n, "title"], ...]
    std::string toJson(const Weights &w);
    bool fromJson(const std::string &text, Weights &out);

    // one add-on of the account, in the account's order: its address and its manifest (as the account saved it)
    struct AddonManifest {
        std::string url;
        std::string manifestJson;
    };

    // what the account says of one board catalog
    struct Look {
        size_t position = 0;      // display order (smaller first; equal: the account's add-on and catalog order)
        bool hidden = false;
        std::string title;        // "" = the manifest's name
    };

    // "<add-on address>|<type>|<catalog id>" (stremio-core's ContentSettingsKey for the board, without its group)
    std::string key(const std::string &url, const std::string &type, const std::string &id);

    // every board catalog of the account's add-ons, with what the weights say of it (no weights: every one in the
    // account's order, none hidden, no title). Keyed by key().
    std::map<std::string, Look> board(const std::vector<AddonManifest> &addons, const Weights &w);

    // where each listed catalog goes: `keys` in V7's own order (the add-ons in use, each one's catalogs in its
    // manifest's order); the result: indices into `keys` in display order, hidden ones left out, each with the name
    // the account gives it ("" = its own). Catalogs the board knows come first, by their position (equal positions
    // keep V7's order, as Stremio's stable sort keeps the add-on order); the others (an add-on added only on the
    // console, a catalog Stremio's board does not list) follow in V7's order.
    struct Placed {
        size_t index = 0;
        std::string title;
    };
    std::vector<Placed> arrange(const std::vector<std::string> &keys, const std::map<std::string, Look> &looks);

    // the board catalogs' keys in stremio-core's numbering (weight id = index + 1); `legacy`: the older count
    // (catalogs with a required extra kept, only a required search left out)
    std::vector<std::string> boardKeys(const std::vector<AddonManifest> &addons, bool legacy = false);

}

#endif // PS4IPTV_IPTV_STREMIO_CATALOG_ORDER_H

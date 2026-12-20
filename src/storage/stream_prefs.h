// The stream that played last per title, and per series (app/stream_choice.h): <dataDir>/stream_choices.json.
// Kept: the add-on's manifest id, the stream's key (a hash of its name / description / file name), its binge group,
// whether it was picked by hand, and when. Never an address (add-on addresses and stream links can carry tokens) and
// never a title. At most MAX_ENTRIES entries; the oldest go first. A damaged file starts empty (it is only a
// convenience); older builds do not know the file.
// NEXT3 §12: the sheet's "Best for this console" order is gone (one automatic order). Its list ("languagesIgnored",
// profile ids, NEXT1-FIX1 §3) is no longer read: a file that has it is saved again without it at the next save; every
// remembered stream stays. Older builds read a file without the list as the default order.

#ifndef PS4IPTV_STORAGE_STREAM_PREFS_H
#define PS4IPTV_STORAGE_STREAM_PREFS_H

#include <map>
#include <set>
#include <string>

#include "../app/stream_choice.h"

class StreamPrefs {

public:

    static constexpr size_t MAX_ENTRIES = 400;

    explicit StreamPrefs(std::string dataDir) : dir(std::move(dataDir)) {}

    void load();

    bool save(std::string *error = nullptr);

    // nullptr when nothing is remembered
    const streamchoice::Remembered *item(const std::string &itemId) const;

    const streamchoice::Remembered *series(const std::string &seriesId) const;

    // a stream played (or was picked) for an item (and its series, "" for a movie)
    void remember(const std::string &itemId, const std::string &seriesId, const streamchoice::Remembered &r);

    // forgets the hand-picked stream of an item (the details page's "Automatic")
    void forget(const std::string &itemId);

    // NEXT3 §12: the file still had the old "Best for this console" list (dropped at the next save)
    bool hadLegacyOrder() const { return legacyOrder; }

    bool dirty() const { return changed; }

    std::string serialize() const;

    bool deserialize(const std::string &text);

    size_t size() const { return entries.size(); }

private:

    void trim();

    std::string dir;
    std::map<std::string, streamchoice::Remembered> entries;   // "i:<item id>" / "s:<series id>"
    bool legacyOrder = false;                                  // NEXT3 §12
    bool changed = false;
};

#endif // PS4IPTV_STORAGE_STREAM_PREFS_H

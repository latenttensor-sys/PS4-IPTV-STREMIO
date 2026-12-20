// NEXT4 §9: when V7 asks the Stremio account for its add-ons and library (host-testable, no platform calls).
//
// The official model (stremio-core development branch, read 2026-12-17): the client pulls the whole add-on collection
// (addonCollectionGet, update: true) at sign-in and when asked to; stremio-web asks at start and on EVERY window focus.
// The answer replaces the account's add-ons when it differs; a failed pull keeps the saved list. There is no
// timestamp-based delta (the answer's lastModified is not used). V7 follows that: a pull at start / source activation,
// when V7 comes back to the front, and when a title is opened after a while, never more than one at a time, never
// in a tight loop after failures, and the saved data stays usable (marked stale) when the account cannot be reached.
#ifndef PS4IPTV_APP_STREMIO_SYNC_POLICY_H
#define PS4IPTV_APP_STREMIO_SYNC_POLICY_H

#include <cstdint>

namespace stremiosync {

    enum class Reason {
        Startup,      // the Stremio source opens (V7's start, or a switch to it)
        Foreground,   // V7 is in front again (PS button / another app): stremio-web's window focus
        TitleOpened,  // a film or episode's sources are asked for
        Manual,       // the user's "Sync now"
        SignedIn      // 1.1.0: a sign-in (a new session key): always pulled, as Manual (no gap, no backoff)
    };

    const char *reasonName(Reason r);   // log text

    constexpr double MIN_GAP = 60;              // seconds: an automatic pull at most this often after a success
    constexpr double FOREGROUND_FRESH = 300;    // back in front: pulled when the last success is older
    constexpr double TITLE_FRESH = 600;         // a title opened: pulled when the last success is older
    constexpr double START_WAIT = 6;            // the source's opening waits at most this long for the pull
    constexpr double BACKOFF_FIRST = 30;        // after a failure, automatic pulls wait 30, 60, 120, ... seconds
    constexpr double BACKOFF_MAX = 600;
    constexpr int64_t STALE_AFTER = 24 * 3600;  // the saved add-ons are called stale after a day without a pull

    struct State {
        double lastAttempt = -1;   // monotonic seconds (-1 = never in this run)
        double lastSuccess = -1;
        int failures = 0;          // failed pulls in a row
        bool inFlight = false;
    };

    // seconds an automatic pull waits after `failures` failures in a row (0 = none)
    double backoff(int failures);

    enum class Decision {
        Start,    // ask the account now
        Join,     // one is on its way: wait for it (no second request)
        Skip      // fresh enough / backing off: use the saved data
    };

    Decision decide(const State &s, Reason r, double now);

    void started(State &s, double now);
    void finished(State &s, bool ok, double now);

    // what the user is told about the saved add-ons: fresh, stale (too old) or failed (the last pull failed)
    enum class Freshness {
        Never,    // never synced (not signed in, or the first pull has not answered)
        Fresh,
        Stale,
        Failed
    };

    Freshness freshness(const State &s, int64_t syncedAtUnix, int64_t nowUnix);
}

#endif // PS4IPTV_APP_STREMIO_SYNC_POLICY_H

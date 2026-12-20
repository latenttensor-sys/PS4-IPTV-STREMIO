#include "stremio_sync_policy.h"

#include <algorithm>

namespace stremiosync {

    const char *reasonName(Reason r) {
        switch (r) {
            case Reason::Startup: return "source opened";
            case Reason::Foreground: return "V7 in front again";
            case Reason::TitleOpened: return "title opened";
            case Reason::Manual: return "asked by the user";
            case Reason::SignedIn: return "signed in";
        }
        return "?";
    }

    double backoff(int failures) {
        if (failures <= 0) {
            return 0;
        }
        double wait = BACKOFF_FIRST;
        for (int i = 1; i < failures && wait < BACKOFF_MAX; i++) {
            wait *= 2;
        }
        return std::min(wait, BACKOFF_MAX);
    }

    Decision decide(const State &s, Reason r, double now) {
        if (s.inFlight) {
            return Decision::Join;
        }
        if (r == Reason::Manual || r == Reason::SignedIn) {
            return Decision::Start;   // the user asked / signed in: always (a failure's backoff does not hold it back)
        }
        if (s.failures > 0 && s.lastAttempt >= 0 && now - s.lastAttempt < backoff(s.failures)) {
            return Decision::Skip;
        }
        if (s.lastSuccess < 0) {
            return Decision::Start;   // nothing pulled in this run yet
        }
        const double age = now - s.lastSuccess;
        if (age < MIN_GAP) {
            return Decision::Skip;
        }
        switch (r) {
            case Reason::Startup: return Decision::Start;
            case Reason::Foreground: return age >= FOREGROUND_FRESH ? Decision::Start : Decision::Skip;
            case Reason::TitleOpened: return age >= TITLE_FRESH ? Decision::Start : Decision::Skip;
            case Reason::Manual:
            case Reason::SignedIn: return Decision::Start;
        }
        return Decision::Skip;
    }

    void started(State &s, double now) {
        s.inFlight = true;
        s.lastAttempt = now;
    }

    void finished(State &s, bool ok, double now) {
        s.inFlight = false;
        if (ok) {
            s.lastSuccess = now;
            s.failures = 0;
        } else {
            s.failures++;
        }
    }

    Freshness freshness(const State &s, int64_t syncedAtUnix, int64_t nowUnix) {
        if (s.failures > 0) {
            return syncedAtUnix > 0 ? Freshness::Failed : Freshness::Never;
        }
        if (syncedAtUnix <= 0) {
            return Freshness::Never;
        }
        return nowUnix - syncedAtUnix > STALE_AFTER ? Freshness::Stale : Freshness::Fresh;
    }
}

// NATIVE6 Stremio source discovery integration test: the app's StremioAccount and StremioService against the stand-in
// in scripts/download-test-server.py, with its discovery account (/_stremiodiscovery: 41 add-ons, the stream add-ons
// after a dozen catalog-only ones and the last one 41st; synthetic hashes and addresses only). A production report:
// one source or none on the console while the same account's TV and phone listed many (mostly torrent add-ons).
//
// Checked: every add-on the account holds is kept (stremio-core has no count limit; V7 kept 40), every enabled add-on
// whose manifest answers "stream" for the type and id is asked once (also one whose saved manifest says
// configurationRequired, as stremio-core asks it, and one whose 40 id prefixes end in "tt"), none other is asked
// (an id prefix it does not have, subtitles, catalogs); the answers arrive one by one, out of order (delayed,
// failing, unreadable, reset), and the list keeps the collection's order; distinct torrents (another fileIdx of the
// same torrent) stay apart, the same file from two add-ons is one source with both add-ons' trackers; a movie whose
// details list a stream of its own still gets every add-on's (stremio-core's meta_details); an add-on whose
// requests fail is asked again for the next titles; a cancelled request delivers nothing more; and the log counts
// what was received, rejected (with reasons), merged and shown without an address or configuration.
// Run by scripts/test-download-integration.sh (in the mediaserver_it program).

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <thread>

#include "check.h"
#include "../../src/app/stremio_account.h"
#include "../../src/app/stremio_service.h"
#include "../../src/iptv/archive_org.h"
#include "../../src/network/http.h"
#include "../../src/platform/clock.h"
#include "../../src/platform/fs.h"
#include "../../src/platform/log.h"
#include "../../src/storage/profile_store.h"
#include "../../src/torrent/magnet.h"

namespace {

    const char *EMAIL = "viewer@example.invalid";
    const char *PASSWORD = "correct-horse-battery";

    std::string server() {
        const char *s = std::getenv("PS4IPTV_TEST_SERVER");
        return s ? s : "";
    }

    double seconds() {
        using namespace std::chrono;
        return duration<double>(steady_clock::now().time_since_epoch()).count();
    }

    template<typename Outcome, typename Start>
    std::shared_ptr<Outcome> wait(JobSystem &jobs, Start start) {
        auto out = std::make_shared<Outcome>();
        auto done = std::make_shared<bool>(false);
        start([out, done](const Outcome &o) {
            *out = o;
            *done = true;
        });
        double t0 = seconds();
        while (!*done && seconds() - t0 < 60) {
            jobs.pump();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return *done ? out : nullptr;
    }

    std::string control(const std::string &path) {
        http::Request r;
        r.url = server() + path;
        return http::get(r).body;
    }

    int requests(const std::string &part) {
        std::string log = control("/_log");
        int n = 0;
        for (size_t at = log.find(part); at != std::string::npos; at = log.find(part, at + 1)) {
            n++;
        }
        return n;
    }

    std::string tmpDir(const std::string &name) {
        const char *base = std::getenv("PS4IPTV_TEST_TMP");
        std::string dir = fs::join(base ? base : ".", name + "-" + std::to_string(clockx::unixNow()));
        fs::ensureDir(dir);
        return dir;
    }

    using Update = StremioService::StreamsUpdate;
    using State = StremioService::AddonState::State;

    // every update of one request, the last one done
    struct Run {
        std::vector<Update> updates;
        bool done() const { return !updates.empty() && updates.back().done; }
        const Update &last() const { return updates.back(); }
    };

    std::shared_ptr<Run> ask(JobSystem &jobs, StremioService &svc, const iptv::Profile &p, bool episode,
                             const std::string &id) {
        auto run = std::make_shared<Run>();
        svc.streams(p, episode, id, [run](const Update &u) { run->updates.push_back(u); });
        double t0 = seconds();
        while (!run->done() && seconds() - t0 < 60) {
            jobs.pump();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return run;
    }

    const StremioService::AddonState *addon(const Update &u, const std::string &name) {
        for (const auto &a: u.addons) {
            if (a.name == name) {
                return &a;
            }
        }
        return nullptr;
    }

    int fromAddon(const Update &u, const std::string &name) {
        return (int) std::count_if(u.options.begin(), u.options.end(),
                                   [&name](const sources::StreamOption &o) { return o.addon == name; });
    }

    int count(const Update &u, const std::string &hash, int fileIdx) {
        return (int) std::count_if(u.options.begin(), u.options.end(), [&](const sources::StreamOption &o) {
            return o.isTorrent() && o.torrent.infoHash == hash && o.torrent.fileIdx == fileIdx;
        });
    }

    // what every title of the discovery account must give (stream add-ons: tor1, tor2, slow, prefixes, late; the
    // failing, unreadable and reset ones say so; ytonly answers with nothing playable)
    void checkTitle(const Run &run, const char *what) {
        CHECK(run.done());
        if (!run.done()) {
            return;
        }
        const Update &u = run.last();
        std::set<std::string> names;
        for (const auto &a: u.addons) names.insert(a.name);
        std::printf("  %s: %zu sources from %zu add-ons asked (%zu updates)\n", what, u.options.size(), u.addons.size(),
                    run.updates.size());
        CHECK_EQ(u.addons.size(), (size_t) 9);
        CHECK(names.count("Disc tor1") && names.count("Disc tor2") && names.count("Disc slow") && names.count("Disc fail")
              && names.count("Disc html") && names.count("Disc reset") && names.count("Disc prefixes")
              && names.count("Disc ytonly") && names.count("Disc late"));
        CHECK(names.count("Disc kitsu") == 0 && names.count("Disc subs") == 0);
        CHECK_EQ(u.options.size(), (size_t) 11);
        CHECK_EQ(fromAddon(u, "Disc tor1"), 3);
        CHECK_EQ(fromAddon(u, "Disc tor2"), 4);    // 1.1.0: its copies of tor1's file and of U1 keep their own rows
        CHECK_EQ(fromAddon(u, "Disc slow"), 2);
        CHECK_EQ(fromAddon(u, "Disc prefixes"), 1);
        CHECK_EQ(fromAddon(u, "Disc late"), 1);
        const std::string shared(40, 'a');
        CHECK_EQ(count(u, shared, 0), 2);   // the same file of the same torrent: one row per add-on (as Stremio lists it)
        CHECK_EQ(count(u, shared, 1), 1);   // another file of it is another source
        CHECK_EQ(count(u, "b1b1b1b1b1b1b1b1b1b1b1b1b1b1b1b1b1b1b1b1", -1), 2);   // upper-case hash: the same torrent
        CHECK_EQ(count(u, "b3b3b3b3b3b3b3b3b3b3b3b3b3b3b3b3b3b3b3b3", -1), 1);   // a magnet link as the url
        for (const auto &o: u.options) {
            if (o.isTorrent() && o.torrent.infoHash == shared && o.torrent.fileIdx == 0) {
                CHECK_EQ(o.torrent.trackers.size(), (size_t) 2);   // both add-ons' trackers, in both rows
            }
        }
        // the collection's order, whatever answered first (late answers at once, tor1 after 0.4 s, slow after 1.5 s)
        CHECK(!u.options.empty() && u.options.front().addon == "Disc tor1");
        CHECK(!u.options.empty() && u.options.back().addon == "Disc late");
        const auto *fail = addon(u, "Disc fail");
        const auto *html = addon(u, "Disc html");
        const auto *reset = addon(u, "Disc reset");
        const auto *yt = addon(u, "Disc ytonly");
        CHECK(fail && fail->state == State::Failed && !fail->message.empty());
        CHECK(html && html->state == State::Failed);
        CHECK(reset && reset->state == State::Failed);
        CHECK(yt && yt->state == State::None && yt->skipped == 2);
        // the answers arrive one by one: the first update before the slow add-on's answer
        CHECK(run.updates.size() >= 3);
        CHECK(run.updates.front().options.size() < u.options.size());
    }
}

TEST(stremio_discovery_it_every_eligible_addon) {
    if (server().empty()) {
        std::printf("  (skipped: PS4IPTV_TEST_SERVER not set)\n");
        return;
    }
    control("/_reset");
    control("/_stremiodiscovery");
    setenv("V7_STREMIO_API", (server() + "/stremioapi").c_str(), 1);
    setenv("V7_STREMIO_LINK", (server() + "/stremiolink").c_str(), 1);
    std::string dir = tmpDir("stremio-discovery-it");
    diag::init(fs::join(dir, "logs"));
    http::globalInit("", "PS4IPTV-test");
    JobSystem jobs;
    jobs.setWorkerExitHook(http::releaseThreadResources);
    jobs.start(4);
    StremioAccount account(jobs, dir);
    using Login = StremioAccount::LoginOutcome;
    auto login = wait<Login>(jobs, [&](std::function<void(const Login &)> cb) { account.login(EMAIL, PASSWORD, cb); });
    CHECK(login && login->ok);
    if (!login || !login->ok) {
        jobs.stop();
        return;
    }
    ProfileStore profiles(dir);
    std::string id = account.createSource(profiles, clockx::unixNow(), false);
    iptv::Profile source = *profiles.find(id);
    source.password = login->key;
    profiles.upsert(source, clockx::unixNow());
    using Sync = StremioAccount::SyncOutcome;
    auto sync = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(login->key, cb); });
    CHECK(sync && sync->ok && sync->addons.size() == 41);
    if (!sync || !sync->ok) {
        jobs.stop();
        return;
    }
    account.applySync(*sync, clockx::unixNow());
    size_t fromAccount = 0;
    for (const auto &a: account.data().addons) fromAccount += a.origin == hub::Origin::Account ? 1 : 0;
    std::printf("  the account's 41 add-ons: %zu kept, %zu active\n", fromAccount,
                account.data().activeAddons(StremioService::MAX_ADDONS).size());
    CHECK_EQ(fromAccount, (size_t) 41);
    const hub::Addon *configured = account.data().find(server() + "/addondisc/cfg=abc/tor2/manifest.json");
    CHECK(configured != nullptr && configured->configurationRequired && hub::active(*configured));

    StremioService svc(jobs);
    svc.setSource([&account](const iptv::Profile &p) {
        account.open(p.id);
        std::vector<StremioService::Member> out;
        for (const hub::Addon *a: account.data().activeAddons(StremioService::MAX_ADDONS)) {
            if (a->url == archive::MANIFEST) {
                continue;   // the internet's archive.org: not in this test
            }
            StremioService::Member m;
            m.profileId = p.id;
            m.name = a->name;
            m.manifestUrl = a->url;
            m.key = p.id + "-" + hub::addonKey(a->url);
            m.manifestJson = a->manifestJson;
            out.push_back(m);
        }
        return out;
    }, [](std::vector<iptv::Movie> &, std::vector<iptv::Series> &) {}, [](const std::string &, const std::string &) {});
    const iptv::Profile session = *profiles.find(id);

    // ------------------------------------------------------------------ a movie, then an episode
    checkTitle(*ask(jobs, svc, session, false, "tt1000005"), "movie");
    checkTitle(*ask(jobs, svc, session, true, "tt2000000:1:1"), "episode");
    CHECK_EQ(requests("/addondisc/kitsu/stream"), 0);   // no "tt" prefix: never asked
    CHECK_EQ(requests("/addondisc/cat1/stream"), 0);    // catalogs and details only
    CHECK_EQ(requests("/addondisc/tor1/stream/movie/tt1000005.json"), 1);   // once each
    CHECK_EQ(requests("/addondisc/tor1/stream/series/tt2000000:1:1.json"), 1);

    // ------------------------------------------------------------------ failing add-ons are asked again
    for (const char *t: {"tt1000006", "tt1000007", "tt1000008"}) {
        ask(jobs, svc, session, false, t);
    }
    auto again = ask(jobs, svc, session, false, "tt1000009");
    checkTitle(*again, "movie after four failed answers of three add-ons");
    std::printf("  reset add-on: %d requests for 6 titles (the http layer retries a reset twice)\n",
                requests("/addondisc/reset/stream"));
    CHECK(requests("/addondisc/reset/stream") >= 6);
    CHECK_EQ(requests("/addondisc/fail/stream"), 6);

    // ------------------------------------------------------------------ the details list a stream of their own
    auto info = wait<sources::InfoOutcome<iptv::MovieInfo>>(jobs,
            [&](std::function<void(const sources::InfoOutcome<iptv::MovieInfo> &)> cb) {
                svc.loadMovieInfo(session, "tt3000001", [cb](sources::InfoOutcome<iptv::MovieInfo> &o) { cb(o); });
            });
    CHECK(info && info->ok);
    auto inlineRun = ask(jobs, svc, session, false, "tt3000001");
    CHECK(inlineRun->done());
    if (inlineRun->done()) {
        const Update &u = inlineRun->last();
        std::printf("  movie with a stream in its details: %zu sources from %zu add-ons asked\n", u.options.size(),
                    u.addons.size());
        CHECK_EQ(u.options.size(), (size_t) 12);   // its own and every add-on's rows (stremio-core's meta_details; 1.1.0: none merged across add-ons)
        CHECK_EQ(fromAddon(u, "Catalog 1"), 1);
        CHECK_EQ(fromAddon(u, "Disc tor1"), 3);
    }

    // ------------------------------------------------------------------ cancelled: nothing more arrives
    {
        auto calls = std::make_shared<int>(0);
        CancelToken t = svc.streams(session, false, "tt1000010", [calls](const Update &) { (*calls)++; });
        double t0 = seconds();
        while (*calls == 0 && seconds() - t0 < 10) {
            jobs.pump();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        const int seen = *calls;
        t.cancel();
        t0 = seconds();
        while (seconds() - t0 < 2.5) {
            jobs.pump();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(seen >= 1);
        CHECK_EQ(*calls, seen);
    }

    // ------------------------------------------------------------------ the counts, without an address
    diag::flush();
    std::string text;
    fs::readFile(fs::join(fs::join(dir, "logs"), "log.txt"), text, 16u << 20);
    CHECK(text.find("sources of the title: 11 shown") != std::string::npos);
    CHECK(text.find("rejected 2 (YouTube 1, external 1") != std::string::npos);
    CHECK(text.find("0 duplicates merged (the same add-on), 2 also listed by another add-on (kept)") != std::string::npos);
    CHECK(text.find("asked 9 of 40 add-ons") != std::string::npos);
    CHECK(text.find("cfg=abc") == std::string::npos);
    CHECK(text.find("/addondisc") == std::string::npos);   // the http layer names a server by its origin only
    CHECK(text.find(login->key) == std::string::npos);
    CHECK(text.find(EMAIL) == std::string::npos);
    jobs.stop();
    unsetenv("V7_STREMIO_API");
    unsetenv("V7_STREMIO_LINK");
}

namespace {
    // resident memory of this process (Linux /proc/self/statm), bytes; 0 when unknown
    size_t residentBytes() {
        FILE *f = std::fopen("/proc/self/statm", "r");
        if (f == nullptr) {
            return 0;
        }
        unsigned long pages = 0, resident = 0;
        int n = std::fscanf(f, "%lu %lu", &pages, &resident);
        std::fclose(f);
        return n == 2 ? (size_t) resident * 4096u : 0;
    }

    size_t folderBytes(const std::string &dir) {
        size_t total = 0;
        for (const auto &e: fs::listDir(dir)) {
            std::string body;
            if (!e.dir && fs::readFile(fs::join(dir, e.name), body, 64u << 20)) {
                total += body.size();
            }
        }
        return total;
    }
}

// NATIVE6: V7's bound of 100 add-ons (the discovery account and 59 more catalog add-ons, every catalog page 50 ms away):
// the sync keeps all 100, the source opens from the saved manifests (none read again), Movies reads the catalogs of
// the first MAX_CATALOG_ADDONS add-ons listing films (not all 89), a title asks only the 9 stream add-ons and sends
// one update per answer that changed something. Times are this PC's (the console's network and processor are slower:
// the counts, not the times, carry over); memory = this test process's resident growth.
TEST(stremio_discovery_it_hundred_addons) {
    if (server().empty()) {
        std::printf("  (skipped: PS4IPTV_TEST_SERVER not set)\n");
        return;
    }
    control("/_reset");
    control("/_stremiodiscoverybig");
    setenv("V7_STREMIO_API", (server() + "/stremioapi").c_str(), 1);
    setenv("V7_STREMIO_LINK", (server() + "/stremiolink").c_str(), 1);
    std::string dir = tmpDir("stremio-hundred-it");
    http::globalInit("", "PS4IPTV-test");
    JobSystem jobs;
    jobs.setWorkerExitHook(http::releaseThreadResources);
    jobs.start(4);
    const size_t rss0 = residentBytes();
    StremioAccount account(jobs, dir);
    using Login = StremioAccount::LoginOutcome;
    auto login = wait<Login>(jobs, [&](std::function<void(const Login &)> cb) { account.login(EMAIL, PASSWORD, cb); });
    CHECK(login && login->ok);
    if (!login || !login->ok) {
        jobs.stop();
        return;
    }
    ProfileStore profiles(dir);
    std::string id = account.createSource(profiles, clockx::unixNow(), false);
    iptv::Profile source = *profiles.find(id);
    source.password = login->key;
    profiles.upsert(source, clockx::unixNow());
    using Sync = StremioAccount::SyncOutcome;
    double t0 = seconds();
    auto sync = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(login->key, cb); });
    const double syncSeconds = seconds() - t0;
    CHECK(sync && sync->ok && sync->addons.size() == 100);
    if (!sync || !sync->ok) {
        jobs.stop();
        return;
    }
    t0 = seconds();
    account.applySync(*sync, clockx::unixNow());
    const double applySeconds = seconds() - t0;
    size_t fromAccount = 0;
    for (const auto &a: account.data().addons) fromAccount += a.origin == hub::Origin::Account ? 1 : 0;
    CHECK_EQ(fromAccount, (size_t) 100);
    const size_t saved = folderBytes(fs::join(dir, "stremio"));

    StremioService svc(jobs);
    svc.setSource([&account](const iptv::Profile &p) {
        account.open(p.id);
        std::vector<StremioService::Member> out;
        for (const hub::Addon *a: account.data().activeAddons(StremioService::MAX_ADDONS)) {
            if (a->url == archive::MANIFEST) {
                continue;
            }
            StremioService::Member m;
            m.profileId = p.id;
            m.name = a->name;
            m.manifestUrl = a->url;
            m.key = p.id + "-" + hub::addonKey(a->url);
            m.manifestJson = a->manifestJson;
            out.push_back(m);
        }
        return out;
    }, [](std::vector<iptv::Movie> &, std::vector<iptv::Series> &) {}, [](const std::string &, const std::string &) {});
    const iptv::Profile session = *profiles.find(id);
    const int manifests = requests("/manifest.json");
    t0 = seconds();
    auto opened = wait<sources::AuthOutcome>(jobs, [&](std::function<void(const sources::AuthOutcome &)> cb) {
        svc.authenticate(session, [cb](const sources::AuthOutcome &o) { cb(o); });
    });
    const double openSeconds = seconds() - t0;
    CHECK(opened && opened->result.status == iptv::AuthStatus::Ok);
    CHECK_EQ(requests("/manifest.json"), manifests);   // the saved manifests: none read again

    t0 = seconds();
    auto movies = wait<sources::MoviesOutcome>(jobs, [&](std::function<void(const sources::MoviesOutcome &)> cb) {
        svc.loadMovies(session, fs::join(dir, "cache/"), sources::Source::Network,
                       [cb](sources::MoviesOutcome &o) { cb(o); });
    });
    const double moviesSeconds = seconds() - t0;
    CHECK(movies && movies->ok);
    int catalogAddons = 0;
    for (int i = 1; i < 90; i++) {
        catalogAddons += requests("/addondisc/cat" + std::to_string(i) + "/catalog/") > 0 ? 1 : 0;
    }
    CHECK_EQ(catalogAddons, (int) StremioService::MAX_CATALOG_ADDONS);

    t0 = seconds();
    auto run = ask(jobs, svc, session, false, "tt1000005");
    const double streamSeconds = seconds() - t0;
    CHECK(run->done() && run->last().options.size() == 11 && run->last().addons.size() == 9);
    CHECK(run->updates.size() <= 10);   // one per answering add-on (9) at most, never one per add-on (99)
    const size_t rss1 = residentBytes();
    std::printf("  100 add-ons: sync %.2f s, applied %.3f s, saved %zu KiB; source opened %.3f s; Movies %.2f s "
                "(%d catalog add-ons read); a title %.2f s, %zu updates; resident +%zu KiB\n", syncSeconds, applySeconds,
                saved / 1024, openSeconds, moviesSeconds, catalogAddons, streamSeconds, run->updates.size(),
                rss1 > rss0 ? (rss1 - rss0) / 1024 : (size_t) 0);
    jobs.stop();
    unsetenv("V7_STREMIO_API");
    unsetenv("V7_STREMIO_LINK");
}

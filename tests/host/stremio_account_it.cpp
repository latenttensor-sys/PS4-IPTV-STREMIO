// NG27-FIX1 Stremio account integration test: the app's StremioAccount, StremioService, ProfileStore and LibraryStore
// against the stand-in for Stremio's account service in scripts/download-test-server.py (synthetic account only): the
// phone sign-in (link create / read), e-mail sign-in (wrong address, wrong password, right), the sync of add-ons and
// library, the one Stremio source opening with a catalog-only add-on (as Cinemeta: no streams), the Library category,
// streams and subtitles from the other add-ons, Continue Watching and favorites taken from the account, progress and
// favorites sent back with stremio-core's rules, an ended session, an unreachable service, signing out, the migration
// of the per-add-on sources of earlier builds, and that no key, password or address reaches the log.
// Run by scripts/test-download-integration.sh (in the mediaserver_it program).

#include <chrono>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

#include "check.h"
#include "../../src/app/stremio_account.h"
#include "../../src/app/stremio_service.h"
#include "../../src/core/json.h"
#include "../../src/i18n/i18n.h"
#include "../../src/iptv/archive_org.h"
#include "../../src/iptv/stremio_watched.h"
#include "../../src/network/http.h"
#include "../../src/platform/clock.h"
#include "../../src/platform/fs.h"
#include "../../src/platform/log.h"
#include "../../src/storage/library_store.h"
#include "../../src/storage/profile_store.h"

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

    // runs the job system until the condition holds (or 20 s)
    template<typename F>
    bool pumpUntil(JobSystem &jobs, F condition) {
        double t0 = seconds();
        while (!condition() && seconds() - t0 < 20) {
            jobs.pump();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return condition();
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

    // the stand-in's library item `id` as the account holds it now
    json::Value accountItem(const std::string &key, const std::string &id) {
        http::Request r;
        r.url = server() + "/stremioapi/api/datastoreGet";
        r.post = true;
        r.body = stremio_api::datastoreGetBody(key, {id}, false);
        r.headers.push_back("Content-Type: application/json");
        json::Value root;
        json::parse(http::get(r).body, root);
        const json::Value &list = root["result"];
        return list.isArray() && !list.items().empty() ? list.items()[0] : json::Value();
    }

    std::string tmpDir(const std::string &name) {
        const char *base = std::getenv("PS4IPTV_TEST_TMP");
        std::string dir = fs::join(base ? base : ".", name + "-" + std::to_string(clockx::unixNow()));
        fs::ensureDir(dir);
        return dir;
    }
}

TEST(stremio_account_it_sign_in_sync_and_play) {
    if (server().empty()) {
        std::printf("  (skipped: PS4IPTV_TEST_SERVER not set)\n");
        return;
    }
    control("/_reset");
    setenv("V7_STREMIO_API", (server() + "/stremioapi").c_str(), 1);
    setenv("V7_STREMIO_LINK", (server() + "/stremiolink").c_str(), 1);
    std::string dir = tmpDir("stremio-account-it");
    diag::init(fs::join(dir, "logs"));
    http::globalInit("", "PS4IPTV-test");
    JobSystem jobs;
    jobs.setWorkerExitHook(http::releaseThreadResources);
    jobs.start(4);
    StremioAccount account(jobs, dir);
    CHECK_EQ(account.endpoints().api, server() + "/stremioapi");

    // ------------------------------------------------------------------ e-mail sign-in
    using Login = StremioAccount::LoginOutcome;
    auto noUser = wait<Login>(jobs, [&](std::function<void(const Login &)> cb) {
        account.login("nobody@example.invalid", "x", cb);
    });
    CHECK(noUser && !noUser->ok && noUser->message == i18n::tr("stremio.login_no_user"));
    auto wrong = wait<Login>(jobs, [&](std::function<void(const Login &)> cb) {
        account.login(EMAIL, "not-the-password", cb);
    });
    CHECK(wrong && !wrong->ok && wrong->message == i18n::tr("stremio.login_wrong_password"));
    auto login = wait<Login>(jobs, [&](std::function<void(const Login &)> cb) {
        account.login(EMAIL, PASSWORD, cb);
    });
    CHECK(login && login->ok && !login->key.empty() && login->email == EMAIL);

    // ------------------------------------------------------------------ the phone sign-in
    using Link = StremioAccount::LinkOutcome;
    using Read = StremioAccount::ReadOutcome;
    auto link = wait<Link>(jobs, [&](std::function<void(const Link &)> cb) { account.linkCreate(cb); });
    CHECK(link && link->ok && !link->code.code.empty() && link->code.link.find("/stremiolink/") != std::string::npos);
    if (!link || !link->ok) {
        jobs.stop();
        return;
    }
    auto waiting = wait<Read>(jobs, [&](std::function<void(const Read &)> cb) { account.linkRead(link->code.code, cb); });
    CHECK(waiting && waiting->state == Read::State::Waiting && waiting->key.empty());
    control("/_stremiolink_approve?code=" + link->code.code);   // the phone signs in
    auto linked = wait<Read>(jobs, [&](std::function<void(const Read &)> cb) { account.linkRead(link->code.code, cb); });
    CHECK(linked && linked->state == Read::State::Linked && !linked->key.empty());
    const std::string key = linked ? linked->key : "";

    // ------------------------------------------------------------------ the Stremio source and its first sync
    ProfileStore profiles(dir);
    std::string id = account.createSource(profiles, clockx::unixNow());
    CHECK(StremioAccount::findSource(profiles) != nullptr && StremioAccount::findSource(profiles)->id == id);
    CHECK(account.data().find(stremio_api::CINEMETA_URL) != nullptr);
    CHECK(account.data().find(stremio_api::OPENSUBTITLES_URL) != nullptr);
    // the official add-ons are on the internet: this test keeps to the stand-in
    account.data().remove(stremio_api::CINEMETA_URL);
    account.data().remove(stremio_api::OPENSUBTITLES_URL);
    account.data().addConsole(archive::MANIFEST, "");   // one added on the console (stays after signing out)
    iptv::Profile source = *profiles.find(id);
    source.password = key;
    source.username = EMAIL;
    profiles.upsert(source, clockx::unixNow());
    CHECK(profiles.find(id)->stremioSignedIn());

    using Sync = StremioAccount::SyncOutcome;
    auto sync = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(key, cb); });
    CHECK(sync && sync->ok && sync->email == EMAIL);
    CHECK(sync && sync->addons.size() == 5);    // the damaged entry is left out
    CHECK(sync && sync->library.size() == 5);
    int added = 0;
    int removed = 0;
    account.applySync(*sync, clockx::unixNow(), &added, &removed);
    CHECK_EQ(added, 5);
    CHECK_EQ(removed, 0);
    const hub::HubData &data = account.data();
    CHECK_EQ(data.addons.size(), (size_t) 6);
    CHECK(data.addons[0].origin == hub::Origin::Account && data.addons[0].name == "Test catalog");
    CHECK(data.addons.back().origin == hub::Origin::Console && data.addons.back().url == archive::MANIFEST);
    const hub::Addon *local = data.find("http://127.0.0.1:11470/local-addon/manifest.json");
    CHECK(local != nullptr && hub::unusableReason(*local) == "stremio.addon_local_only");
    const hub::Addon *cfg = data.find(server() + "/addoncfg/manifest.json");
    // NATIVE6: an account add-on whose manifest says configurationRequired is asked (stremio-core asks it)
    CHECK(cfg != nullptr && hub::unusableReason(*cfg).empty() && hub::configurationNote(*cfg).empty());
    CHECK_EQ(data.activeAddons(40).size(), (size_t) 5);   // catalog, streams, subtitles, configured, Internet Archive
    // saved: read again by a fresh object
    {
        StremioAccount again(jobs, dir);
        again.open(id);
        CHECK_EQ(again.data().addons.size(), (size_t) 6);
        CHECK_EQ(again.data().library.size(), (size_t) 5);
    }

    // ------------------------------------------------------------------ the source opens: every add-on for what it offers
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
    }, [&account](std::vector<iptv::Movie> &movies, std::vector<iptv::Series> &series) {
        hub::libraryMovies(account.data(), StremioService::libraryCategory("movie"), movies);
        hub::librarySeries(account.data(), StremioService::libraryCategory("series"), series);
    }, [&account](const std::string &url, const std::string &manifest) {
        account.data().setManifest(url, manifest);
    });
    int manifestsBefore = requests("/manifest.json");
    auto auth = wait<sources::AuthOutcome>(jobs, [&](std::function<void(const sources::AuthOutcome &)> cb) {
        svc.authenticate(*profiles.find(id), cb);
    });
    // NG27 refused an add-on without streams (Cinemeta): the catalog-only add-on is the source's lists now
    CHECK(auth && auth->result.status == iptv::AuthStatus::Ok);
    // NATIVE6: 4 (the add-on whose manifest says configurationRequired is used as stremio-core uses it)
    CHECK(auth && auth->result.account.message.find("4") == 0);
    CHECK_EQ(requests("/manifest.json"), manifestsBefore);   // the account's manifests were used, none read again
    auto movies = wait<sources::MoviesOutcome>(jobs, [&](std::function<void(const sources::MoviesOutcome &)> cb) {
        svc.loadMovies(*profiles.find(id), fs::join(dir, "cache/"), sources::Source::Network,
                       [cb](sources::MoviesOutcome &o) { cb(o); });
    });
    // NG28: the first page only (100 titles); the next pages when the browser nears the category's end
    CHECK(movies && movies->ok && movies->catalog && movies->catalog->size() == 100);
    CHECK_EQ(requests("/addonmeta/catalog/movie/top"), 1);
    CHECK(movies && movies->more.size() == 1 && movies->more[0].skip == 100);
    if (movies && movies->catalog) {
        const auto &cats = movies->catalog->categories();
        CHECK(cats.size() == 2 && cats[0].id == StremioService::libraryCategory("movie") && cats[0].name == "Library");
        std::vector<int> lib = movies->catalog->inCategory(StremioService::libraryCategory("movie"));
        CHECK_EQ(lib.size(), (size_t) 2);   // Film 5 and Film 9 (Film 7 was watched, not added)
        CHECK(lib.size() == 2 && movies->catalog->items()[(size_t) lib[0]].streamId == "tt1000005");
        // a library title keeps its add-on category too
        CHECK(movies->catalog->inCategory(cats[1].id).size() == 100);
        // NG28: a later page keeps the library first, with both its titles
        if (movies->more.size() == 1) {
            auto page = wait<sources::MoreOutcome<iptv::MovieCatalog>>(jobs,
                    [&](std::function<void(const sources::MoreOutcome<iptv::MovieCatalog> &)> cb) {
                        svc.loadMoreMovies(*profiles.find(id), movies->catalog, movies->more[0],
                                           [cb](sources::MoreOutcome<iptv::MovieCatalog> &o) { cb(o); });
                    });
            CHECK(page && page->ok && page->catalog && page->catalog->size() == 200 && page->more);
            if (page && page->catalog) {
                const auto &after = page->catalog->categories();
                CHECK(after.size() == 2 && after[0].id == StremioService::libraryCategory("movie"));
                CHECK_EQ(page->catalog->inCategory(StremioService::libraryCategory("movie")).size(), (size_t) 2);
                CHECK_EQ(page->catalog->inCategory(cats[1].id).size(), (size_t) 200);
            }
        }
    }
    auto info = wait<sources::InfoOutcome<iptv::MovieInfo>>(jobs,
            [&](std::function<void(const sources::InfoOutcome<iptv::MovieInfo> &)> cb) {
                svc.loadMovieInfo(*profiles.find(id), "tt1000005", [cb](sources::InfoOutcome<iptv::MovieInfo> &o) { cb(o); });
            });
    CHECK(info && info->ok && info->info.plot == "About.");
    int metaStreams = requests("/addonmeta/stream");
    auto link1 = wait<sources::LinkOutcome>(jobs, [&](std::function<void(const sources::LinkOutcome &)> cb) {
        svc.resolve(*profiles.find(id), false, "tt1000005", "tur", cb);
    });
    CHECK(link1 && link1->ok && link1->options.size() == 2 && link1->url.find("dub=tt1000005") != std::string::npos);
    CHECK_EQ(requests("/addonmeta/stream"), metaStreams);   // an add-on without streams is never asked for them
    using Found = std::vector<StremioService::AddonSubtitles>;
    stremio::VideoInfo video{"Film.2001.1080p.WEB-DL.x264-GRP.mkv", 734003200, ""};
    auto subs = wait<Found>(jobs, [&](std::function<void(const Found &)> cb) {
        svc.subtitles(*profiles.find(id), "movie", "tt1000005", video, [cb](Found &f) { cb(f); });
    });
    CHECK(subs && subs->size() == 1 && (*subs)[0].addon == "Test subtitles" && (*subs)[0].subtitles.size() == 3);
    using Search = StremioService::SearchUpdate;
    auto found = wait<Search>(jobs, [&](std::function<void(const Search &)> cb) {
        svc.search(*profiles.find(id), "Film 12", [cb](const Search &u) {
            if (u.done) {
                cb(u);
            }
        });
    });
    CHECK(found && found->asked == 1 && found->movies.size() == 11);

    // ------------------------------------------------------------------ 1.1.0: the account's board order (read only)
    CHECK(sync && sync->board.board.empty());   // no Stremio Premium: no catalog order of the account
    control("/_stremioboard");
    auto arranged = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(key, cb); });
    CHECK(arranged && arranged->ok && arranged->board.board.size() == 2);
    if (arranged && arranged->ok) {
        account.applySync(*arranged, clockx::unixNow());
    }
    {
        StremioAccount again(jobs, dir);   // saved with the source's data
        again.open(id);
        CHECK_EQ(again.data().boardWeights.board.size(), (size_t) 2);
    }
    svc.setBoardOrder([&account](const iptv::Profile &p) {
        account.open(p.id);
        return account.data().boardLooks();
    });
    const int seriesAsked = requests("/addonmeta/catalog/series/shows");
    auto renamed = wait<sources::MoviesOutcome>(jobs, [&](std::function<void(const sources::MoviesOutcome &)> cb) {
        svc.loadMovies(*profiles.find(id), fs::join(dir, "cache/"), sources::Source::Network,
                       [cb](sources::MoviesOutcome &o) { cb(o); });
    });
    CHECK(renamed && renamed->ok && renamed->catalog);
    if (renamed && renamed->catalog) {
        const auto &cats = renamed->catalog->categories();
        CHECK(cats.size() == 2 && cats[1].name == "My films");   // the account's name for the movie list
    }
    auto hiddenShows = wait<sources::SeriesListOutcome>(jobs, [&](std::function<void(const sources::SeriesListOutcome &)> cb) {
        svc.loadSeriesList(*profiles.find(id), fs::join(dir, "cache/"), sources::Source::Network,
                           [cb](sources::SeriesListOutcome &o) { cb(o); });
    });
    CHECK(hiddenShows != nullptr);
    if (hiddenShows && hiddenShows->catalog) {
        for (const auto &c: hiddenShows->catalog->categories()) {
            CHECK(c.name != "Shows");   // hidden in the account: not listed
        }
    }
    CHECK_EQ(requests("/addonmeta/catalog/series/shows"), seriesAsked);   // ... and not even asked
    CHECK_EQ(requests("saveCatalogWeights") + requests("SaveCatalogWeights") + requests("premiumPrefs/"), 0);   // never written
    std::printf("  the account's board: %zu weights read, the movie list renamed, the series list hidden, nothing sent\n",
                arranged ? arranged->board.board.size() : (size_t) 0);

    // ------------------------------------------------------------------ the account's library on the console
    LibraryStore store(dir);
    store.setProfile(iptv::ADDON_LIBRARY_ID);
    store.toggleFavorite(iptv::ContentType::Movie, "tt1000150");   // made here before signing in: stays here
    account.applyLibrary(store);
    CHECK(store.favorites(iptv::ContentType::Movie).count("tt1000005") == 1);
    CHECK(store.favorites(iptv::ContentType::Movie).count("tt1000009") == 1);
    CHECK(store.favorites(iptv::ContentType::Movie).count("tt1000007") == 0);
    CHECK(store.favorites(iptv::ContentType::Movie).count("tt1000150") == 1);
    CHECK(store.favorites(iptv::ContentType::Series).count("tt2000000") == 1);
    const HistoryEntry *film = store.progressOf(iptv::ContentType::Movie, "tt1000005");
    CHECK(film != nullptr && film->position > 599.9 && film->position < 600.1 && film->duration > 5399);
    CHECK(store.progressOf(iptv::ContentType::Movie, "tt1000007") != nullptr);   // Continue Watching, not library
    const HistoryEntry *show = store.seriesContinueEntry("tt2000000");
    CHECK(show != nullptr && show->id == "tt2000000:1:2" && show->season == 1 && show->episode == 2);

    // ------------------------------------------------------------------ progress back to the account
    account.setSession(key);
    StremioAccount::Title movie{"tt1000005", "movie", "Film 5", "", "tt1000005"};
    int puts = requests("datastorePut");
    account.progress(movie, StremioAccount::Moment::Playing, 650, 5400, "", 1000);
    account.progress(movie, StremioAccount::Moment::Playing, 700, 5400, "", 1010);
    jobs.pump();
    CHECK_EQ(requests("datastorePut"), puts);   // a sample is kept; sent every 3 minutes or at a pause / stop
    account.progress(movie, StremioAccount::Moment::Paused, 720, 5400, "", 1020);
    CHECK(pumpUntil(jobs, [&]() { return account.data().pendingItems().empty(); }));
    json::Value acc = accountItem(key, "tt1000005");
    CHECK_EQ(acc["state"]["timeOffset"].asInt(0), 720000);
    CHECK_EQ(acc["state"]["timeWatched"].asInt(0), 720000);   // 600 s before, then 50 + 50 + 20 s
    CHECK(acc["removed"].asBool(true) == false);
    // a backward seek: the position goes back (stremio-core's seek), sent at the stop
    account.progress(movie, StremioAccount::Moment::Seek, 100, 5400, "", 1030);
    account.progress(movie, StremioAccount::Moment::Stopped, 110, 5400, "", 1040);
    CHECK(pumpUntil(jobs, [&]() { return account.data().pendingItems().empty(); }));
    CHECK_EQ(accountItem(key, "tt1000005")["state"]["timeOffset"].asInt(0), 110000);
    // the end of an episode: watched, and the series moves on to the next one (stremio-core's unload)
    StremioAccount::Title episode{"tt2000000", "series", "Show 0", "", "tt2000000:1:2"};
    // NATIVE6: the series' details are known: the finished episode is marked in the account's watched episodes
    account.setSeriesVideos("tt2000000", {"tt2000000:1:1", "tt2000000:1:2", "tt2000000:1:3", "tt2000000:1:4"});
    account.progress(episode, StremioAccount::Moment::Playing, 2650, 2700, "tt2000000:1:3", 2000);
    account.progress(episode, StremioAccount::Moment::Finished, 2700, 2700, "tt2000000:1:3", 2010);
    CHECK(pumpUntil(jobs, [&]() { return account.data().pendingItems().empty(); }));
    json::Value series = accountItem(key, "tt2000000");
    CHECK_EQ(series["state"]["video_id"].asString(), std::string("tt2000000:1:3"));
    {
        stremiowatched::Bitfield marks;
        CHECK(stremiowatched::Bitfield::read(series["state"]["watched"].asString(),
                                             {"tt2000000:1:1", "tt2000000:1:2", "tt2000000:1:3", "tt2000000:1:4"}, marks));
        CHECK(marks.watched("tt2000000:1:2") && marks.count() == 1);
        CHECK(series["state"]["watched"].asString().rfind("tt2000000:1:2:2:", 0) == 0);
        const std::vector<std::string> shown = account.watchedEpisodes("tt2000000");
        CHECK(shown.size() == 1 && shown[0] == "tt2000000:1:2");
    }
    CHECK_EQ(series["state"]["timeOffset"].asInt(-1), 1);
    CHECK_EQ(series["state"]["timesWatched"].asInt(0), 2);
    // a new title: a library entry the first time it plays
    StremioAccount::Title fresh{"tt1000030", "movie", "Film 30", "https://img.example.com/30.jpg", "tt1000030"};
    account.progress(fresh, StremioAccount::Moment::Playing, 60, 5400, "", 3000);
    account.progress(fresh, StremioAccount::Moment::Stopped, 61, 5400, "", 3001);
    CHECK(pumpUntil(jobs, [&]() { return account.data().pendingItems().empty(); }));
    json::Value added30 = accountItem(key, "tt1000030");
    CHECK(added30["removed"].asBool(false) && added30["temp"].asBool(false));   // Continue Watching only
    CHECK_EQ(added30["state"]["timeOffset"].asInt(0), 61000);
    // favorites follow
    account.favorite({"tt1000040", "movie", "Film 40", "", "tt1000040"}, true);
    account.favorite({"tt1000009", "movie", "Film 9", "", "tt1000009"}, false);
    CHECK(pumpUntil(jobs, [&]() { return account.data().pendingItems().empty(); }));
    CHECK(accountItem(key, "tt1000040")["removed"].asBool(true) == false);
    CHECK(accountItem(key, "tt1000009")["removed"].asBool(false) == true);

    // ------------------------------------------------------------------ changes waiting while the service is down
    control("/_stremiodown");
    int putsBefore = requests("/stremioapi/api/datastorePut");
    account.favorite({"tt1000041", "movie", "Film 41", "", "tt1000041"}, true);
    CHECK(pumpUntil(jobs, [&]() { return requests("/stremioapi/api/datastorePut") > putsBefore; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    jobs.pump();
    CHECK_EQ(account.data().pendingItems().size(), (size_t) 1);   // kept, sent with the next sync
    auto down = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(key, cb); });
    CHECK(down && !down->ok && !down->signedOut && !down->message.empty());
    account.applySync(*down, clockx::unixNow());
    CHECK_EQ(data.addons.size(), (size_t) 6);   // nothing lost
    control("/_reset");   // up again (and the stand-in starts from its first library)
    // the stand-in forgot its sessions with the reset: sign in again, then the pending change goes first
    auto again = wait<Login>(jobs, [&](std::function<void(const Login &)> cb) { account.login(EMAIL, PASSWORD, cb); });
    CHECK(again && again->ok);
    const std::string key2 = again ? again->key : "";
    auto up = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(key2, cb); });
    CHECK(up && up->ok && up->pushed.size() == 1);
    account.applySync(*up, clockx::unixNow());
    CHECK(account.data().pendingItems().empty());
    CHECK(accountItem(key2, "tt1000041")["removed"].asBool(true) == false);

    // ------------------------------------------------------------------ the session ends elsewhere
    control("/_stremioexpire");
    auto ended = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(key2, cb); });
    CHECK(ended && !ended->ok && ended->signedOut && ended->message == i18n::tr("stremio.session_ended"));

    // ------------------------------------------------------------------ signing out
    auto third = wait<Login>(jobs, [&](std::function<void(const Login &)> cb) { account.login(EMAIL, PASSWORD, cb); });
    CHECK(third && third->ok);
    iptv::Profile p = *profiles.find(id);
    p.password = third ? third->key : "";
    int logouts = requests("/stremioapi/api/logout");
    account.signOut(p);
    CHECK(p.password.empty() && p.username.empty() && !p.stremioSignedIn());
    CHECK(pumpUntil(jobs, [&]() { return requests("/stremioapi/api/logout") > logouts; }));
    CHECK_EQ(account.data().addons.size(), (size_t) 1);   // the add-on added on the console stays
    CHECK(account.data().library.empty() && account.data().syncedAt == 0);

    // ------------------------------------------------------------------ nothing private in the log
    diag::flush();
    std::string text;
    fs::readFile(fs::join(fs::join(dir, "logs"), "log.txt"), text, 16u << 20);
    CHECK(!text.empty());
    CHECK(text.find(key) == std::string::npos && text.find(key2) == std::string::npos);
    CHECK(text.find(EMAIL) == std::string::npos && text.find(PASSWORD) == std::string::npos);
    CHECK(text.find("/stremioapi") == std::string::npos);   // requests are logged by method and outcome only
    CHECK(text.find("sync: 5 add-ons, 5 library items") != std::string::npos);
    jobs.stop();
    unsetenv("V7_STREMIO_API");
    unsetenv("V7_STREMIO_LINK");
}

// Builds before NG27-FIX1 saved one source per Stremio add-on: they become one Stremio source holding those add-ons
// in their order (its id the first one's; the active source stays active); nothing to do the second time.
// NEXT4 §8 / §9: a change made on another device reaches V7 at the next pull (installed, removed, reconfigured,
// updated add-ons), and a title's sources are the add-on's whole answer (V7 cut every add-on at 60 before)
TEST(stremio_account_it_cross_device_changes) {
    if (server().empty()) {
        std::printf("  (skipped: PS4IPTV_TEST_SERVER not set)\n");
        return;
    }
    control("/_reset");
    setenv("V7_STREMIO_API", (server() + "/stremioapi").c_str(), 1);
    setenv("V7_STREMIO_LINK", (server() + "/stremiolink").c_str(), 1);
    std::string dir = tmpDir("stremio-cross-device-it");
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
    auto first = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(login->key, cb); });
    CHECK(first && first->ok);
    account.applySync(*first, clockx::unixNow());
    CHECK(account.data().find(server() + "/addonstreams/manifest.json") != nullptr);
    CHECK(account.data().find(server() + "/addonsubs/manifest.json") != nullptr);

    StremioService svc(jobs);
    svc.setSource([&account](const iptv::Profile &p) {
        account.open(p.id);
        std::vector<StremioService::Member> out;
        for (const hub::Addon *a: account.data().activeAddons(StremioService::MAX_ADDONS)) {
            StremioService::Member m;
            m.profileId = p.id;
            m.name = a->name;
            m.manifestUrl = a->url;
            m.key = p.id + "-" + hub::addonKey(a->url);
            m.manifestJson = a->manifestJson;
            out.push_back(m);
        }
        return out;
    }, [&account](std::vector<iptv::Movie> &movies, std::vector<iptv::Series> &series) {
        hub::libraryMovies(account.data(), StremioService::libraryCategory("movie"), movies);
        hub::librarySeries(account.data(), StremioService::libraryCategory("series"), series);
    }, [&account](const std::string &url, const std::string &manifest) {
        account.data().setManifest(url, manifest);
    });
    int asked = 0;
    svc.setOnTitleStreams([&asked]() { asked++; });
    using Update = StremioService::StreamsUpdate;
    auto before = wait<Update>(jobs, [&](std::function<void(const Update &)> cb) {
        svc.streams(*profiles.find(id), false, "tt1000005", [cb](const Update &u) {
            if (u.done) cb(u);
        });
    });
    CHECK(before && before->options.size() == 2);   // the streams add-on's two
    CHECK_EQ(asked, 1);                              // the app is told a title's sources were asked for

    // ------------------------------------------------------------------ changed on another device
    control("/_stremiochange");
    const int manifestsBefore = requests("/manifest.json");
    auto second = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(login->key, cb); });
    CHECK(second && second->ok);
    int added = 0, removed = 0;
    account.applySync(*second, clockx::unixNow(), &added, &removed);
    CHECK_EQ(added, 1);     // the reconfigured add-on (a new address)
    CHECK_EQ(removed, 2);   // the old streams add-on and the subtitles add-on
    const std::string many = server() + "/addonmany/cfg=hevc|sort=size/manifest.json";
    CHECK(account.data().find(many) != nullptr);
    CHECK(account.data().find(server() + "/addonstreams/manifest.json") == nullptr);
    CHECK(account.data().find(server() + "/addonsubs/manifest.json") == nullptr);
    const hub::Addon *meta = account.data().find(server() + "/addonmeta/manifest.json");
    CHECK(meta != nullptr && meta->manifestJson.find("\"1.1.0\"") != std::string::npos);

    const int oldStreams = requests("/addonstreams/stream");
    auto after = wait<Update>(jobs, [&](std::function<void(const Update &)> cb) {
        svc.streams(*profiles.find(id), false, "tt1000005", [cb](const Update &u) {
            if (u.done) cb(u);
        });
    });
    // the whole answer: 750 torrents and 50 direct streams (V7 kept 60 before NEXT4)
    CHECK(after && after->options.size() == 800);
    int torrents = 0;
    if (after) {
        for (const auto &o: after->options) torrents += o.isTorrent() ? 1 : 0;
    }
    CHECK_EQ(torrents, 750);
    CHECK_EQ(requests("/addonmany/cfg=hevc%7Csort=size/stream/movie/tt1000005.json")
             + requests("/addonmany/cfg=hevc|sort=size/stream/movie/tt1000005.json"), 1);
    CHECK_EQ(requests("/addonstreams/stream"), oldStreams);   // the removed add-on is never asked again
    CHECK_EQ(requests("/manifest.json"), manifestsBefore);    // the account's manifests: none read again
    jobs.stop();
}

// NATIVE6: what the owner changes in the Stremio account on another device reaches V7 at the next pull: the add-on
// order, a film marked watched there (stremio-core LibraryItemMarkAsWatched: times_watched + 1, time_offset 0), a
// title removed from the library (RemoveFromLibrary: removed, not temp), one added, a position moved on, the series
// advanced with an episode marked in its watched field; while the account service is down the pull fails and the
// console keeps everything it had. The phone's changes are written straight to the stand-in (datastorePut), as
// another client writes them.
TEST(stremio_account_it_changes_made_elsewhere) {
    if (server().empty()) {
        std::printf("  (skipped: PS4IPTV_TEST_SERVER not set)\n");
        return;
    }
    control("/_reset");
    setenv("V7_STREMIO_API", (server() + "/stremioapi").c_str(), 1);
    setenv("V7_STREMIO_LINK", (server() + "/stremiolink").c_str(), 1);
    std::string dir = tmpDir("stremio-elsewhere-it");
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
    const std::string key = login->key;
    ProfileStore profiles(dir);
    std::string id = account.createSource(profiles, clockx::unixNow(), false);
    iptv::Profile source = *profiles.find(id);
    source.password = key;
    profiles.upsert(source, clockx::unixNow());
    using Sync = StremioAccount::SyncOutcome;
    auto first = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(key, cb); });
    CHECK(first && first->ok);
    if (!first || !first->ok) {
        jobs.stop();
        return;
    }
    account.applySync(*first, clockx::unixNow());
    std::vector<std::string> order;
    for (const auto &a: account.data().addons) {
        if (a.origin == hub::Origin::Account) order.push_back(a.url);
    }
    CHECK_EQ(order.size(), (size_t) 5);
    LibraryStore store(dir);
    store.setProfile(iptv::ADDON_LIBRARY_ID);
    account.applyLibrary(store);
    CHECK(store.favorites(iptv::ContentType::Movie).count("tt1000005") == 1);
    CHECK(store.favorites(iptv::ContentType::Movie).count("tt1000009") == 1);
    const HistoryEntry *five = store.progressOf(iptv::ContentType::Movie, "tt1000005");
    CHECK(five != nullptr && progress::inProgress(*five));
    const HistoryEntry *seven = store.progressOf(iptv::ContentType::Movie, "tt1000007");
    CHECK(seven != nullptr && seven->position > 299 && seven->position < 301);

    // ------------------------------------------------------------------ the phone changes the account
    const char *LATER = "2030-01-02T03:04:05.000Z";
    auto put = [&key](std::vector<json::Value> items) {
        json::Value body = json::Value::makeObject();
        body.set("authKey", json::Value::makeString(key));
        body.set("collection", json::Value::makeString("libraryItem"));
        json::Value changes = json::Value::makeArray();
        for (auto &i: items) changes.push(std::move(i));
        body.set("changes", std::move(changes));
        http::Request r;
        r.url = server() + "/stremioapi/api/datastorePut";
        r.post = true;
        r.body = json::write(body, false);
        r.headers.push_back("Content-Type: application/json");
        return http::get(r).ok();
    };
    auto changed = [&key, LATER](const std::string &itemId, std::function<void(json::Value &, json::Value &)> edit) {
        json::Value item = accountItem(key, itemId);
        json::Value state = item["state"];
        edit(item, state);
        item.set("state", state);
        item.set("_mtime", json::Value::makeString(LATER));
        return item;
    };
    std::vector<json::Value> phone;
    phone.push_back(changed("tt1000005", [LATER](json::Value &, json::Value &s) {   // marked watched
        s.set("timesWatched", json::Value::makeInt(1));
        s.set("timeOffset", json::Value::makeInt(0));
        s.set("lastWatched", json::Value::makeString(LATER));
    }));
    phone.push_back(changed("tt1000009", [](json::Value &i, json::Value &) {   // removed from the library
        i.set("removed", json::Value::makeBool(true));
        i.set("temp", json::Value::makeBool(false));
    }));
    phone.push_back(changed("tt1000007", [LATER](json::Value &, json::Value &s) {   // watched on to 33:20
        s.set("timeOffset", json::Value::makeInt(2000000));
        s.set("lastWatched", json::Value::makeString(LATER));
    }));
    phone.push_back(changed("tt2000000", [LATER](json::Value &, json::Value &s) {   // episode 2 finished there
        stremiowatched::Bitfield marks({"tt2000000:1:1", "tt2000000:1:2", "tt2000000:1:3", "tt2000000:1:4"});
        marks.set("tt2000000:1:1", true);
        marks.set("tt2000000:1:2", true);
        s.set("watched", json::Value::makeString(marks.text()));
        s.set("video_id", json::Value::makeString("tt2000000:1:3"));
        s.set("timeOffset", json::Value::makeInt(1));
        s.set("lastWatched", json::Value::makeString(LATER));
    }));
    json::Value added = accountItem(key, "tt1000005");   // a title added to the library there
    added.set("_id", json::Value::makeString("tt1000050"));
    added.set("name", json::Value::makeString("Film 50"));
    added.set("_ctime", json::Value::makeString(LATER));
    added.set("_mtime", json::Value::makeString(LATER));
    {
        json::Value s = json::Value::makeObject();
        s.set("timeOffset", json::Value::makeInt(0));
        s.set("duration", json::Value::makeInt(0));
        added.set("state", s);
    }
    phone.push_back(added);
    CHECK(put(phone));
    control("/_stremioreorder");

    // ------------------------------------------------------------------ the next pull
    auto second = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(key, cb); });
    CHECK(second && second->ok);
    if (second && second->ok) {
        int plus = 0, minus = 0;
        account.applySync(*second, clockx::unixNow(), &plus, &minus);
        CHECK(plus == 0 && minus == 0);
        std::vector<std::string> now;
        for (const auto &a: account.data().addons) {
            if (a.origin == hub::Origin::Account) now.push_back(a.url);
        }
        std::vector<std::string> reversed(order.rbegin(), order.rend());
        CHECK(now == reversed);   // the account's order
        account.setSeriesVideos("tt2000000", {"tt2000000:1:1", "tt2000000:1:2", "tt2000000:1:3", "tt2000000:1:4"});
        account.applyLibrary(store);
    }
    const auto &films = store.favorites(iptv::ContentType::Movie);
    CHECK(films.count("tt1000005") == 1 && films.count("tt1000050") == 1 && films.count("tt1000009") == 0);
    five = store.progressOf(iptv::ContentType::Movie, "tt1000005");
    CHECK(five != nullptr && five->watched && !progress::inProgress(*five));   // watched there: out of the row
    seven = store.progressOf(iptv::ContentType::Movie, "tt1000007");
    CHECK(seven != nullptr && seven->position > 1999 && seven->position < 2001);
    const HistoryEntry *show = store.seriesContinueEntry("tt2000000");
    CHECK(show != nullptr && show->id == "tt2000000:1:3" && show->upNext);
    const std::vector<std::string> marked = account.watchedEpisodes("tt2000000");
    CHECK(marked.size() == 2 && marked[0] == "tt2000000:1:1" && marked[1] == "tt2000000:1:2");
    bool fiveInRow = false;
    for (const auto *e: store.continueWatching(20)) fiveInRow |= e->id == "tt1000005";
    CHECK(!fiveInRow);
    std::printf("  after the phone's changes: %zu films in the library, Continue Watching %zu, %zu episodes marked\n",
                films.size(), store.continueWatching(20).size(), marked.size());

    // ------------------------------------------------------------------ the account service down: nothing is lost
    control("/_stremiodown");
    const size_t addonsBefore = account.data().addons.size(), libraryBefore = account.data().library.size();
    auto down = wait<Sync>(jobs, [&](std::function<void(const Sync &)> cb) { account.sync(key, cb); });
    CHECK(down && !down->ok);
    CHECK_EQ(account.data().addons.size(), addonsBefore);
    CHECK_EQ(account.data().library.size(), libraryBefore);
    account.applyLibrary(store);
    CHECK(store.favorites(iptv::ContentType::Movie).count("tt1000050") == 1);
    jobs.stop();
    unsetenv("V7_STREMIO_API");
    unsetenv("V7_STREMIO_LINK");
}

TEST(stremio_account_it_migration) {
    std::string dir = tmpDir("stremio-migration-it");
    JobSystem jobs;
    ProfileStore profiles(dir);
    auto addon = [&](const std::string &name, const std::string &url, const std::string &role) {
        iptv::Profile p;
        p.type = iptv::SourceType::Stremio;
        p.name = name;
        p.playlistUrl = url;
        p.addonRole = role;
        return profiles.upsert(p, 100);
    };
    iptv::Profile xtream;
    xtream.type = iptv::SourceType::Xtream;
    xtream.name = "TV";
    xtream.server = "http://tv.example.invalid";
    std::string tv = profiles.upsert(xtream, 100);
    std::string first = addon("Torrentio", "https://addon.example.invalid/private-settings/manifest.json", "");
    addon("Subs", "https://subs.example.invalid/manifest.json", iptv::ADDON_ROLE_SUBTITLES);
    addon("Archive", archive::MANIFEST, "");
    std::string active = addon("Same again", "https://addon.example.invalid/private-settings", "");
    profiles.setActive(active);
    CHECK(profiles.save());
    StremioAccount account(jobs, dir);
    CHECK(account.migrate(profiles));
    CHECK_EQ(profiles.profiles().size(), (size_t) 2);
    const iptv::Profile *source = StremioAccount::findSource(profiles);
    CHECK(source != nullptr && source->id == first && source->name == "Stremio" && source->playlistUrl.empty());
    CHECK_EQ(profiles.activeId(), first);   // an add-on was the active source: the Stremio source is
    CHECK(profiles.find(tv) != nullptr);
    CHECK_EQ(account.data().addons.size(), (size_t) 3);   // the same address twice is one add-on
    CHECK(account.data().addons.size() == 3 && account.data().addons[0].url.find("private-settings/manifest.json") != std::string::npos
          && account.data().addons[2].url == archive::MANIFEST);
    // saved and read back by a fresh store
    ProfileStore reread(dir);
    CHECK(reread.load());
    CHECK(StremioAccount::findSource(reread) != nullptr && StremioAccount::findSource(reread)->id == first);
    StremioAccount fresh(jobs, dir);
    CHECK(!fresh.migrate(reread));   // done once
    fresh.open(first);
    CHECK_EQ(fresh.data().addons.size(), (size_t) 3);
}

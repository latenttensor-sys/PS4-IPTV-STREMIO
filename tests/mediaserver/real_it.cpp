// next cycle P8 (§16): the app's Jellyfin / Emby client against a REAL server (tests/mediaserver/run-real-it.sh starts
// the official Docker image, prepares it with setup_server.py and runs this). The fake server of
// scripts/download-test-server.py proves the app's side; this proves that what the app sends is what today's servers
// accept: the sign-in headers, the library list, the details, the stream address handed to the player (which sends no
// headers: the token is in the address), the subtitle address and the progress the server keeps.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>

#include "check.h"
#include "../../src/app/mediabrowser_service.h"
#include "../../src/network/http.h"
#include "../../src/platform/clock.h"
#include "../../src/platform/fs.h"
#include "../../src/platform/log.h"

namespace {
    std::string env(const char *n) {
        const char *v = std::getenv(n);
        return v ? v : "";
    }

    double now() {
        using namespace std::chrono;
        return duration<double>(steady_clock::now().time_since_epoch()).count();
    }

    template<typename Outcome, typename Start>
    std::shared_ptr<Outcome> wait(JobSystem &jobs, Start start) {
        auto out = std::make_shared<Outcome>();
        auto done = std::make_shared<bool>(false);
        start([out, done](Outcome &o) {
            *out = o;
            *done = true;
        });
        double t0 = now();
        while (!*done && now() - t0 < 60) {
            jobs.pump();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return *done ? out : nullptr;
    }

    std::shared_ptr<sources::AuthOutcome> signIn(JobSystem &jobs, MediaBrowserService &svc, const iptv::Profile &p) {
        return wait<sources::AuthOutcome>(jobs, [&](std::function<void(sources::AuthOutcome &)> cb) {
            svc.authenticate(p, [cb](const sources::AuthOutcome &o) {
                sources::AuthOutcome copy = o;
                cb(copy);
            });
        });
    }

    std::string fileBytes(const std::string &path, size_t n) {
        std::ifstream f(path, std::ios::binary);
        std::string s(n, '\0');
        f.read(&s[0], (std::streamsize) n);
        s.resize((size_t) f.gcount());
        return s;
    }

    // the way the player opens an address: no header of the app, no cookie
    http::Response playerGet(const std::string &url, const std::string &range) {
        http::Request r;
        r.url = url;
        r.range = range;
        r.maxBytes = 1u << 20;
        r.retries = 0;
        return http::get(r);
    }
}

TEST(mediaserver_real_server) {
    const std::string base = env("PS4IPTV_REAL_SERVER");
    if (base.empty()) {
        std::printf("  (skipped: PS4IPTV_REAL_SERVER not set)\n");
        return;
    }
    const std::string kind = env("PS4IPTV_REAL_KIND"), film = env("PS4IPTV_REAL_FILM"), file = env("PS4IPTV_REAL_FILE"),
                      sub = env("PS4IPTV_REAL_SUB");
    std::printf("  %s at %s, film %s\n", kind.c_str(), base.c_str(), film.c_str());
    if (!env("PS4IPTV_TEST_LOG").empty()) {
        diag::init(env("PS4IPTV_TEST_LOG"));
    }
    http::globalInit("", "PS4IPTV-test");
    JobSystem jobs;
    jobs.setWorkerExitHook(http::releaseThreadResources);
    jobs.start(4);
    MediaBrowserService svc(jobs, "1.0.0");
    const std::string dir = fs::join(env("PS4IPTV_TEST_TMP"), "real-" + kind + "/");
    fs::ensureDir(dir);

    iptv::Profile p;
    p.id = "real-" + kind;
    p.type = iptv::SourceType::Jellyfin;   // one source type for both (the same API)
    p.name = "Real " + kind;
    p.server = base + "/web/index.html#!/home";   // pasted from the browser: the web client's part is dropped
    p.username = env("PS4IPTV_REAL_USER");

    // a wrong password, then the right one
    p.password = "not-the-password";
    auto wrong = signIn(jobs, svc, p);
    CHECK(wrong && wrong->result.status == iptv::AuthStatus::InvalidCredentials);
    if (wrong) {
        std::printf("  wrong password: status %d, %s\n", (int) wrong->result.status, wrong->message.c_str());
    }
    p.password = env("PS4IPTV_REAL_PASS");
    auto ok = signIn(jobs, svc, p);
    CHECK(ok && ok->result.status == iptv::AuthStatus::Ok && svc.signedIn(p));
    if (!ok || ok->result.status != iptv::AuthStatus::Ok) {
        std::printf("  sign-in failed: %s / %s\n", ok ? ok->message.c_str() : "(no answer)", ok ? ok->result.detail.c_str() : "");
        jobs.stop();
        return;
    }
    std::printf("  signed in: %s\n", svc.serverName(p).c_str());
    // the address with the legacy "/emby" prefix (Emby answers there, Jellyfin 12 no longer does: asked again without)
    iptv::Profile legacy = p;
    legacy.id = p.id + "-legacy";
    legacy.server = base + "/emby";
    auto viaLegacy = signIn(jobs, svc, legacy);
    CHECK(viaLegacy && viaLegacy->result.status == iptv::AuthStatus::Ok);
    std::printf("  signed in through %s/emby: %s\n", base.c_str(),
                viaLegacy && viaLegacy->result.status == iptv::AuthStatus::Ok ? "yes" : viaLegacy ? viaLegacy->message.c_str() : "no answer");

    // the library and the film's details
    auto movies = wait<sources::MoviesOutcome>(jobs, [&](std::function<void(sources::MoviesOutcome &)> cb) {
        svc.loadMovies(p, dir, sources::Source::Network, cb);
    });
    CHECK(movies && movies->ok && movies->catalog);
    if (movies && movies->catalog) {
        CHECK(movies->catalog->find(film) != nullptr);
        CHECK(movies->catalog->categories().size() == 1 && movies->catalog->categories()[0].name == "Movies");
        if (const iptv::Movie *m = movies->catalog->find(film)) {
            std::printf("  listed: %s (%s)\n", m->title.c_str(), m->extension.c_str());
        }
    } else if (movies) {
        std::printf("  movies failed: %s\n", movies->message.c_str());
    }
    auto series = wait<sources::SeriesListOutcome>(jobs, [&](std::function<void(sources::SeriesListOutcome &)> cb) {
        svc.loadSeriesList(p, dir, sources::Source::Network, cb);
    });
    CHECK(series != nullptr);   // no series library: an empty catalog or its message, never a crash
    auto info = wait<sources::InfoOutcome<iptv::MovieInfo>>(jobs,
            [&](std::function<void(sources::InfoOutcome<iptv::MovieInfo> &)> cb) { svc.loadMovieInfo(p, film, cb); });
    CHECK(info && info->ok && info->info.durationSeconds > 60);
    if (info) {
        std::printf("  details: %s, %d s, resume %.1f s\n", info->ok ? "ok" : info->message.c_str(),
                    info->info.durationSeconds, info->info.resumeSeconds);
    }

    // the address the player gets: the file as it is, the token in the address only
    const std::string url = svc.streamUrl(p, film);
    const http::Response head = playerGet(url, "0-65535");
    std::printf("  stream: HTTP %ld, %zu bytes\n", head.status, head.body.size());
    CHECK(head.error == http::Error::None && (head.status == 206 || head.status == 200));
    CHECK(head.body.size() >= 65536 && head.body.substr(0, 65536) == fileBytes(file, 65536));
    const http::Response mid = playerGet(url, "30000000-30065535");   // a seek
    CHECK(mid.status == 206 && mid.body.size() == 65536);
    // without the token: the server's own rule, only noted (Jellyfin 12.4 serves a video's static stream to anyone
    // who knows its id; Emby refuses). The app always sends the token.
    std::string bare = url.substr(0, url.find('?')) + "?static=true";
    const http::Response refused = playerGet(bare, "0-1023");
    std::printf("  stream without the token (the server's rule, not checked): HTTP %ld\n", refused.status);

    // the subtitle file next to the film
    auto subs = wait<std::vector<mediabrowser::ExternalSubtitle>>(jobs,
            [&](std::function<void(std::vector<mediabrowser::ExternalSubtitle> &)> cb) { svc.externalSubtitles(p, film, cb); });
    CHECK(subs && subs->size() == 1);
    if (subs && !subs->empty()) {
        const http::Response s = playerGet((*subs)[0].url, "");
        std::printf("  subtitle %s (%s): HTTP %ld, %zu bytes\n", (*subs)[0].format.c_str(), (*subs)[0].language.c_str(),
                    s.status, s.body.size());
        // the same cues; a server may rewrite the line ends (Emby 4.10 sends LF for the file's CRLF)
        auto lf = [](std::string t) {
            t.erase(std::remove(t.begin(), t.end(), '\r'), t.end());
            return t;
        };
        const std::string local = lf(fileBytes(sub, 1u << 20)), served = lf(s.body);
        std::printf("  subtitle as served vs. the file (line ends aside): %zu / %zu bytes, %s\n", served.size(),
                    local.size(), served == local ? "identical" : "different");
        const size_t firstLine = local.find("-->");
        CHECK(s.status == 200 && firstLine != std::string::npos
              && served.find(local.substr(firstLine, 60)) != std::string::npos);
        if (served != local) {
            std::printf("  served starts: %s\n", served.substr(0, 160).c_str());
        }
    }

    // progress: the server keeps the position the app reported
    svc.report(p, mediabrowser::Report::Start, film, "v7-real-1", 0, false);
    jobs.waitIdle();
    svc.report(p, mediabrowser::Report::Progress, film, "v7-real-1", 120.0, true);
    jobs.waitIdle();
    svc.report(p, mediabrowser::Report::Stop, film, "v7-real-1", 121.0, false);
    jobs.waitIdle();
    jobs.pump();
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    auto after = wait<sources::InfoOutcome<iptv::MovieInfo>>(jobs,
            [&](std::function<void(sources::InfoOutcome<iptv::MovieInfo> &)> cb) { svc.loadMovieInfo(p, film, cb); });
    CHECK(after && after->ok && after->info.resumeSeconds > 120.5 && after->info.resumeSeconds < 121.5);
    if (after) {
        std::printf("  resume after the reports: %.1f s\n", after->info.resumeSeconds);
    }

    // the log never shows the token or the password
    if (!env("PS4IPTV_TEST_LOG").empty()) {
        diag::shutdown();
        const std::string token = url.substr(url.rfind('=') + 1);
        for (const auto &f: fs::listDir(env("PS4IPTV_TEST_LOG"))) {
            std::string text;
            fs::readFile(fs::join(env("PS4IPTV_TEST_LOG"), f.name), text, 8 << 20);
            CHECK(token.size() > 8 && text.find(token) == std::string::npos);
            CHECK(text.find(p.password) == std::string::npos);
        }
    }
    jobs.stop();
}

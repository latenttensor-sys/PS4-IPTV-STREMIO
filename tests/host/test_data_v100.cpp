// 1.1.0 over 1.0.0: the data folder V7 Player 1.0.0 wrote with its own code (data_v100_fixture.h) is read completely -
// sources (with their credentials), the signed-in Stremio source and its add-ons and library, favorites, progress and
// settings - and saved again unchanged; the settings 1.1.0 no longer shows take their fixed values instead of the old
// file's (NATIVE6, settings_store.cpp). The installed package changes title data only through this folder:
// /data/PS4IPTV/ for both editions (CMakeLists.txt, V7_NATIVE_TEST_TITLE off).

#include <cstdlib>
#include <string>

#include "check.h"
#include "data_v100_fixture.h"
#include "../../src/app/stremio_hub.h"
#include "../../src/platform/fs.h"
#include "../../src/storage/library_store.h"
#include "../../src/storage/profile_store.h"
#include "../../src/storage/settings_store.h"

namespace {
    std::string v100Dir() {
        const char *base = std::getenv("PS4IPTV_TEST_TMP");
        std::string dir = fs::join(base ? base : ".", "upgrade-v100");
        CHECK(std::system(("rm -rf '" + dir + "'").c_str()) == 0);
        for (const auto &f: fixture100::FILES) {
            std::string path = fs::join(dir, f.path);
            fs::ensureDir(path.substr(0, path.find_last_of('/')));
            CHECK(fs::writeFileAtomic(path, f.text));
            fs::removeFile(path + ".bak");
        }
        return dir + "/";
    }

    void checkSettings(const Settings &s) {
        CHECK_EQ(s.language, std::string("tr"));
        CHECK_EQ(s.accentColor, std::string("green"));
        CHECK_EQ(s.audioLanguage, std::string("tur"));
        CHECK_EQ(s.subtitleLanguage, std::string("eng"));
        CHECK_EQ(s.motionSmoothing, 1);           // 50 FPS
        CHECK(s.pictureRestoration != 0);         // Picture Restoration on (1.0.0's only "on")
        CHECK(s.dialogueEnhancement && s.nightMode);
        CHECK_EQ(s.audioDelayMs, 100);
        CHECK(!s.autoPlayNextEpisode);
        CHECK_EQ(s.nextCardSeconds, 30);
        CHECK_EQ(s.zoomPercent, 110);
        CHECK(!s.retryDownloads && !s.resumeDownloadsOnStart);
        CHECK(s.torrentsAllowed);                 // the viewer's consent stays (and has its row in Storage again)
        // rows 1.1.0 does not have: the fixed behaviour, never the old file's value
        CHECK(s.retryOnStall);
        CHECK(s.smoothScrolling);
        CHECK(!s.showTechnicalInfo);
        CHECK(!s.truePeakLimiter);
        CHECK_EQ(s.torrentUploadKiB, 128);
        CHECK_EQ(s.torrentCacheGiB, 8);
        CHECK(s.torrentDht);
        CHECK(!s.torrentKeepSharing);
    }
}

TEST(data_v100_upgrade_keeps_everything) {
    const std::string dir = v100Dir();
    std::string w;
    ProfileStore profiles(dir);
    CHECK(profiles.load(&w));
    CHECK_EQ(profiles.profiles().size(), (size_t) 3);
    CHECK_EQ(profiles.activeId(), std::string("p1"));
    CHECK(profiles.find("p1") && profiles.find("p1")->password == "examplepass");
    CHECK(profiles.find("p2") && profiles.find("p2")->isPlaylist()
          && profiles.find("p2")->playlistUrl == "http://example.com/list.m3u?token=exampletoken");
    // 1.0.0 never saved the Stremio session (its key and e-mail): its source comes back signed out, as it did at
    // every 1.0.0 start after a sign-in; its add-ons and library stay (stremio/p3.json)
    CHECK(profiles.find("p3") && profiles.find("p3")->isStremioSource() && !profiles.find("p3")->stremioSignedIn());
    {   // signed in once with 1.1.0: kept from now on (profile_store.cpp)
        iptv::Profile p = *profiles.find("p3");
        p.password = "example-auth-key";
        p.username = "viewer@example.invalid";
        profiles.upsert(p, 1797000100);
    }

    SettingsStore settings(dir);
    CHECK(settings.load(&w));
    checkSettings(settings.get());

    LibraryStore library(dir);
    CHECK(library.load(&w));
    library.setProfile("p1");
    CHECK(library.isFavorite(iptv::ContentType::Movie, "501") && library.isFavorite(iptv::ContentType::Live, "101"));
    const HistoryEntry *progress = library.progressOf(iptv::ContentType::Movie, "501");
    CHECK(progress != nullptr && progress->position == 1200 && progress::continueEligible(*progress));

    hub::HubData hubData;
    std::string text, err;
    CHECK(fs::readFile(dir + "stremio/p3.json", text, 64u << 20, &err));
    CHECK(hubData.deserialize(text, &err));
    CHECK(hubData.addons.size() == 1 && hubData.addons[0].origin == hub::Origin::Account
          && hubData.addons[0].name == "Example add-on" && !hubData.addons[0].manifestJson.empty());
    CHECK(hubData.library.size() == 1 && hubData.library[0].id == "tt1000005");
    CHECK_EQ(hubData.syncedAt, (int64_t) 1797000000);
    CHECK(hubData.accountId.empty());          // learnt at the next sync (NATIVE6)
    CHECK(hubData.boardWeights.board.empty());  // read at the next sync (1.1.0)
    CHECK_EQ(hubData.boardLooks().size(), (size_t) 1);   // its one board catalog, in the account's order

    // saved by 1.1.0 and read again: the same data, no damaged copies
    CHECK(profiles.save() && settings.save() && library.save());
    CHECK(fs::writeFileAtomic(dir + "stremio/p3.json", hubData.serialize()));
    ProfileStore profilesAgain(dir);
    CHECK(profilesAgain.load());
    CHECK(profilesAgain.profiles().size() == 3 && profilesAgain.find("p3")->stremioSignedIn());
    CHECK(profilesAgain.find("p3")->username == "viewer@example.invalid");
    CHECK(profilesAgain.find("p1") && profilesAgain.find("p1")->password == "examplepass");
    SettingsStore settingsAgain(dir);
    CHECK(settingsAgain.load());
    checkSettings(settingsAgain.get());
    LibraryStore libraryAgain(dir);
    CHECK(libraryAgain.load());
    libraryAgain.setProfile("p1");
    CHECK(libraryAgain.progressOf(iptv::ContentType::Movie, "501") != nullptr);
    hub::HubData hubAgain;
    CHECK(fs::readFile(dir + "stremio/p3.json", text, 64u << 20, &err) && hubAgain.deserialize(text, &err));
    CHECK(hubAgain.addons.size() == 1 && hubAgain.library.size() == 1);
    for (const char *f: {"profiles.json", "settings.json", "favorites.json", "history.json", "stremio/p3.json"}) {
        CHECK(!fs::exists(dir + f + std::string(".damaged")));
    }
    // the settings file no longer carries the rows that are gone (an older build reading it takes its own defaults)
    std::string saved;
    CHECK(fs::readFile(dir + "settings.json", saved, 1u << 20, &err));
    for (const char *gone: {"retryOnStall", "smoothScrolling", "showTechnicalInfo", "torrentUploadKiB", "torrentDht",
                            "torrentKeepSharing", "torrentCacheGiB"}) {
        CHECK(saved.find(std::string("\"") + gone + "\"") == std::string::npos);
    }
}

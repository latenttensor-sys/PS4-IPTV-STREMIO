// SMB / NAS integration test: src/smb (libsmb2 6.3) against a stock Samba 4.17 in Docker (tests/smb/run-smb-it.sh).
// The server's shares: media (user v7user), sealed (the same files, encryption required), public (guest), locked
// (another user only); a second server speaks SMB1 (NT1) only. The media folder holds the validation film, the
// 1080p kit film and a 5 GiB sparse file with markers at every GiB (64-bit offsets).
#include "check.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <mpv/client.h>
#include <mpv/stream_cb.h>

#include "platform/clock.h"
#include "smb/mpv_bridge.h"
#include "smb/smb_client.h"
#include "smb/smb_reader.h"

using namespace smb;

namespace {
    std::string env(const char *name, const char *fallback) {
        const char *v = getenv(name);
        return v != nullptr && *v ? v : fallback;
    }

    Server server(const std::string &share = "", const std::string &user = "v7user",
                  const std::string &password = "v7-test-pass") {
        Server s;
        s.id = "smb-1";
        s.host = "127.0.0.1";
        s.port = atoi(env("V7_SMB_PORT", "14450").c_str());
        s.share = share;
        s.user = user;
        s.password = password;
        return s;
    }

    std::string media() {
        return env("V7_SMB_MEDIA", "build/v7-next-work/smb-media/media");
    }

    bool readLocal(const std::string &path, int64_t pos, int64_t n, std::vector<char> &out) {
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            return false;
        }
        f.seekg(pos);
        out.resize((size_t) n);
        f.read(out.data(), n);
        out.resize((size_t) f.gcount());
        return true;
    }

    int docker(const std::string &args) {
        const std::string cmd = "docker " + args + " >/dev/null 2>&1";
        return system(cmd.c_str());
    }

    double now() {
        return clockx::monotonic();
    }

    // reads the whole file through a Reader in mpv's way (pieces of up to 1 MiB, sometimes smaller) and compares it
    bool sameAsLocal(Reader &r, const std::string &local, int64_t from, int64_t bytes, double &seconds) {
        std::ifstream f(local, std::ios::binary);
        f.seekg(from);
        std::vector<char> a(1 << 20), b(1 << 20);
        int64_t pos = from;
        const double t0 = now();
        size_t step = 0;
        while (pos < from + bytes) {
            const int64_t want = std::min<int64_t>(step++ % 3 == 0 ? 65536 : 1 << 20, from + bytes - pos);
            const int64_t n = r.read(pos, a.data(), want, nullptr);
            if (n <= 0) {
                std::printf("    read failed at %lld: %s %s\n", (long long) pos, errorName(r.lastError().error),
                            r.lastError().detail.c_str());
                return false;
            }
            f.read(b.data(), n);
            if (f.gcount() != n || memcmp(a.data(), b.data(), (size_t) n) != 0) {
                std::printf("    bytes differ at %lld\n", (long long) pos);
                return false;
            }
            pos += n;
        }
        seconds = now() - t0;
        return true;
    }
}

TEST(smb_shares_and_sign_in_errors) {
    std::vector<ShareInfo> shares;
    Result r = listShares(server(), shares, nullptr);
    CHECK(r.ok());
    std::vector<std::string> names;
    for (const auto &s: shares) names.push_back(s.name);
    CHECK((names == std::vector<std::string>{"locked", "media", "public", "sealed"}));   // IPC$ left out
    // a wrong password: a sign-in error, never a retry-worthy one
    r = listShares(server("", "v7user", "wrong"), shares, nullptr);
    CHECK(r.error == Error::Auth);
    CHECK(!transient(r.error));
    CHECK(r.detail.find("wrong") == std::string::npos);   // the password never appears in the detail
    // nothing listening on that port: unreachable, quickly
    Server none = server();
    none.port = 1;
    const double t0 = now();
    r = listShares(none, shares, nullptr);
    CHECK(r.error == Error::Unreachable);
    CHECK(now() - t0 < 5);
    // a name that does not resolve
    Server unknown = server();
    unknown.host = "no-such-host.invalid";
    r = listShares(unknown, shares, nullptr);
    CHECK(r.error == Error::Unreachable || r.error == Error::Other);
    std::printf("    unresolvable host: %s (%s)\n", errorName(r.error), r.detail.c_str());
}

TEST(smb_share_access_rules) {
    Connection c;
    Result r = c.open(server(), "nosuchshare", nullptr);
    CHECK(r.error == Error::NoShare);
    r = c.open(server(), "locked", nullptr);   // valid users = someoneelse
    CHECK(r.error == Error::Denied || r.error == Error::NoShare);
    std::printf("    locked share: %s (%s)\n", errorName(r.error), r.detail.c_str());
    r = c.open(server(), "media", nullptr);
    CHECK(r.ok());
    CHECK(c.dialect() == "SMB 3.1.1");
    std::printf("    media: %s, largest read %u KB\n", c.dialect().c_str(), c.maxRead() >> 10);
    std::vector<DirEntry> entries;
    bool truncated = true;
    r = c.list("Filmler", entries, truncated, nullptr);
    CHECK(r.ok() && !truncated);
    bool film = false, folder = false;
    for (const auto &e: entries) {
        film |= e.name == "film-audio.mkv" && !e.directory && e.size == 68494171;
        folder |= e.name == "\xC3\x87ocuk Filmleri" && e.directory;   // UTF-8 names come through as they are
        CHECK(e.name != "." && e.name != "..");
    }
    CHECK(film && folder);
    r = c.list("Filmler/nothing-here", entries, truncated, nullptr);
    CHECK(r.error == Error::NotFound);
    DirEntry st;
    r = c.stat("Series/Show S01/big-5g.bin", st, nullptr);
    CHECK(r.ok() && st.size == 5368713216LL && !st.directory);
    std::string text;
    r = c.readSmall("Filmler/film-audio.en.srt", 1 << 20, text, nullptr);
    CHECK(r.ok() && text.size() == 4764);
    r = c.readSmall("Filmler/film-audio.mkv", 1 << 20, text, nullptr);   // too large for a subtitle
    CHECK(r.error == Error::Other && text.empty());
}

TEST(smb_guest_and_encrypted_shares) {
    Connection g;
    Result r = g.open(server("", "", ""), "public", nullptr);
    CHECK(r.ok());
    std::vector<DirEntry> entries;
    bool truncated = false;
    r = g.list("", entries, truncated, nullptr);
    CHECK(r.ok() && entries.size() == 1 && entries[0].name == "readme.txt");
    // the guest may not open the user's share
    r = g.open(server("", "", ""), "media", nullptr);
    CHECK(!r.ok());
    std::printf("    guest on media: %s\n", errorName(r.error));
    // encryption required by the share: libsmb2 seals the session (AES-128-CCM / GCM per the 3.1.1 negotiation)
    Reader sealed(server(), "sealed", "Filmler/film-audio.mkv");
    r = sealed.open(nullptr);
    CHECK(r.ok());
    double seconds = 0;
    CHECK(sameAsLocal(sealed, media() + "/Filmler/film-audio.mkv", 0, 68494171, seconds));
    std::printf("    sealed share: 68 MB read and compared in %.2f s (%.0f MB/s)\n", seconds, 68.5 / seconds);
}

TEST(smb_refuses_smb1_only_servers) {
    Server old = server();
    old.port = atoi(env("V7_SMB1_PORT", "14451").c_str());
    std::vector<ShareInfo> shares;
    Result r = listShares(old, shares, nullptr);
    CHECK(!r.ok());
    CHECK(r.error == Error::Protocol);   // said as "no SMB2 / SMB3", never as "not reachable"
    std::printf("    SMB1-only server: %s (%s)\n", errorName(r.error), r.detail.c_str());
}

TEST(smb_reader_whole_file_seeks_and_64bit_offsets) {
    Reader r(server(), "media", "Filmler/film-audio.mkv");
    CHECK(r.open(nullptr).ok());
    CHECK_EQ(r.size(), (int64_t) 68494171);
    double seconds = 0;
    CHECK(sameAsLocal(r, media() + "/Filmler/film-audio.mkv", 0, r.size(), seconds));
    ReaderStats s = r.stats();
    std::printf("    68 MB in %.2f s (%.0f MB/s): %lld reads, %lld requests of %u KB, %lld asked for before the read "
                "(%lld arrived, %lld waited), %d in flight at most\n", seconds, 68.5 / seconds, (long long) s.reads,
                (long long) s.requests, s.chunk >> 10, (long long) s.ahead, (long long) s.hits, (long long) s.waits,
                s.maxInFlight);
    CHECK(s.maxInFlight <= MAX_AHEAD + 1);
    CHECK(s.ahead >= s.reads - 2);   // forward reading: every chunk but the first had been asked for in advance
    CHECK(s.requests <= 66);         // each chunk asked for once
    CHECK(r.chunksHeld() <= (size_t) MAX_AHEAD + 2);
    // random seeks, as mpv does them (index at the end, back to the start, jumps)
    std::mt19937 rng(7);
    std::vector<char> a(300000), b;
    for (int i = 0; i < 60; i++) {
        const int64_t pos = (int64_t) (rng() % (uint32_t) r.size());
        const int64_t n = r.read(pos, a.data(), (int64_t) (rng() % 299999) + 1, nullptr);
        CHECK(n > 0);
        readLocal(media() + "/Filmler/film-audio.mkv", pos, n, b);
        CHECK((int64_t) b.size() == n && memcmp(a.data(), b.data(), (size_t) n) == 0);
    }
    CHECK(r.chunksHeld() <= (size_t) MAX_AHEAD + 2 + 8);
    CHECK_EQ(r.read(r.size(), a.data(), 10, nullptr), (int64_t) 0);       // the end
    CHECK_EQ(r.read(r.size() + 5, a.data(), 10, nullptr), (int64_t) 0);
    // past 4 GiB
    Reader big(server(), "media", "Series/Show S01/big-5g.bin");
    CHECK(big.open(nullptr).ok());
    CHECK_EQ(big.size(), (int64_t) 5368713216LL);
    for (int g = 0; g < 6; g++) {
        const int64_t pos = g < 5 ? (int64_t) g << 30 : big.size() - 64;
        char m[64];
        int64_t got = 0;
        while (got < 64) {
            const int64_t n = big.read(pos + got, m + got, 64 - got, nullptr);
            if (n <= 0) break;
            got += n;
        }
        char want[9];
        snprintf(want, sizeof want, "V7MARK%02d", g);
        CHECK(got == 64 && memcmp(m, want, 8) == 0 && memcmp(m + 56, want, 8) == 0);
    }
    CHECK_EQ(big.read(big.size() - 10, a.data(), 100, nullptr), (int64_t) 10);   // the last 10 bytes, no more
}

TEST(smb_reader_read_ahead_against_one_request_at_a_time) {
    // with 10 ms more delay each way (netem in the container: a Wi-Fi-like round trip), one request at a time pays
    // the round trip per chunk; the read-ahead keeps several in flight
    if (docker("exec " + env("V7_SMB_CONTAINER", "v7-smb-it") + " tc qdisc add dev eth0 root netem delay 10ms") != 0) {
        std::printf("    netem not available in the container: skipped (measured without delay only)\n");
        return;
    }
    const int64_t bytes = 200LL << 20;
    double with = 0, without = 0;
    {
        Reader r(server(), "media", "Filmler/film-1080.mkv");
        CHECK(r.open(nullptr).ok());
        r.setMaxAhead(0);
        CHECK(sameAsLocal(r, media() + "/Filmler/film-1080.mkv", 100LL << 20, bytes, without));
    }
    {
        Reader r(server(), "media", "Filmler/film-1080.mkv");
        CHECK(r.open(nullptr).ok());
        CHECK(sameAsLocal(r, media() + "/Filmler/film-1080.mkv", 300LL << 20, bytes, with));
        const ReaderStats s = r.stats();
        std::printf("    read-ahead %d: %.1f MB/s (%lld waited, %lld ready); one at a time: %.1f MB/s\n", MAX_AHEAD,
                    200 / with, (long long) s.waits, (long long) s.hits, 200 / without);
    }
    docker("exec " + env("V7_SMB_CONTAINER", "v7-smb-it") + " tc qdisc del dev eth0 root");
    CHECK(with < without * 0.6);   // at least 1.6x faster
    CHECK(200 / with > 20);        // a 4K film needs ~10 MB/s
}

TEST(smb_reader_reconnects_after_a_server_restart) {
    Reader r(server(), "media", "Filmler/film-audio.mkv");
    CHECK(r.open(nullptr).ok());
    std::vector<char> a(1 << 20), b;
    int64_t pos = 0;
    for (int i = 0; i < 10; i++) {
        const int64_t n = r.read(pos, a.data(), 1 << 20, nullptr);
        CHECK(n > 0);
        pos += n;
    }
    // the server goes away and comes back (a NAS restarting): the session and the open file are gone
    CHECK(docker("restart -t 0 " + env("V7_SMB_CONTAINER", "v7-smb-it")) == 0);
    const double t0 = now();
    double seconds = 0;
    CHECK(sameAsLocal(r, media() + "/Filmler/film-audio.mkv", pos, r.size() - pos, seconds));
    const ReaderStats s = r.stats();
    CHECK(s.reconnects >= 1);
    std::printf("    went on after the restart: %d reconnection(s), the rest read in %.1f s\n", s.reconnects, now() - t0);
}

TEST(smb_reader_gives_up_and_cancels_in_time) {
    const std::string name = env("V7_SMB_CONTAINER", "v7-smb-it");
    Reader r(server(), "media", "Filmler/film-audio.mkv");
    CHECK(r.open(nullptr).ok());
    std::vector<char> a(1 << 20);
    CHECK(r.read(0, a.data(), 1000, nullptr) > 0);
    // the server stops answering (paused, the socket stays open): a cancel from another thread ends the wait at once
    CHECK(docker("pause " + name) == 0);
    std::atomic<bool> cancel{false};
    std::thread t([&cancel]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        cancel = true;
    });
    double t0 = now();
    CHECK_EQ(r.read(40LL << 20, a.data(), 1000, &cancel), (int64_t) -1);
    const double cancelled = now() - t0;
    t.join();
    CHECK(r.lastError().error == Error::Cancelled);
    CHECK(cancelled < 1.5);
    // without a cancel: the stalled request ends at its deadline, reconnection is tried until RECONNECT_SECONDS
    t0 = now();
    const int64_t n = r.read(41LL << 20, a.data(), 1000, nullptr);
    const double gaveUp = now() - t0;
    CHECK_EQ(n, (int64_t) -1);
    CHECK(transient(r.lastError().error));
    CHECK(gaveUp < REQUEST_SECONDS + RECONNECT_SECONDS + 3);
    std::printf("    cancelled after %.2f s; gave up after %.1f s (%s)\n", cancelled, gaveUp, errorName(r.lastError().error));
    CHECK(docker("unpause " + name) == 0);
    // and once it answers again, the same reader goes on
    std::this_thread::sleep_for(std::chrono::seconds(1));
    CHECK(r.read(42LL << 20, a.data(), 1000, nullptr) == 1000);
}

TEST(smb_bridge_addresses_hold_no_secrets) {
    Server s = server();
    const std::string a = bridge::registerFile(s, "media", "Filmler/film-audio.mkv");
    CHECK(bridge::isAddress(a));
    CHECK(a.find("v7-test-pass") == std::string::npos && a.find("v7user") == std::string::npos);
    CHECK(a.find("Filmler") == std::string::npos);
    CHECK_EQ(bridge::registerFile(s, "media", "Filmler/film-audio.mkv"), a);   // the same file: the same address
    s.password = "changed";
    CHECK(bridge::registerFile(s, "media", "Filmler/film-audio.mkv") != a);    // new credentials: a new entry
    CHECK_EQ(bridge::idOf("v7smb://12"), 12);
    CHECK_EQ(bridge::idOf("v7smb://"), -1);
    CHECK_EQ(bridge::idOf("v7smb://1x"), -1);
    CHECK_EQ(bridge::idOf("v7t://1"), -1);
}

// libmpv's two functions the bridge calls, as stand-ins: the test opens and reads "v7smb://" itself, through the
// very callbacks mpv would call (open, size, seek, read, cancel, close)
namespace {
    mpv_stream_cb_open_ro_fn g_open = nullptr;
}
extern "C" int mpv_stream_cb_add_ro(mpv_handle *, const char *protocol, void *, mpv_stream_cb_open_ro_fn open_fn) {
    if (strcmp(protocol, "v7smb") != 0) return -1;
    g_open = open_fn;
    return 0;
}
extern "C" const char *mpv_error_string(int) {
    return "error";
}

TEST(smb_bridge_reads_as_mpv_does) {
    CHECK(bridge::install(reinterpret_cast<mpv_handle *>(1)));
    CHECK(g_open != nullptr);
    if (g_open == nullptr) return;
    const std::string a = bridge::registerFile(server(), "media", "Filmler/film-audio.mkv");
    mpv_stream_cb_info info{};
    std::vector<char> uri(a.begin(), a.end());
    uri.push_back(0);
    CHECK_EQ(g_open(nullptr, uri.data(), &info), 0);
    CHECK_EQ(info.size_fn(info.cookie), (int64_t) 68494171);
    CHECK_EQ(info.seek_fn(info.cookie, 68494171 - 100), (int64_t) (68494171 - 100));
    std::vector<char> buf(1 << 20), want;
    CHECK_EQ(info.read_fn(info.cookie, buf.data(), 4096), (int64_t) 100);
    readLocal(media() + "/Filmler/film-audio.mkv", 68494171 - 100, 100, want);
    CHECK(memcmp(buf.data(), want.data(), 100) == 0);
    CHECK_EQ(info.read_fn(info.cookie, buf.data(), 4096), (int64_t) 0);
    CHECK(info.seek_fn(info.cookie, 68494171 + 1) < 0);
    CHECK_EQ(info.seek_fn(info.cookie, 0), (int64_t) 0);
    CHECK(info.read_fn(info.cookie, buf.data(), buf.size()) > 0);
    info.cancel_fn(info.cookie);
    CHECK_EQ(info.read_fn(info.cookie, buf.data(), buf.size()), (int64_t) -1);   // cancelled: mpv stops reading
    info.close_fn(info.cookie);
    // an unknown id and a file that is not there: the open fails (mpv reports "loading failed")
    char bad[] = "v7smb://99999";
    CHECK(g_open(nullptr, bad, &info) < 0);
    const std::string missing = bridge::registerFile(server(), "media", "Filmler/missing.mkv");
    uri.assign(missing.begin(), missing.end());
    uri.push_back(0);
    CHECK(g_open(nullptr, uri.data(), &info) < 0);
}

// ---- Local Media on a share (media/network_media): a folder as a drive's, a film's identity and subtitle files ----

#include "media/local_media.h"
#include "media/network_media.h"

namespace {
    bool sameFile(const std::string &a, const std::string &b) {
        std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
        if (!x || !y) {
            return false;
        }
        std::string ax((std::istreambuf_iterator<char>(x)), std::istreambuf_iterator<char>());
        std::string by((std::istreambuf_iterator<char>(y)), std::istreambuf_iterator<char>());
        return !ax.empty() && ax == by;
    }
}

TEST(smb_network_media_folders_identity_and_subtitles) {
    localmedia::Formats fm;
    fm.addDemuxer("matroska,webm", "mkv,mk3d,mka,mks");
    netmedia::Browser b(server());
    std::vector<ShareInfo> shares;
    CHECK(b.shares(shares, nullptr).ok());
    bool listed = false;
    for (const auto &s: shares) {
        listed = listed || s.name == "media";
    }
    CHECK(listed);
    // a folder: folders first, then the playable files; the subtitle file is not listed but its name is known
    localmedia::Listing l;
    std::vector<std::string> names;
    Result r = b.list("media", "Filmler", fm, l, &names, nullptr);
    CHECK(r.ok());
    CHECK_EQ(l.entries.size(), (size_t) 3);
    if (l.entries.size() == 3) {
        CHECK(l.entries[0].directory && l.entries[0].name == "\xC3\x87ocuk Filmleri");
        CHECK(l.entries[0].path == "Filmler/\xC3\x87ocuk Filmleri");
        CHECK(l.entries[1].name == "film-1080.mkv" && !l.entries[1].directory && l.entries[1].size > 0);
        CHECK(l.entries[2].name == "film-audio.mkv");
    }
    CHECK(std::find(names.begin(), names.end(), "film-audio.en.srt") != names.end());
    // the share's top, a sub-folder with nothing playable, a path outside the share, a missing folder
    CHECK(b.list("media", "", fm, l, nullptr, nullptr).ok() && l.entries.size() == 2);
    CHECK(b.list("media", "Filmler/\xC3\x87ocuk Filmleri", fm, l, nullptr, nullptr).ok() && l.entries.empty());
    CHECK(!b.list("media", "Filmler/../..", fm, l, nullptr, nullptr).ok());
    CHECK(b.list("media", "Nope", fm, l, nullptr, nullptr).error == Error::NotFound);
    // another share of the same server through the same Browser; one this account may not open
    CHECK(b.list("locked", "", fm, l, nullptr, nullptr).error == Error::Denied);
    CHECK(b.list("media", "Filmler", fm, l, &names, nullptr).ok());
    // playing: the same resume identity as the file on a drive (a copy NAS -> USB keeps its position), the
    // subtitle file next to it copied for the player
    const char *tmp = getenv("PS4IPTV_TEST_TMP");
    CHECK(tmp != nullptr);
    if (tmp == nullptr) return;
    const std::string cache = std::string(tmp) + "/network-subtitles";
    netmedia::Browser::Prepared p = b.prepare("media", "Filmler/film-audio.mkv", names, cache, nullptr);
    CHECK(p.result.ok());
    const std::string local = media() + "/Filmler/film-audio.mkv";
    CHECK(!p.resumeId.empty() && p.resumeId == localmedia::resumeId(local));
    std::printf("  resume id over SMB %s, from the drive %s\n", p.resumeId.c_str(), localmedia::resumeId(local).c_str());
    CHECK_EQ(p.subtitles, 1);
    CHECK(sameFile(p.sidecarDir + "/film-audio.en.srt", media() + "/Filmler/film-audio.en.srt"));
    // a film without subtitle files: the cache is emptied, not left with the previous film's
    netmedia::Browser::Prepared q = b.prepare("media", "Filmler/film-1080.mkv", names, cache, nullptr);
    CHECK(q.result.ok() && q.subtitles == 0);
    CHECK(!sameFile(cache + "/film-audio.en.srt", media() + "/Filmler/film-audio.en.srt"));
    CHECK(q.resumeId == localmedia::resumeId(media() + "/Filmler/film-1080.mkv"));
    // a missing file; after close() the next call connects again
    CHECK(b.prepare("media", "Filmler/gone.mkv", names, cache, nullptr).result.error == Error::NotFound);
    b.close();
    CHECK(b.list("media", "Filmler", fm, l, nullptr, nullptr).ok() && l.entries.size() == 3);
}

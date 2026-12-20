// NEXT1 P8: the network share rules that need no server (src/smb/smb_share, storage/smb_store). The protocol itself is
// tested against a real Samba server: tests/smb/run-smb-it.sh.
#include "check.h"

#include <cerrno>
#include <cstdlib>
#include <string>

#include "platform/fs.h"
#include "platform/redact.h"
#include "smb/smb_share.h"
#include "storage/smb_store.h"

using namespace smb;

TEST(smb_addresses_as_users_type_them) {
    Address a;
    CHECK(parseAddress("nas.local", a) && a.host == "nas.local" && a.port == 445 && a.share.empty() && a.path.empty());
    CHECK(parseAddress("  192.168.1.20  ", a) && a.host == "192.168.1.20");
    CHECK(parseAddress("\\\\NAS\\Movies", a) && a.host == "NAS" && a.share == "Movies" && a.path.empty());
    // what the V7 keyboard can type (it has no backslash)
    CHECK(parseAddress("192.168.1.20/Movies", a) && a.host == "192.168.1.20" && a.share == "Movies" && a.path.empty());
    CHECK(parseAddress("NAS/Movies/Films", a) && a.host == "NAS" && a.share == "Movies" && a.path == "Films");
    CHECK(parseAddress("//nas/Movies/Films/Action/", a) && a.share == "Movies" && a.path == "Films/Action");
    CHECK(parseAddress("smb://user@nas:4450/Movies", a) && a.host == "nas" && a.port == 4450 && a.user == "user"
          && a.share == "Movies");
    CHECK(parseAddress("SMB://WORKGROUP;bob@nas/x", a) && a.user == "bob");
    CHECK(parseAddress("[fe80::1]:445", a) && a.host == "[fe80::1]");
    CHECK(parseAddress("smb://[2001:db8::5]/Media", a) && a.host == "[2001:db8::5]" && a.share == "Media");
    // refused: a password in the address, other schemes, unsafe paths, broken hosts and ports
    CHECK(!parseAddress("smb://user:secret@nas/Movies", a));
    CHECK(!parseAddress("http://nas/Movies", a));
    CHECK(!parseAddress("//nas/Movies/../etc", a));
    CHECK(!parseAddress("", a));
    CHECK(!parseAddress("nas:0", a));
    CHECK(!parseAddress("nas:70000", a));
    CHECK(!parseAddress("nas:44x", a));
    CHECK(!parseAddress("n as", a));
    CHECK(!parseAddress("-nas", a));
    CHECK(!parseAddress("[fe80::1", a));
    CHECK(!parseAddress("//nas/Mov:ies", a));
    CHECK(!parseAddress("smb://@nas/x", a));
}

TEST(smb_paths_never_leave_the_share) {
    std::string out;
    CHECK(normalizePath("a//b/./c/", out) && out == "a/b/c");
    CHECK(normalizePath("", out) && out.empty());
    CHECK(normalizePath("/", out) && out.empty());
    CHECK(!normalizePath("a/../b", out) && out.empty());
    CHECK(!normalizePath("..", out));
    CHECK(!normalizePath("a\\b", out));                 // a backslash is a separator on the server: refused
    CHECK(!normalizePath(std::string("a\x01" "b"), out));
    CHECK(normalizePath("\xC3\x87ocuk Filmleri/Film.mkv", out) && out == "\xC3\x87ocuk Filmleri/Film.mkv");
    CHECK(safeName("Film (2024).mkv") && !safeName("..") && !safeName("") && !safeName("a/b"));
    CHECK_EQ(join("", "a"), std::string("a"));
    CHECK_EQ(join("a/b", "c"), std::string("a/b/c"));
    CHECK_EQ(parent("a/b/c"), std::string("a/b"));
    CHECK_EQ(parent("a"), std::string(""));
    CHECK(validShare("Movies") && validShare("My Films") && !validShare("") && !validShare("a/b") && !validShare("C$*")
          && !validShare(std::string(81, 'x')));
}

TEST(smb_identity_and_targets) {
    Server s;
    s.host = "NAS.Local";
    s.user = "bob";
    s.password = "pw";
    CHECK_EQ(resumeId(s, "Movies", "Films/A.mkv"), std::string("smb://nas.local/movies/Films/A.mkv"));
    s.port = 4450;
    CHECK_EQ(resumeId(s, "Movies", ""), std::string("smb://nas.local:4450/movies"));
    CHECK(resumeId(s, "Movies", "x").find("bob") == std::string::npos);
    CHECK_EQ(hostLabel(s), std::string("NAS.Local:4450"));
    CHECK_EQ(connectTarget(s), std::string("NAS.Local:4450"));
    s.port = 445;
    CHECK_EQ(hostLabel(s), std::string("NAS.Local"));
    CHECK_EQ(s.title(), std::string("NAS.Local"));
    s.name = "Living room NAS";
    CHECK_EQ(s.title(), std::string("Living room NAS"));
    CHECK(!s.guest());
}

TEST(smb_errors_are_classified_for_the_user) {
    CHECK(classify(-EACCES, nt::LOGON_FAILURE, Step::Connect) == Error::Auth);
    CHECK(classify(-EACCES, nt::ACCESS_DENIED, Step::Share) == Error::Denied);
    CHECK(classify(-ENOENT, nt::BAD_NETWORK_NAME, Step::Share) == Error::NoShare);
    CHECK(classify(-ENOENT, nt::OBJECT_NAME_NOT_FOUND, Step::Open) == Error::NotFound);
    CHECK(classify(-ENOENT, 0, Step::Open) == Error::NotFound);
    CHECK(classify(-ENOENT, 0, Step::Share) == Error::NoShare);
    CHECK(classify(-ECONNREFUSED, 0, Step::Connect) == Error::Unreachable);
    CHECK(classify(-ECONNRESET, 0, Step::Connect) == Error::Unreachable);
    CHECK(classify(-ECONNRESET, 0, Step::Read) == Error::Timeout);
    CHECK(classify(-ETIMEDOUT, 0, Step::Read) == Error::Timeout);
    CHECK(classify(0, nt::NETWORK_SESSION_EXPIRED, Step::Read) == Error::Timeout);
    CHECK(classify(-ECANCELED, 0, Step::Read) == Error::Cancelled);
    CHECK(classify(0, 0, Step::Read) == Error::None);
    // what another attempt can change, and what it cannot
    CHECK(transient(Error::Timeout) && transient(Error::Unreachable));
    CHECK(!transient(Error::Auth) && !transient(Error::Denied) && !transient(Error::NotFound) && !transient(Error::NoShare)
          && !transient(Error::Protocol) && !transient(Error::Cancelled));
    for (Error e: {Error::None, Error::Unreachable, Error::Timeout, Error::Auth, Error::Denied, Error::NoShare,
                   Error::NotFound, Error::Protocol, Error::Encryption, Error::Cancelled, Error::Other}) {
        CHECK(std::string(errorKey(e)).compare(0, 4, "smb.") == 0);
        CHECK(*errorName(e) != 0);
    }
}

TEST(smb_store_keeps_servers_and_masks_their_passwords) {
    const char *tmp = std::getenv("PS4IPTV_TEST_TMP");
    CHECK(tmp != nullptr);
    if (tmp == nullptr) return;
    const std::string dir = std::string(tmp) + "/smb-store";
    fs::ensureDir(dir);
    fs::removeFile(dir + "/network_shares.json");
    fs::removeFile(dir + "/network_shares.json.bak");
    SmbStore store(dir);
    CHECK(store.load());
    CHECK(store.servers().empty());
    Server s;
    s.name = "NAS";
    s.host = "nas.local";
    s.share = "Movies";
    s.user = "bob";
    s.password = "Very-Secret-42";
    const std::string id = store.upsert(s, 1000);
    CHECK_EQ(id, std::string("smb-1"));
    Server g;
    g.host = "192.168.1.20";
    CHECK_EQ(store.upsert(g, 1001), std::string("smb-2"));
    CHECK(store.save());
    // the password never reaches a log line
    CHECK(redact::apply("signing in with Very-Secret-42").find("Very-Secret-42") == std::string::npos);
    SmbStore again(dir);
    CHECK(again.load());
    CHECK_EQ(again.servers().size(), (size_t) 2);
    const Server *f = again.find("smb-1");
    CHECK(f != nullptr && f->password == "Very-Secret-42" && f->share == "Movies" && f->createdAt == 1000);
    CHECK((again.hosts() == std::vector<std::string>{"nas.local", "192.168.1.20"}));
    // an edit keeps the id and its creation time; removing works
    Server e = *f;
    e.name = "Renamed";
    CHECK_EQ(again.upsert(e, 5000), std::string("smb-1"));
    CHECK(again.find("smb-1")->createdAt == 1000 && again.find("smb-1")->name == "Renamed");
    CHECK(again.remove("smb-2") && !again.remove("smb-2"));
    CHECK(again.save());
    // a damaged file: the previous copy (.bak) comes back
    CHECK(fs::writeFileAtomic(dir + "/network_shares.json", "{ broken"));
    SmbStore damaged(dir);
    std::string warning;
    CHECK(damaged.load(&warning));
    CHECK(!warning.empty());
    CHECK(damaged.servers().size() >= 1);
    // entries this build cannot use safely are skipped, never repaired by guessing
    SmbStore parse(dir);
    CHECK(parse.deserialize("{\"version\":1,\"servers\":[{\"id\":\"smb-1\",\"host\":\"bad host\"},"
                            "{\"id\":\"smb-2\",\"host\":\"ok.local\",\"port\":99999},"
                            "{\"id\":\"smb-3\",\"host\":\"ok.local\",\"share\":\"a/b\"},"
                            "{\"id\":\"smb-4\",\"host\":\"ok.local\",\"share\":\"Movies\"},"
                            "{\"id\":\"smb-4\",\"host\":\"dup.local\"}]}"));
    CHECK_EQ(parse.servers().size(), (size_t) 1);
    CHECK(!parse.deserialize("{\"version\":2,\"servers\":[]}"));
    // at most MAX_SERVERS
    SmbStore many(dir + "/many");
    for (size_t i = 0; i < SmbStore::MAX_SERVERS; i++) {
        Server x;
        x.host = "h" + std::to_string(i);
        CHECK(!many.upsert(x, 1).empty());
    }
    Server over;
    over.host = "one-too-many";
    CHECK(many.upsert(over, 1).empty());
}

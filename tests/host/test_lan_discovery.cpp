// Host unit tests for Jellyfin/Seerr LAN discovery helpers (no sockets, no libcurl).
#include <string>
#include <vector>

#include "check.h"
#include "../../src/iptv/lan_discovery.h"

using namespace landisc;

TEST(lan_discovery_parse_jellyfin_reply) {
    JellyfinServer srv;
    CHECK(parseJellyfinDiscovery(
            R"({"Address":"http://192.168.1.10:8096/","Id":"abc123","Name":"Living Room"})", srv));
    CHECK_EQ(srv.name, std::string("Living Room"));
    CHECK_EQ(srv.address, std::string("http://192.168.1.10:8096"));
    CHECK_EQ(srv.id, std::string("abc123"));

    // Falls back to EndpointAddress when Address is empty
    CHECK(parseJellyfinDiscovery(
            R"({"Address":"","EndpointAddress":"192.168.1.25:8096/","Id":"ep1","Name":"NAS"})", srv));
    CHECK_EQ(srv.address, std::string("http://192.168.1.25:8096"));
    CHECK_EQ(srv.id, std::string("ep1"));
    CHECK_EQ(srv.name, std::string("NAS"));

    // Rejects empty/missing address and malformed JSON
    CHECK(!parseJellyfinDiscovery(R"({"Name":"NoAddr","Id":"x"})", srv));
    CHECK(!parseJellyfinDiscovery(R"({"Address":"   ","EndpointAddress":"","Id":"x"})", srv));
    CHECK(!parseJellyfinDiscovery("not json", srv));
    CHECK(!parseJellyfinDiscovery("[]", srv));
    CHECK(!parseJellyfinDiscovery("", srv));
}

TEST(lan_discovery_extract_host) {
    CHECK_EQ(extractHost("  http://user:pass@192.168.1.10:8096/jellyfin?x=1#top  "), std::string("192.168.1.10"));
    CHECK_EQ(extractHost("https://Media.Local:5055/api/v1"), std::string("media.local"));
    CHECK_EQ(extractHost("192.168.1.224:5055"), std::string("192.168.1.224"));
    CHECK_EQ(extractHost("http://[::1]:5055/login"), std::string("::1"));
    CHECK_EQ(extractHost("[FE80::1]"), std::string("fe80::1"));
    CHECK_EQ(extractHost("2001:db8::1"), std::string("2001:db8::1"));
    CHECK_EQ(extractHost("example.com/"), std::string("example.com"));
    CHECK(extractHost("").empty());
    CHECK(extractHost("   ").empty());
    CHECK(extractHost("http://").empty());
}

TEST(lan_discovery_subnet_prefix_24) {
    CHECK_EQ(subnetPrefix24("192.168.1.224"), std::string("192.168.1."));
    CHECK_EQ(subnetPrefix24("http://10.0.0.5:8096/jf"), std::string("10.0.0."));
    CHECK_EQ(subnetPrefix24("172.16.42.1"), std::string("172.16.42."));

    CHECK(subnetPrefix24("jellyfin.local").empty());
    CHECK(subnetPrefix24("http://[::1]:8096").empty());
    CHECK(subnetPrefix24("999.1.1.1").empty());
    CHECK(subnetPrefix24("192.168.1").empty());
    CHECK(subnetPrefix24("192.168.1.1.1").empty());
    CHECK(subnetPrefix24("192.168.01.1").empty());
    CHECK(subnetPrefix24("").empty());
}

TEST(lan_discovery_seerr_candidate_hosts) {
    std::vector<std::string> full = seerrCandidateHosts("http://192.168.1.50:8096", true);
    CHECK_EQ(full.size(), (size_t) 254);
    CHECK_EQ(full.front(), std::string("192.168.1.50"));
    int matches = 0;
    for (const auto &h: full) {
        if (h == "192.168.1.50") {
            matches++;
        }
    }
    CHECK_EQ(matches, 1);

    std::vector<std::string> onlyPref = seerrCandidateHosts("http://192.168.1.50:8096", false);
    CHECK_EQ(onlyPref.size(), (size_t) 1);
    CHECK_EQ(onlyPref[0], std::string("192.168.1.50"));

    std::vector<std::string> hostname = seerrCandidateHosts("http://home.local:8096", true);
    CHECK_EQ(hostname.size(), (size_t) 1);
    CHECK_EQ(hostname[0], std::string("home.local"));

    CHECK(seerrCandidateHosts("", true).empty());
}

TEST(lan_discovery_valid_seerr_status_and_urls) {
    std::string ver;
    CHECK(isValidSeerrStatus(200, R"({"version":"3.5.2","commitTag":"abc"})", ver));
    CHECK_EQ(ver, std::string("3.5.2"));

    ver.clear();
    CHECK(!isValidSeerrStatus(404, R"({"version":"3.5.2"})", ver));
    CHECK(!isValidSeerrStatus(500, R"({"version":"3.5.2"})", ver));
    CHECK(!isValidSeerrStatus(0, R"({"version":"3.5.2"})", ver));
    CHECK(!isValidSeerrStatus(200, "<html>not seerr</html>", ver));
    CHECK(!isValidSeerrStatus(200, R"({"ok":true})", ver));

    CHECK_EQ(buildSeerrUrl("192.168.1.224"), std::string("http://192.168.1.224:5055"));
    CHECK_EQ(buildSeerrUrl("http://192.168.1.224:8096/jf", 5056), std::string("http://192.168.1.224:5056"));
    CHECK_EQ(buildSeerrUrl("::1"), std::string("http://[::1]:5055"));
    CHECK(buildSeerrUrl("").empty());
    CHECK(buildSeerrUrl("192.168.1.1", 0).empty());

    CHECK_EQ(buildSeerrStatusUrl("http://192.168.1.224:5055"), std::string("http://192.168.1.224:5055/api/v1/status"));
    CHECK_EQ(buildSeerrStatusUrl("http://192.168.1.224:5055/"), std::string("http://192.168.1.224:5055/api/v1/status"));
    CHECK(buildSeerrStatusUrl("").empty());
}

TEST(lan_discovery_dedup_jellyfin_servers) {
    std::vector<JellyfinServer> list = {
            {"First", "http://192.168.1.10:8096", "ABC"},
            {"DupId", "http://192.168.1.11:8096", "abc"},
            {"DupAddr", "HTTP://192.168.1.10:8096", ""},
            {"Second", "http://192.168.1.20:8096", "def"}
    };
    dedupJellyfinServers(list);
    CHECK_EQ(list.size(), (size_t) 2);
    CHECK_EQ(list[0].name, std::string("First"));
    CHECK_EQ(list[1].name, std::string("Second"));
}

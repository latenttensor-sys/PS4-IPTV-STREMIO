// Host-testable LAN discovery helpers for Jellyfin (UDP 7359) and Seerr (HTTP :5055 /api/v1/status).
// Pure parsing/address helpers work on every platform without libcurl or OS socket calls.
// Socket helpers use POSIX/FreeBSD sockets (no SIOCGIFCONF, no SOCK_NONBLOCK/SOCK_CLOEXEC, explicit MSG_NOSIGNAL).

#ifndef PS4IPTV_IPTV_LAN_DISCOVERY_H
#define PS4IPTV_IPTV_LAN_DISCOVERY_H

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace landisc {

    using CancelFlag = std::shared_ptr<std::atomic<bool>>;

    struct JellyfinServer {
        std::string name;
        std::string address;
        std::string id;
    };

    struct SeerrServer {
        std::string url;
        std::string version;
    };

    // Parse one Jellyfin UDP 7359 discovery JSON reply (Name, Address/EndpointAddress, Id).
    // Normalizes address via url::normalizeServer (no trailing slash). Rejects empty/invalid address.
    bool parseJellyfinDiscovery(const std::string &jsonBody, JellyfinServer &out);

    // Strip scheme, userinfo, path/query/fragment, port, and IPv6 brackets. Returns lowercased host or "".
    std::string extractHost(const std::string &urlOrHost);

    // Returns "a.b.c." for a valid dotted-quad IPv4 address (or URL containing one), else "".
    std::string subnetPrefix24(const std::string &ipOrUrl);

    // Candidate hosts for Seerr probing: preferred host first, then <prefix>1..254 deduped when includeSubnetScan is true.
    std::vector<std::string> seerrCandidateHosts(const std::string &preferredUrlOrHost, bool includeSubnetScan = true);

    // Validate an HTTP /api/v1/status response as a Seerr server (reuses seerr::parseStatus).
    bool isValidSeerrStatus(long httpStatus, const std::string &body, std::string &versionOut);

    // Build "http://<host>:<port>" (brackets IPv6 literals). Returns "" if host or port is invalid.
    std::string buildSeerrUrl(const std::string &host, int port = 5055);

    // Build "<baseUrl>/api/v1/status" (strips trailing slash). Returns "" if baseUrl is empty.
    std::string buildSeerrStatusUrl(const std::string &baseUrl);

    // Remove duplicate Jellyfin entries by case-insensitive Id or Address while preserving first-seen order.
    void dedupJellyfinServers(std::vector<JellyfinServer> &list);

    // Broadcast "who is JellyfinServer?" to 255.255.255.255:7359 and collect unique replies until timeout or cancel.
    // Returns empty on Windows.
    std::vector<JellyfinServer> discoverJellyfinUdp(const CancelFlag &cancel = {}, int timeoutMs = 1800);

    // Single-thread non-blocking TCP connect() + poll() sweep in batches, checking SO_ERROR == 0.
    // Never sends any bytes. Expects dotted-quad IPv4 strings (skips non-IPv4 without DNS). Returns empty on Windows.
    std::vector<std::string> scanTcpPort(const std::vector<std::string> &hosts, int port, int batchSize = 32,
                                         int connectTimeoutMs = 350, const CancelFlag &cancel = {});
}

#endif // PS4IPTV_IPTV_LAN_DISCOVERY_H

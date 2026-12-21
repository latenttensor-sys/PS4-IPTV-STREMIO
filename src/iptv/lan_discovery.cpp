#include "lan_discovery.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <unordered_set>

#include "../core/json.h"
#include "../core/url.h"
#include "seerr_api.h"

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include "../platform/clock.h"

// OpenOrbis musl headers define Linux MSG_NOSIGNAL (0x4000), which maps to MSG_NBIO on FreeBSD 9 (PS4).
#if defined(__ORBIS__)
#define LANDISC_MSG_NOSIGNAL 0x20000
#else
#define LANDISC_MSG_NOSIGNAL MSG_NOSIGNAL
#endif
#endif

namespace landisc {

    namespace {
        bool isCanceled(const CancelFlag &cancel) {
            return cancel != nullptr && cancel->load();
        }

        bool isDigits(const std::string &s) {
            if (s.empty()) {
                return false;
            }
            for (unsigned char c: s) {
                if (!std::isdigit(c)) {
                    return false;
                }
            }
            return true;
        }

#if !defined(_WIN32)
        bool setNonBlocking(int fd) {
            const int flags = fcntl(fd, F_GETFL, 0);
            if (flags < 0) {
                return false;
            }
            return fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
        }
#endif
    }

    bool parseJellyfinDiscovery(const std::string &jsonBody, JellyfinServer &out) {
        if (jsonBody.empty()) {
            return false;
        }
        json::Value root;
        if (!json::parse(jsonBody, root) || !root.isObject()) {
            return false;
        }
        std::string rawAddr = url::trim(root["Address"].asString());
        if (rawAddr.empty()) {
            rawAddr = url::trim(root["EndpointAddress"].asString());
        }
        if (rawAddr.empty()) {
            return false;
        }
        url::Server norm = url::normalizeServer(rawAddr);
        if (!norm.ok || norm.base.empty()) {
            return false;
        }
        out = JellyfinServer();
        out.name = url::trim(root["Name"].asString());
        out.address = norm.base;
        out.id = url::trim(root["Id"].asString());
        return true;
    }

    std::string extractHost(const std::string &urlOrHost) {
        std::string s = url::trim(urlOrHost);
        if (s.empty()) {
            return "";
        }
        const size_t schemeEnd = s.find("://");
        if (schemeEnd != std::string::npos) {
            s = s.substr(schemeEnd + 3);
        }
        const size_t cut = s.find_first_of("/?#");
        if (cut != std::string::npos) {
            s = s.substr(0, cut);
        }
        const size_t at = s.rfind('@');
        if (at != std::string::npos) {
            s = s.substr(at + 1);
        }
        s = url::trim(s);
        if (s.empty()) {
            return "";
        }
        if (s.front() == '[') {
            const size_t close = s.find(']');
            if (close == std::string::npos || close <= 1) {
                return "";
            }
            return url::lower(s.substr(1, close - 1));
        }
        const size_t firstColon = s.find(':');
        const size_t lastColon = s.rfind(':');
        if (firstColon != std::string::npos && firstColon == lastColon) {
            const std::string portPart = s.substr(lastColon + 1);
            if (portPart.empty() || isDigits(portPart)) {
                s = s.substr(0, lastColon);
            }
        }
        return url::lower(url::trim(s));
    }

    std::string subnetPrefix24(const std::string &ipOrUrl) {
        const std::string host = extractHost(ipOrUrl);
        if (host.empty()) {
            return "";
        }
        int octets[4] = {0, 0, 0, 0};
        size_t pos = 0;
        for (int i = 0; i < 4; i++) {
            const size_t dot = (i < 3) ? host.find('.', pos) : std::string::npos;
            if (i < 3 && dot == std::string::npos) {
                return "";
            }
            const std::string part = (i < 3) ? host.substr(pos, dot - pos) : host.substr(pos);
            if (part.empty() || part.size() > 3 || !isDigits(part)) {
                return "";
            }
            if (part.size() > 1 && part[0] == '0') {
                return "";
            }
            int val = 0;
            for (char c: part) {
                val = val * 10 + (c - '0');
            }
            if (val < 0 || val > 255) {
                return "";
            }
            octets[i] = val;
            if (i < 3) {
                pos = dot + 1;
            }
        }
        return std::to_string(octets[0]) + "." + std::to_string(octets[1]) + "." + std::to_string(octets[2]) + ".";
    }

    std::vector<std::string> seerrCandidateHosts(const std::string &preferredUrlOrHost, bool includeSubnetScan) {
        std::vector<std::string> out;
        const std::string preferred = extractHost(preferredUrlOrHost);
        if (!preferred.empty()) {
            out.push_back(preferred);
        }
        if (!includeSubnetScan) {
            return out;
        }
        const std::string prefix = subnetPrefix24(preferred);
        if (prefix.empty()) {
            return out;
        }
        out.reserve(255);
        for (int i = 1; i <= 254; i++) {
            std::string candidate = prefix + std::to_string(i);
            if (candidate != preferred) {
                out.push_back(std::move(candidate));
            }
        }
        return out;
    }

    bool isValidSeerrStatus(long httpStatus, const std::string &body, std::string &versionOut) {
        if (httpStatus < 200 || httpStatus >= 300) {
            return false;
        }
        seerr::ServerStatus status;
        if (!seerr::parseStatus(body, status)) {
            return false;
        }
        versionOut = status.version;
        return true;
    }

    std::string buildSeerrUrl(const std::string &host, int port) {
        if (port <= 0 || port > 65535) {
            return "";
        }
        const std::string h = extractHost(host);
        if (h.empty()) {
            return "";
        }
        if (h.find(':') != std::string::npos) {
            return "http://[" + h + "]:" + std::to_string(port);
        }
        return "http://" + h + ":" + std::to_string(port);
    }

    std::string buildSeerrStatusUrl(const std::string &baseUrl) {
        std::string base = url::trim(baseUrl);
        while (!base.empty() && base.back() == '/') {
            base.pop_back();
        }
        if (base.empty()) {
            return "";
        }
        return base + "/api/v1/status";
    }

    void dedupJellyfinServers(std::vector<JellyfinServer> &list) {
        std::unordered_set<std::string> seenIds;
        std::unordered_set<std::string> seenAddrs;
        std::vector<JellyfinServer> unique;
        unique.reserve(list.size());
        for (auto &s: list) {
            const std::string idKey = url::lower(url::trim(s.id));
            const std::string addrKey = url::lower(url::trim(s.address));
            if (!idKey.empty() && seenIds.count(idKey) != 0) {
                continue;
            }
            if (!addrKey.empty() && seenAddrs.count(addrKey) != 0) {
                continue;
            }
            if (!idKey.empty()) {
                seenIds.insert(idKey);
            }
            if (!addrKey.empty()) {
                seenAddrs.insert(addrKey);
            }
            unique.push_back(std::move(s));
        }
        list = std::move(unique);
    }

    std::vector<JellyfinServer> discoverJellyfinUdp(const CancelFlag &cancel, int timeoutMs) {
#if defined(_WIN32)
        (void) cancel;
        (void) timeoutMs;
        return {};
#else
        std::vector<JellyfinServer> results;
        if (isCanceled(cancel)) {
            return results;
        }
        const int fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) {
            return results;
        }
        int broadcast = 1;
        if (setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &broadcast, sizeof(broadcast)) != 0 || !setNonBlocking(fd)) {
            close(fd);
            return results;
        }
        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_ANY);
        local.sin_port = 0;
        if (bind(fd, reinterpret_cast<const sockaddr *>(&local), sizeof(local)) != 0) {
            close(fd);
            return results;
        }

        static const char kProbe[] = "who is JellyfinServer?";
        sockaddr_in target{};
        target.sin_family = AF_INET;
        target.sin_addr.s_addr = htonl(INADDR_BROADCAST);
        target.sin_port = htons(7359);
        if (sendto(fd, kProbe, sizeof(kProbe) - 1, LANDISC_MSG_NOSIGNAL,
                   reinterpret_cast<const sockaddr *>(&target), sizeof(target)) < 0
            && errno != EAGAIN && errno != EWOULDBLOCK) {
            close(fd);
            return results;
        }

        const int clampedTimeout = timeoutMs > 0 ? timeoutMs : 1800;
        const double deadline = clockx::monotonic() + static_cast<double>(clampedTimeout) / 1000.0;
        char buf[4096];

        while (!isCanceled(cancel)) {
            const double remaining = deadline - clockx::monotonic();
            if (remaining <= 0.0) {
                break;
            }
            const int waitMs = std::min(100, std::max(1, static_cast<int>(remaining * 1000.0)));
            pollfd pfd{};
            pfd.fd = fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            const int pr = poll(&pfd, 1, waitMs);
            if (pr < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (pr == 0 || (pfd.revents & POLLIN) == 0) {
                continue;
            }
            for (;;) {
                sockaddr_in from{};
                socklen_t fromLen = sizeof(from);
                const ssize_t n = recvfrom(fd, buf, sizeof(buf) - 1, 0,
                                           reinterpret_cast<sockaddr *>(&from), &fromLen);
                if (n <= 0) {
                    break;
                }
                buf[n] = '\0';
                JellyfinServer srv;
                if (parseJellyfinDiscovery(std::string(buf, static_cast<size_t>(n)), srv)) {
                    results.push_back(std::move(srv));
                }
            }
        }
        close(fd);
        dedupJellyfinServers(results);
        return results;
#endif
    }

    std::vector<std::string> scanTcpPort(const std::vector<std::string> &hosts, int port, int batchSize,
                                         int connectTimeoutMs, const CancelFlag &cancel) {
#if defined(_WIN32)
        (void) hosts;
        (void) port;
        (void) batchSize;
        (void) connectTimeoutMs;
        (void) cancel;
        return {};
#else
        std::vector<std::string> openHosts;
        if (hosts.empty() || port <= 0 || port > 65535 || isCanceled(cancel)) {
            return openHosts;
        }
        const size_t batch = static_cast<size_t>(std::max(1, std::min(64, batchSize > 0 ? batchSize : 32)));
        const int timeoutMs = std::max(50, connectTimeoutMs);

        struct PendingConn {
            int fd;
            std::string host;
        };

        for (size_t offset = 0; offset < hosts.size() && !isCanceled(cancel); offset += batch) {
            const size_t end = std::min(hosts.size(), offset + batch);
            std::vector<PendingConn> pending;
            std::vector<pollfd> pfds;
            pending.reserve(end - offset);
            pfds.reserve(end - offset);

            for (size_t i = offset; i < end && !isCanceled(cancel); i++) {
                sockaddr_in addr{};
                addr.sin_family = AF_INET;
                addr.sin_port = htons(static_cast<uint16_t>(port));
                if (inet_pton(AF_INET, hosts[i].c_str(), &addr.sin_addr) != 1) {
                    continue;
                }
                const int fd = socket(AF_INET, SOCK_STREAM, 0);
                if (fd < 0) {
                    continue;
                }
                if (!setNonBlocking(fd)) {
                    close(fd);
                    continue;
                }
                const int rc = connect(fd, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr));
                if (rc == 0) {
                    openHosts.push_back(hosts[i]);
                    close(fd);
                    continue;
                }
                if (errno == EINPROGRESS) {
                    pending.push_back({fd, hosts[i]});
                    pollfd pfd{};
                    pfd.fd = fd;
                    pfd.events = POLLOUT;
                    pfd.revents = 0;
                    pfds.push_back(pfd);
                } else {
                    close(fd);
                }
            }

            const double deadline = clockx::monotonic() + static_cast<double>(timeoutMs) / 1000.0;
            while (!pending.empty() && !isCanceled(cancel)) {
                const double remaining = deadline - clockx::monotonic();
                if (remaining <= 0.0) {
                    break;
                }
                const int waitMs = std::min(50, std::max(1, static_cast<int>(remaining * 1000.0)));
                const int pr = poll(pfds.data(), static_cast<nfds_t>(pfds.size()), waitMs);
                if (pr < 0) {
                    if (errno == EINTR) {
                        continue;
                    }
                    break;
                }
                if (pr == 0) {
                    continue;
                }
                for (size_t i = pfds.size(); i > 0; i--) {
                    const size_t idx = i - 1;
                    const short rev = pfds[idx].revents;
                    if (rev == 0) {
                        continue;
                    }
                    int soErr = -1;
                    socklen_t len = sizeof(soErr);
                    if ((rev & POLLNVAL) == 0
                        && getsockopt(pending[idx].fd, SOL_SOCKET, SO_ERROR, &soErr, &len) == 0
                        && soErr == 0) {
                        openHosts.push_back(pending[idx].host);
                    }
                    close(pending[idx].fd);
                    pending.erase(pending.begin() + static_cast<std::ptrdiff_t>(idx));
                    pfds.erase(pfds.begin() + static_cast<std::ptrdiff_t>(idx));
                }
            }

            for (const auto &p: pending) {
                close(p.fd);
            }
        }
        return openHosts;
#endif
    }
}

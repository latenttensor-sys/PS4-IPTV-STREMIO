// Seerr (Overseerr / Jellyseerr) service on the job system (iptv/seerr_api.h):
//   - Configured with ONLY the Seerr server URL/IP (Settings::seerrUrl, e.g. http://192.168.1.224:5055).
//   - Automatically reuses the saved Jellyfin profile's username/password via POST /api/v1/auth/jellyfin
//     (auto-selects when exactly 1 Jellyfin profile exists; honours Settings::seerrJellyfinProfileId when >1).
//   - Keeps connect.sid session cookie in memory only and registers it with platform/redact so no log ever shows it.
//   - Exposes `call(Endpoint, ...)` for ALL 218 Seerr OpenAPI operations (auto-reauth once on HTTP 401), plus typed
//     convenience helpers for Discover, Search, Movie/TV details, Requests, Issues, and Watchlist.
//   - Callbacks run on the main thread (via JobSystem).

#ifndef PS4IPTV_APP_SEERR_SERVICE_H
#define PS4IPTV_APP_SEERR_SERVICE_H

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../iptv/lan_discovery.h"
#include "../iptv/models.h"
#include "../iptv/seerr_api.h"
#include "../network/jobs.h"

class ProfileStore;
class SettingsStore;

class SeerrService {

public:

    struct ApiResponse {
        bool ok = false;
        long httpStatus = 0;
        std::string body;
        std::string error;   // user-facing error message when !ok
    };

    struct ConnectOutcome {
        bool ok = false;
        bool needsJellyfinProfile = false;
        bool needsPassword = false;
        bool multipleJellyfinProfiles = false;
        seerr::ServerStatus status;
        seerr::PublicSettings publicSettings;
        seerr::User user;
        std::string message;
    };

    SeerrService(JobSystem &jobs, SettingsStore &settings, ProfileStore &profiles);

    bool configured() const;
    bool signedIn() const;
    std::string baseUrl() const;
    seerr::PublicSettings publicSettings() const;
    seerr::ServerStatus serverStatus() const;
    seerr::User currentUser() const;
    std::string lastError() const;

    // Resolve poster/backdrop URL via Seerr's LAN cache (/_next/image when cacheImages==false, /imageproxy when true).
    std::string imageUrl(const std::string &tmdbPath, const std::string &tmdbSize = "w500", int nextWidth = 640) const;

    // Pick which Jellyfin profile Seerr will reuse (nullptr if 0 exist or >1 without explicit selection).
    const iptv::Profile *linkedJellyfinProfile(bool *multipleOut = nullptr) const;

    // Invalidate current session (e.g. after URL or Jellyfin credential edit).
    void clearSession();

    // Probe /status + /settings/public, then auto-login via POST /api/v1/auth/jellyfin using the linked profile.
    CancelToken connect(std::function<void(const ConnectOutcome &)> callback);

    // Discover Seerr servers on the LAN: probes preferredUrlOrHost:5055 first, then optionally sweeps its /24 subnet.
    CancelToken discoverLan(const std::string &preferredUrlOrHost, bool scanSubnet,
                            std::function<void(const std::vector<landisc::SeerrServer> &servers)> callback);

    // Execute ANY of the 218 Seerr OpenAPI endpoints (retries auth once on 401 when Jellyfin creds are available).
    CancelToken call(const seerr::Endpoint &endpoint, std::function<void(const ApiResponse &)> callback);

    // Convenience wrappers (typed results)
    CancelToken discoverTrending(int page, const std::string &mediaType, const std::string &timeWindow,
                                 std::function<void(bool ok, const seerr::PagedMedia &data, const std::string &err)> cb);
    CancelToken discoverMovies(const seerr::DiscoverFilter &filter,
                               std::function<void(bool ok, const seerr::PagedMedia &data, const std::string &err)> cb);
    CancelToken discoverTv(const seerr::DiscoverFilter &filter,
                           std::function<void(bool ok, const seerr::PagedMedia &data, const std::string &err)> cb);
    CancelToken search(const std::string &query, int page,
                       std::function<void(bool ok, const seerr::PagedMedia &data, const std::string &err)> cb);
    CancelToken movieDetails(int64_t movieId,
                             std::function<void(bool ok, const seerr::MovieDetails &data, const std::string &err)> cb);
    CancelToken tvDetails(int64_t tvId,
                          std::function<void(bool ok, const seerr::TvDetails &data, const std::string &err)> cb);
    CancelToken listRequests(int take, int skip, const std::string &filter,
                             std::function<void(bool ok, const seerr::RequestPage &data, const std::string &err)> cb);
    CancelToken createRequest(const seerr::CreateRequestBody &req,
                              std::function<void(bool ok, const seerr::MediaRequest &data, const std::string &err)> cb);
    CancelToken updateRequest(int64_t requestId, const seerr::UpdateRequestBody &req,
                              std::function<void(bool ok, const seerr::MediaRequest &data, const std::string &err)> cb);
    CancelToken deleteRequest(int64_t requestId, std::function<void(bool ok, const std::string &err)> cb);
    CancelToken decideRequest(int64_t requestId, bool approve,
                              std::function<void(bool ok, const seerr::MediaRequest &data, const std::string &err)> cb);
    CancelToken createIssue(int issueType, int64_t mediaId, const std::string &message,
                            std::function<void(bool ok, const seerr::Issue &data, const std::string &err)> cb);
    CancelToken genres(bool tv, std::function<void(bool ok, const std::vector<seerr::Genre> &data, const std::string &err)> cb);

private:

    struct SessionState {
        std::string base;
        std::string sessionCookie;   // raw connect.sid value (secret, redacted)
        std::string jfUser;
        std::string jfServer;
        seerr::ServerStatus status;
        seerr::PublicSettings pub;
        seerr::User user;
        bool authenticated = false;
        std::string lastErr;
    };

    std::string resolvedBase(std::string &error) const;
    static void registerCookieSecret(const std::string &cookie);

    JobSystem &jobs;
    SettingsStore &settingsStore;
    ProfileStore &profileStore;
    mutable std::mutex mu;
    std::mutex loginMu;          // serializes concurrent Jellyfin login handshakes
    uint64_t sessionEpoch = 0;   // bumped on clearSession() so stale workers cannot overwrite state
    SessionState state;
};

#endif // PS4IPTV_APP_SEERR_SERVICE_H

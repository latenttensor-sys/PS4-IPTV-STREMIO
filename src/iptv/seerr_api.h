// Seerr (Overseerr / Jellyseerr) REST API v1 client model and endpoint builders (host-testable; no networking here).
//
// Spec source: seerr-team/seerr develop/seerr-api.yml (OpenAPI 3.0.2, 169 paths, 218 operations across 18 tags:
// 115 GET, 75 POST, 11 PUT, 17 DELETE). Every operation is listed in `operations()` and callable via
// `buildOperation(...)`; common media/discover/auth/request/issue/watchlist calls also have typed builders and parsers.
//
// Security: credentials, passwords, API keys, and connect.sid cookies are never logged here. Callers (SeerrService)
// register every secret with platform/redact.

#ifndef PS4IPTV_IPTV_SEERR_API_H
#define PS4IPTV_IPTV_SEERR_API_H

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../core/json.h"

namespace seerr {

    enum class Method {
        Get,
        Post,
        Put,
        Delete
    };

    const char *methodName(Method m);

    struct OperationSpec {
        int id;                     // 1..218 matching OpenAPI inventory order
        Method method;
        const char *pathTemplate;   // relative to /api/v1, e.g. "/request/{requestId}"
        const char *tags;           // comma-separated OpenAPI tags
        bool requiresAuth;          // false only for security: [] public endpoints
        const char *summary;
    };

    // Complete OpenAPI 3.0.2 operation registry (218 entries).
    const OperationSpec *operations();
    size_t operationCount();
    const OperationSpec *findOperation(Method method, const std::string &pathTemplate);

    // One resolved API call relative to the Seerr base URL (path always starts with "/api/v1/").
    struct Endpoint {
        Method method = Method::Get;
        std::string path;           // e.g. "/api/v1/discover/movies?page=1&sortBy=popularity.desc"
        std::string body;           // JSON body for POST/PUT/DELETE ("" when none)
        bool requiresAuth = true;
    };

    // Build an Endpoint from any of the 218 OperationSpec entries, URL-encoding path and query parameters.
    bool buildOperation(const OperationSpec &spec,
                        const std::map<std::string, std::string> &pathParams,
                        const std::vector<std::pair<std::string, std::string>> &queryParams,
                        const std::string &jsonBody,
                        Endpoint &out,
                        std::string &error);

    // Build an arbitrary /api/v1/... call (escapes query values).
    Endpoint rawEndpoint(Method method,
                         const std::string &apiPath,
                         const std::vector<std::pair<std::string, std::string>> &queryParams = {},
                         const std::string &jsonBody = "",
                         bool requiresAuth = true);

    // Normalize user-entered Seerr address ("192.168.1.224:5055", "http://host:5055/login", "http://host:5055/api/v1")
    // to scheme://host[:port][/prefix] without trailing slash. Defaults to http://. Returns "" + error when invalid.
    std::string serverBase(const std::string &input, std::string &error);

    // Build poster/backdrop URL for Seerr UI:
    //   - if tmdbPath is already an http(s) URL, return it unchanged
    //   - if cacheImages == true: "<seerrBase>/imageproxy/tmdb/t/p/<size><tmdbPath>"
    //   - else if seerrBase is non-empty: "<seerrBase>/_next/image?url=<encoded TMDB URL>&w=<nextWidth>&q=75"
    //     (verified on Seerr 3.5.2 LAN: 200 image/jpeg with X-Nextjs-Cache: HIT and long-lived Cache-Control)
    //   - else: "https://image.tmdb.org/t/p/<size><tmdbPath>"
    std::string imageUrl(const std::string &seerrBase,
                         const std::string &tmdbPath,
                         bool cacheImages,
                         const std::string &tmdbSize = "w500",
                         int nextWidth = 640);

    // ------------------------------------------------------------------ enums (matching Seerr API)
    enum class MediaStatus {
        Unknown = 1,
        Pending = 2,
        Processing = 3,
        PartiallyAvailable = 4,
        Available = 5,
        Deleted = 6
    };

    const char *mediaStatusKey(MediaStatus status);
    MediaStatus mediaStatusFromInt(int64_t v);

    enum class RequestStatus {
        PendingApproval = 1,
        Approved = 2,
        Declined = 3
    };

    const char *requestStatusKey(RequestStatus status);

    enum class MediaType {
        Movie,
        Tv,
        Person
    };

    const char *mediaTypeKey(MediaType t);
    bool mediaTypeFromKey(const std::string &key, MediaType &out);

    // ------------------------------------------------------------------ data models
    struct ServerStatus {
        std::string version;
        std::string commitTag;
        bool updateAvailable = false;
        int commitsBehind = 0;
        bool restartRequired = false;
    };

    struct PublicSettings {
        bool initialized = false;
        std::string applicationTitle;
        std::string applicationUrl;
        int mediaServerType = 0;        // 1=Plex, 2=Jellyfin, 3=Emby (Seerr convention)
        bool mediaServerLogin = false;
        bool localLogin = false;
        std::string jellyfinExternalHost;
        bool hideAvailable = false;
        bool hideBlocklisted = false;
        bool hideRequested = false;
        bool cacheImages = false;
        std::string discoverRegion;
        std::string streamingRegion;
        std::string originalLanguage;
        bool movie4kEnabled = false;
        bool series4kEnabled = false;
        bool partialRequestsEnabled = false;
        bool enableSpecialEpisodes = false;
        std::string locale;
    };

    struct User {
        int64_t id = 0;
        std::string email;
        std::string username;
        std::string displayName;
        std::string avatar;
        int64_t userType = 0;
        int64_t permissions = 0;
        int requestCount = 0;
    };

    struct QuickConnectInit {
        std::string code;
        std::string secret;
    };

    struct MediaInfo {
        int64_t id = 0;
        int64_t tmdbId = 0;
        int64_t tvdbId = 0;
        MediaStatus status = MediaStatus::Unknown;
        MediaStatus status4k = MediaStatus::Unknown;
        int requestCount = 0;
    };

    struct MediaItem {
        int64_t id = 0;                 // TMDB id
        MediaType type = MediaType::Movie;
        std::string title;              // title (movie) or name (tv/person)
        std::string originalTitle;
        std::string overview;
        std::string posterPath;
        std::string backdropPath;
        std::string releaseDate;        // releaseDate (movie) or firstAirDate (tv)
        int year = 0;
        double rating = 0.0;            // voteAverage (0..10)
        int voteCount = 0;
        std::vector<int64_t> genreIds;
        MediaInfo mediaInfo;
    };

    struct PagedMedia {
        int page = 1;
        int totalPages = 1;
        int totalResults = 0;
        std::vector<MediaItem> results;
    };

    struct Genre {
        int64_t id = 0;
        std::string name;
    };

    struct SeasonInfo {
        int64_t id = 0;
        int seasonNumber = 0;
        std::string name;
        std::string overview;
        std::string posterPath;
        std::string airDate;
        int episodeCount = 0;
    };

    struct MovieDetails {
        MediaItem item;
        std::string imdbId;
        int runtimeMinutes = 0;
        std::vector<Genre> genres;
        std::string statusText;
        std::string tagline;
    };

    struct TvDetails {
        MediaItem item;
        int numberOfSeasons = 0;
        int numberOfEpisodes = 0;
        std::vector<Genre> genres;
        std::vector<SeasonInfo> seasons;
        std::string statusText;
    };

    struct MediaRequest {
        int64_t id = 0;
        RequestStatus status = RequestStatus::PendingApproval;
        MediaType type = MediaType::Movie;
        MediaInfo media;
        bool is4k = false;
        int64_t requestedById = 0;
        std::string requestedByName;
        std::string createdAt;
        std::string updatedAt;
        std::vector<int> seasons;       // requested season numbers (TV)
    };

    struct RequestPage {
        int page = 1;
        int pages = 1;
        int resultsTotal = 0;
        std::vector<MediaRequest> results;
    };

    struct IssueComment {
        int64_t id = 0;
        std::string message;
        std::string userName;
    };

    struct Issue {
        int64_t id = 0;
        int issueType = 0;              // 1=Video, 2=Audio, 3=Subtitle, 4=Other
        int status = 0;                 // 1=OPEN, 2=RESOLVED
        MediaInfo media;
        std::string createdByName;
        std::vector<IssueComment> comments;
    };

    struct IssuePage {
        int page = 1;
        int pages = 1;
        int resultsTotal = 0;
        std::vector<Issue> results;
    };

    struct WatchlistItem {
        int64_t tmdbId = 0;
        MediaType type = MediaType::Movie;
        std::string ratingKey;
        std::string title;
    };

    struct WatchlistPage {
        int page = 1;
        int totalPages = 1;
        int totalResults = 0;
        std::vector<WatchlistItem> results;
    };

    // Full filter parameters for GET /discover/movies (22 params) and GET /discover/tv (23 params).
    struct DiscoverFilter {
        int page = 1;
        std::string language;
        std::string genre;              // comma-separated TMDB genre IDs
        int64_t studio = 0;             // movies only
        int64_t network = 0;            // TV only
        std::string keywords;
        std::string excludeKeywords;
        std::string sortBy;             // e.g. "popularity.desc", "vote_average.desc", "primary_release_date.desc"
        std::string dateGte;            // primaryReleaseDateGte (movie) / firstAirDateGte (tv)
        std::string dateLte;            // primaryReleaseDateLte (movie) / firstAirDateLte (tv)
        int runtimeGte = 0;
        int runtimeLte = 0;
        double voteAverageGte = 0.0;
        double voteAverageLte = 0.0;
        int voteCountGte = 0;
        int voteCountLte = 0;
        std::string watchRegion;        // e.g. "US"
        std::string watchProviders;     // pipe/comma-separated provider IDs
        std::string tvStatus;           // TV only
        std::string certification;
        std::string certificationGte;
        std::string certificationLte;
        std::string certificationCountry;
        std::string certificationMode;  // "exact" or "range"
    };

    struct CreateRequestBody {
        MediaType mediaType = MediaType::Movie;
        int64_t mediaId = 0;            // TMDB id
        int64_t tvdbId = 0;             // optional
        bool allSeasons = false;        // true => sends "seasons": "all" (POST only)
        std::vector<int> seasons;       // used when !allSeasons and mediaType == Tv
        bool is4k = false;
        int serverId = -1;              // >= 0 to include
        int profileId = -1;             // >= 0 to include
        std::string rootFolder;
        int languageProfileId = -1;
        int64_t userId = 0;
        bool ignoreQuota = false;
    };

    struct UpdateRequestBody {
        MediaType mediaType = MediaType::Movie;
        std::vector<int> seasons;       // PUT schema takes number[] only (never "all")
        bool is4k = false;
        int serverId = -1;
        int profileId = -1;
        std::string rootFolder;
        int languageProfileId = -1;
        int64_t userId = 0;
    };

    // ------------------------------------------------------------------ typed endpoint builders
    Endpoint statusEndpoint(bool checkUpdateAvailable = false);
    Endpoint publicSettingsEndpoint();
    Endpoint backdropsEndpoint();

    Endpoint authMeEndpoint();
    Endpoint authLogoutEndpoint();
    Endpoint authJellyfinEndpoint(const std::string &username, const std::string &password,
                                  const std::string &hostname = "", const std::string &email = "",
                                  int serverType = 0);
    Endpoint authLocalEndpoint(const std::string &email, const std::string &password);
    Endpoint authPlexEndpoint(const std::string &authToken);
    Endpoint quickConnectInitiateEndpoint();
    Endpoint quickConnectCheckEndpoint(const std::string &secret);
    Endpoint quickConnectAuthenticateEndpoint(const std::string &secret);

    Endpoint discoverMoviesEndpoint(const DiscoverFilter &filter = {});
    Endpoint discoverMoviesUpcomingEndpoint(int page = 1, const std::string &language = "");
    Endpoint discoverTvEndpoint(const DiscoverFilter &filter = {});
    Endpoint discoverTvUpcomingEndpoint(int page = 1, const std::string &language = "");
    Endpoint discoverTrendingEndpoint(int page = 1, const std::string &mediaType = "all",
                                      const std::string &timeWindow = "day", const std::string &language = "");
    Endpoint movieGenresSliderEndpoint(const std::string &language = "");
    Endpoint tvGenresSliderEndpoint(const std::string &language = "");
    Endpoint discoverWatchlistEndpoint(int page = 1);
    Endpoint userWatchlistEndpoint(int64_t userId, int page = 1);

    Endpoint searchEndpoint(const std::string &query, int page = 1, const std::string &language = "");
    Endpoint movieDetailsEndpoint(int64_t movieId, const std::string &language = "");
    Endpoint movieRecommendationsEndpoint(int64_t movieId, int page = 1, const std::string &language = "");
    Endpoint movieSimilarEndpoint(int64_t movieId, int page = 1, const std::string &language = "");
    Endpoint tvDetailsEndpoint(int64_t tvId, const std::string &language = "");
    Endpoint tvSeasonEndpoint(int64_t tvId, int seasonNumber, const std::string &language = "");
    Endpoint tvRecommendationsEndpoint(int64_t tvId, int page = 1, const std::string &language = "");
    Endpoint tvSimilarEndpoint(int64_t tvId, int page = 1, const std::string &language = "");

    Endpoint listRequestsEndpoint(int take = 20, int skip = 0, const std::string &filter = "all",
                                  const std::string &sort = "added", const std::string &sortDirection = "desc",
                                  int64_t requestedBy = 0, const std::string &mediaType = "all");
    Endpoint createRequestEndpoint(const CreateRequestBody &req);
    Endpoint updateRequestEndpoint(int64_t requestId, const UpdateRequestBody &req);
    Endpoint deleteRequestEndpoint(int64_t requestId);
    Endpoint retryRequestEndpoint(int64_t requestId);
    Endpoint decideRequestEndpoint(int64_t requestId, bool approve);   // "approve" or "decline"

    Endpoint listIssuesEndpoint(int take = 20, int skip = 0, const std::string &filter = "open",
                                const std::string &sort = "added", int64_t requestedBy = 0);
    Endpoint createIssueEndpoint(int issueType, int64_t mediaId, const std::string &message, int64_t userId = 0);
    Endpoint deleteIssueEndpoint(int64_t issueId);

    Endpoint addWatchlistEndpoint(int64_t tmdbId, MediaType mediaType, const std::string &title = "");
    Endpoint deleteWatchlistEndpoint(int64_t tmdbId, MediaType mediaType);

    // ------------------------------------------------------------------ JSON parsers
    bool parseStatus(const std::string &body, ServerStatus &out);
    bool parsePublicSettings(const std::string &body, PublicSettings &out);
    bool parseUser(const std::string &body, User &out);
    bool parseQuickConnectInit(const std::string &body, QuickConnectInit &out);
    bool parseQuickConnectCheck(const std::string &body, bool &authenticated);

    bool parsePagedMedia(const std::string &body, PagedMedia &out, MediaType fallbackType = MediaType::Movie);
    bool parseGenres(const std::string &body, std::vector<Genre> &out);
    bool parseMovieDetails(const std::string &body, MovieDetails &out);
    bool parseTvDetails(const std::string &body, TvDetails &out);
    bool parseRequestPage(const std::string &body, RequestPage &out);
    bool parseRequest(const std::string &body, MediaRequest &out);
    bool parseIssuePage(const std::string &body, IssuePage &out);
    bool parseIssue(const std::string &body, Issue &out);
    bool parseWatchlistPage(const std::string &body, WatchlistPage &out);

    // Helper: extract "connect.sid" value from Set-Cookie header lines ("" if absent).
    std::string extractSessionCookie(const std::vector<std::string> &setCookies);
}

#endif // PS4IPTV_IPTV_SEERR_API_H

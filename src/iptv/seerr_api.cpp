#include "seerr_api.h"

#include <cstdlib>
#include <sstream>

#include "../core/url.h"

namespace seerr {

    namespace {
        const OperationSpec kOperations[] = {
#include "seerr_operations.inc"
        };

        void appendQuery(std::string &path, const std::vector<std::pair<std::string, std::string>> &queryParams) {
            bool first = path.find('?') == std::string::npos;
            for (const auto &kv: queryParams) {
                if (kv.first.empty() || kv.second.empty()) {
                    continue;
                }
                path += first ? '?' : '&';
                first = false;
                path += url::encode(kv.first) + "=" + url::encode(kv.second);
            }
        }

        int yearOf(const std::string &date) {
            if (date.size() < 4) {
                return 0;
            }
            for (int i = 0; i < 4; i++) {
                if (date[i] < '0' || date[i] > '9') {
                    return 0;
                }
            }
            return atoi(date.substr(0, 4).c_str());
        }

        std::string doubleStr(double v) {
            std::ostringstream oss;
            oss << v;
            return oss.str();
        }

        MediaInfo parseMediaInfo(const json::Value &v) {
            MediaInfo m;
            if (!v.isObject()) {
                return m;
            }
            m.id = v["id"].asInt(0);
            m.tmdbId = v["tmdbId"].asInt(0);
            m.tvdbId = v["tvdbId"].asInt(0);
            m.status = mediaStatusFromInt(v["status"].asInt(1));
            m.status4k = mediaStatusFromInt(v["status4k"].asInt(1));
            if (v["requests"].isArray()) {
                m.requestCount = (int) v["requests"].size();
            }
            return m;
        }

        MediaItem parseMediaItem(const json::Value &v, MediaType fallbackType) {
            MediaItem item;
            item.id = v["id"].asInt(0);
            MediaType mt = fallbackType;
            if (!mediaTypeFromKey(v["mediaType"].asString(), mt)) {
                mt = !v["name"].asString().empty() && v["title"].asString().empty() ? MediaType::Tv : fallbackType;
            }
            item.type = mt;
            item.title = !v["title"].asString().empty() ? v["title"].asString() : v["name"].asString();
            item.originalTitle = !v["originalTitle"].asString().empty() ? v["originalTitle"].asString()
                                                                        : v["originalName"].asString();
            item.overview = v["overview"].asString();
            item.posterPath = !v["posterPath"].asString().empty() ? v["posterPath"].asString() : v["profilePath"].asString();
            item.backdropPath = v["backdropPath"].asString();
            item.releaseDate = !v["releaseDate"].asString().empty() ? v["releaseDate"].asString()
                                                                    : v["firstAirDate"].asString();
            item.year = yearOf(item.releaseDate);
            item.rating = v["voteAverage"].asDouble(0.0);
            item.voteCount = (int) v["voteCount"].asInt(0);
            if (v["genreIds"].isArray()) {
                for (size_t i = 0; i < v["genreIds"].size(); i++) {
                    item.genreIds.push_back(v["genreIds"].at(i).asInt(0));
                }
            }
            item.mediaInfo = parseMediaInfo(v["mediaInfo"]);
            return item;
        }

        std::vector<Genre> parseGenreArray(const json::Value &arr) {
            std::vector<Genre> out;
            if (!arr.isArray()) {
                return out;
            }
            for (size_t i = 0; i < arr.size(); i++) {
                const json::Value &g = arr.at(i);
                if (!g.isObject()) {
                    continue;
                }
                Genre item;
                item.id = g["id"].asInt(0);
                item.name = g["name"].asString();
                if (item.id > 0 && !item.name.empty()) {
                    out.push_back(std::move(item));
                }
            }
            return out;
        }

        MediaRequest parseRequestObj(const json::Value &v) {
            MediaRequest r;
            r.id = v["id"].asInt(0);
            int64_t st = v["status"].asInt(1);
            r.status = st == 2 ? RequestStatus::Approved : st == 3 ? RequestStatus::Declined
                                                                    : RequestStatus::PendingApproval;
            MediaType mt = MediaType::Movie;
            mediaTypeFromKey(v["type"].asString(), mt);
            r.type = mt;
            r.media = parseMediaInfo(v["media"]);
            r.is4k = v["is4k"].asBool(false);
            if (v["requestedBy"].isObject()) {
                r.requestedById = v["requestedBy"]["id"].asInt(0);
                r.requestedByName = !v["requestedBy"]["displayName"].asString().empty()
                                    ? v["requestedBy"]["displayName"].asString()
                                    : v["requestedBy"]["username"].asString();
            }
            r.createdAt = v["createdAt"].asString();
            r.updatedAt = v["updatedAt"].asString();
            if (v["seasons"].isArray()) {
                for (size_t i = 0; i < v["seasons"].size(); i++) {
                    const json::Value &s = v["seasons"].at(i);
                    if (s.isObject()) {
                        r.seasons.push_back((int) s["seasonNumber"].asInt(0));
                    } else if (s.isNumber()) {
                        r.seasons.push_back((int) s.asInt(0));
                    }
                }
            }
            return r;
        }

        Issue parseIssueObj(const json::Value &v) {
            Issue iss;
            iss.id = v["id"].asInt(0);
            iss.issueType = (int) v["issueType"].asInt(0);
            iss.status = (int) v["status"].asInt(0);
            iss.media = parseMediaInfo(v["media"]);
            if (v["createdBy"].isObject()) {
                iss.createdByName = !v["createdBy"]["displayName"].asString().empty()
                                    ? v["createdBy"]["displayName"].asString()
                                    : v["createdBy"]["username"].asString();
            }
            if (v["comments"].isArray()) {
                for (size_t i = 0; i < v["comments"].size(); i++) {
                    const json::Value &c = v["comments"].at(i);
                    if (!c.isObject()) {
                        continue;
                    }
                    IssueComment ic;
                    ic.id = c["id"].asInt(0);
                    ic.message = c["message"].asString();
                    if (c["user"].isObject()) {
                        ic.userName = !c["user"]["displayName"].asString().empty()
                                      ? c["user"]["displayName"].asString()
                                      : c["user"]["username"].asString();
                    }
                    iss.comments.push_back(std::move(ic));
                }
            }
            return iss;
        }

        void appendCommonDiscoverParams(std::vector<std::pair<std::string, std::string>> &q, const DiscoverFilter &f,
                                        bool tv) {
            q.push_back({"page", std::to_string(f.page > 0 ? f.page : 1)});
            if (!f.language.empty()) q.push_back({"language", f.language});
            if (!f.genre.empty()) q.push_back({"genre", f.genre});
            if (!tv && f.studio > 0) q.push_back({"studio", std::to_string(f.studio)});
            if (tv && f.network > 0) q.push_back({"network", std::to_string(f.network)});
            if (!f.keywords.empty()) q.push_back({"keywords", f.keywords});
            if (!f.excludeKeywords.empty()) q.push_back({"excludeKeywords", f.excludeKeywords});
            if (!f.sortBy.empty()) q.push_back({"sortBy", f.sortBy});
            if (!f.dateGte.empty()) q.push_back({tv ? "firstAirDateGte" : "primaryReleaseDateGte", f.dateGte});
            if (!f.dateLte.empty()) q.push_back({tv ? "firstAirDateLte" : "primaryReleaseDateLte", f.dateLte});
            if (f.runtimeGte > 0) q.push_back({"withRuntimeGte", std::to_string(f.runtimeGte)});
            if (f.runtimeLte > 0) q.push_back({"withRuntimeLte", std::to_string(f.runtimeLte)});
            if (f.voteAverageGte > 0.0) q.push_back({"voteAverageGte", doubleStr(f.voteAverageGte)});
            if (f.voteAverageLte > 0.0) q.push_back({"voteAverageLte", doubleStr(f.voteAverageLte)});
            if (f.voteCountGte > 0) q.push_back({"voteCountGte", std::to_string(f.voteCountGte)});
            if (f.voteCountLte > 0) q.push_back({"voteCountLte", std::to_string(f.voteCountLte)});
            if (!f.watchRegion.empty()) q.push_back({"watchRegion", f.watchRegion});
            if (!f.watchProviders.empty()) q.push_back({"watchProviders", f.watchProviders});
            if (tv && !f.tvStatus.empty()) q.push_back({"status", f.tvStatus});
            if (!f.certification.empty()) q.push_back({"certification", f.certification});
            if (!f.certificationGte.empty()) q.push_back({"certificationGte", f.certificationGte});
            if (!f.certificationLte.empty()) q.push_back({"certificationLte", f.certificationLte});
            if (!f.certificationCountry.empty()) q.push_back({"certificationCountry", f.certificationCountry});
            if (!f.certificationMode.empty()) q.push_back({"certificationMode", f.certificationMode});
        }
    }

    const char *methodName(Method m) {
        switch (m) {
            case Method::Post:
                return "POST";
            case Method::Put:
                return "PUT";
            case Method::Delete:
                return "DELETE";
            default:
                return "GET";
        }
    }

    const OperationSpec *operations() {
        return kOperations;
    }

    size_t operationCount() {
        return sizeof(kOperations) / sizeof(kOperations[0]);
    }

    const OperationSpec *findOperation(Method method, const std::string &pathTemplate) {
        const size_t n = operationCount();
        for (size_t i = 0; i < n; i++) {
            if (kOperations[i].method == method && pathTemplate == kOperations[i].pathTemplate) {
                return &kOperations[i];
            }
        }
        return nullptr;
    }

    bool buildOperation(const OperationSpec &spec,
                        const std::map<std::string, std::string> &pathParams,
                        const std::vector<std::pair<std::string, std::string>> &queryParams,
                        const std::string &jsonBody,
                        Endpoint &out,
                        std::string &error) {
        std::string tpl = spec.pathTemplate;
        std::string resolved;
        size_t pos = 0;
        while (pos < tpl.size()) {
            size_t open = tpl.find('{', pos);
            if (open == std::string::npos) {
                resolved += tpl.substr(pos);
                break;
            }
            resolved += tpl.substr(pos, open - pos);
            size_t close = tpl.find('}', open + 1);
            if (close == std::string::npos) {
                error = "malformed path template";
                return false;
            }
            std::string key = tpl.substr(open + 1, close - open - 1);
            auto it = pathParams.find(key);
            if (it == pathParams.end() || it->second.empty()) {
                error = "missing path parameter: " + key;
                return false;
            }
            resolved += url::encode(it->second);
            pos = close + 1;
        }
        out = rawEndpoint(spec.method, resolved, queryParams, jsonBody, spec.requiresAuth);
        return true;
    }

    Endpoint rawEndpoint(Method method,
                         const std::string &apiPath,
                         const std::vector<std::pair<std::string, std::string>> &queryParams,
                         const std::string &jsonBody,
                         bool requiresAuth) {
        Endpoint e;
        e.method = method;
        e.path = "/api/v1";
        if (apiPath.empty() || apiPath[0] != '/') {
            e.path += '/';
        }
        e.path += apiPath;
        appendQuery(e.path, queryParams);
        e.body = jsonBody;
        e.requiresAuth = requiresAuth;
        return e;
    }

    std::string serverBase(const std::string &input, std::string &error) {
        url::Server s = url::normalizeServer(input);
        if (!s.ok) {
            error = s.error;
            return "";
        }
        std::string base = s.base;
        // strip common pasted UI / API suffixes
        const char *const suffixes[] = {"/api/v1", "/api-docs", "/login", "/discover"};
        for (const char *suf: suffixes) {
            std::string sfx(suf);
            if (base.size() >= sfx.size() && base.compare(base.size() - sfx.size(), sfx.size(), sfx) == 0) {
                base.resize(base.size() - sfx.size());
                break;
            }
        }
        while (!base.empty() && base.back() == '/') {
            base.pop_back();
        }
        if (base.empty()) {
            error = "invalid server address";
            return "";
        }
        return base;
    }

    std::string imageUrl(const std::string &seerrBase,
                         const std::string &tmdbPath,
                         bool cacheImages,
                         const std::string &tmdbSize,
                         int nextWidth) {
        if (tmdbPath.empty()) {
            return "";
        }
        if (tmdbPath.compare(0, 7, "http://") == 0 || tmdbPath.compare(0, 8, "https://") == 0) {
            return tmdbPath;
        }
        const std::string rel = tmdbPath[0] == '/' ? tmdbPath : "/" + tmdbPath;
        const std::string size = tmdbSize.empty() ? "w500" : tmdbSize;
        const std::string direct = "https://image.tmdb.org/t/p/" + size + rel;
        if (seerrBase.empty()) {
            return direct;
        }
        std::string base = seerrBase;
        while (!base.empty() && base.back() == '/') {
            base.pop_back();
        }
        if (cacheImages) {
            return base + "/imageproxy/tmdb/t/p/" + size + rel;
        }
        return base + "/_next/image?url=" + url::encode(direct) + "&w=" + std::to_string(nextWidth > 0 ? nextWidth : 640)
               + "&q=75";
    }

    const char *mediaStatusKey(MediaStatus status) {
        switch (status) {
            case MediaStatus::Pending:
                return "pending";
            case MediaStatus::Processing:
                return "processing";
            case MediaStatus::PartiallyAvailable:
                return "partial";
            case MediaStatus::Available:
                return "available";
            case MediaStatus::Deleted:
                return "deleted";
            default:
                return "unknown";
        }
    }

    MediaStatus mediaStatusFromInt(int64_t v) {
        switch (v) {
            case 2:
                return MediaStatus::Pending;
            case 3:
                return MediaStatus::Processing;
            case 4:
                return MediaStatus::PartiallyAvailable;
            case 5:
                return MediaStatus::Available;
            case 6:
                return MediaStatus::Deleted;
            default:
                return MediaStatus::Unknown;
        }
    }

    const char *requestStatusKey(RequestStatus status) {
        switch (status) {
            case RequestStatus::Approved:
                return "approved";
            case RequestStatus::Declined:
                return "declined";
            default:
                return "pending";
        }
    }

    const char *mediaTypeKey(MediaType t) {
        switch (t) {
            case MediaType::Tv:
                return "tv";
            case MediaType::Person:
                return "person";
            default:
                return "movie";
        }
    }

    bool mediaTypeFromKey(const std::string &key, MediaType &out) {
        if (key == "movie") {
            out = MediaType::Movie;
            return true;
        }
        if (key == "tv") {
            out = MediaType::Tv;
            return true;
        }
        if (key == "person") {
            out = MediaType::Person;
            return true;
        }
        return false;
    }

    // ------------------------------------------------------------------ typed endpoint builders
    Endpoint statusEndpoint(bool checkUpdateAvailable) {
        std::vector<std::pair<std::string, std::string>> q;
        if (checkUpdateAvailable) {
            q.push_back({"checkUpdateAvailable", "true"});
        }
        return rawEndpoint(Method::Get, "/status", q, "", false);
    }

    Endpoint publicSettingsEndpoint() {
        return rawEndpoint(Method::Get, "/settings/public", {}, "", false);
    }

    Endpoint backdropsEndpoint() {
        return rawEndpoint(Method::Get, "/backdrops", {}, "", false);
    }

    Endpoint authMeEndpoint() {
        return rawEndpoint(Method::Get, "/auth/me", {}, "", true);
    }

    Endpoint authLogoutEndpoint() {
        return rawEndpoint(Method::Post, "/auth/logout", {}, "{}", true);
    }

    Endpoint authJellyfinEndpoint(const std::string &username, const std::string &password,
                                  const std::string &hostname, const std::string &email, int serverType) {
        json::Value o = json::Value::makeObject();
        o.set("username", json::Value::makeString(username));
        o.set("password", json::Value::makeString(password));
        if (!hostname.empty()) o.set("hostname", json::Value::makeString(hostname));
        if (!email.empty()) o.set("email", json::Value::makeString(email));
        if (serverType > 0) o.set("serverType", json::Value::makeInt(serverType));
        return rawEndpoint(Method::Post, "/auth/jellyfin", {}, json::write(o, false), false);
    }

    Endpoint authLocalEndpoint(const std::string &email, const std::string &password) {
        json::Value o = json::Value::makeObject();
        o.set("email", json::Value::makeString(email));
        o.set("password", json::Value::makeString(password));
        return rawEndpoint(Method::Post, "/auth/local", {}, json::write(o, false), false);
    }

    Endpoint authPlexEndpoint(const std::string &authToken) {
        json::Value o = json::Value::makeObject();
        o.set("authToken", json::Value::makeString(authToken));
        return rawEndpoint(Method::Post, "/auth/plex", {}, json::write(o, false), false);
    }

    Endpoint quickConnectInitiateEndpoint() {
        return rawEndpoint(Method::Post, "/auth/jellyfin/quickconnect/initiate", {}, "{}", false);
    }

    Endpoint quickConnectCheckEndpoint(const std::string &secret) {
        return rawEndpoint(Method::Get, "/auth/jellyfin/quickconnect/check", {{"secret", secret}}, "", false);
    }

    Endpoint quickConnectAuthenticateEndpoint(const std::string &secret) {
        json::Value o = json::Value::makeObject();
        o.set("secret", json::Value::makeString(secret));
        return rawEndpoint(Method::Post, "/auth/jellyfin/quickconnect/authenticate", {}, json::write(o, false), false);
    }

    Endpoint discoverMoviesEndpoint(const DiscoverFilter &filter) {
        std::vector<std::pair<std::string, std::string>> q;
        appendCommonDiscoverParams(q, filter, false);
        return rawEndpoint(Method::Get, "/discover/movies", q);
    }

    Endpoint discoverMoviesUpcomingEndpoint(int page, const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q = {{"page", std::to_string(page > 0 ? page : 1)}};
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/discover/movies/upcoming", q);
    }

    Endpoint discoverTvEndpoint(const DiscoverFilter &filter) {
        std::vector<std::pair<std::string, std::string>> q;
        appendCommonDiscoverParams(q, filter, true);
        return rawEndpoint(Method::Get, "/discover/tv", q);
    }

    Endpoint discoverTvUpcomingEndpoint(int page, const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q = {{"page", std::to_string(page > 0 ? page : 1)}};
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/discover/tv/upcoming", q);
    }

    Endpoint discoverTrendingEndpoint(int page, const std::string &mediaType, const std::string &timeWindow,
                                      const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q = {
                {"page", std::to_string(page > 0 ? page : 1)},
                {"mediaType", mediaType.empty() ? "all" : mediaType},
                {"timeWindow", timeWindow.empty() ? "day" : timeWindow}
        };
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/discover/trending", q);
    }

    Endpoint movieGenresSliderEndpoint(const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q;
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/discover/genreslider/movie", q);
    }

    Endpoint tvGenresSliderEndpoint(const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q;
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/discover/genreslider/tv", q);
    }

    Endpoint discoverWatchlistEndpoint(int page) {
        return rawEndpoint(Method::Get, "/discover/watchlist", {{"page", std::to_string(page > 0 ? page : 1)}});
    }

    Endpoint userWatchlistEndpoint(int64_t userId, int page) {
        return rawEndpoint(Method::Get, "/user/" + std::to_string(userId) + "/watchlist",
                           {{"page", std::to_string(page > 0 ? page : 1)}});
    }

    Endpoint searchEndpoint(const std::string &query, int page, const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q = {
                {"query", query},
                {"page", std::to_string(page > 0 ? page : 1)}
        };
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/search", q);
    }

    Endpoint movieDetailsEndpoint(int64_t movieId, const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q;
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/movie/" + std::to_string(movieId), q);
    }

    Endpoint movieRecommendationsEndpoint(int64_t movieId, int page, const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q = {{"page", std::to_string(page > 0 ? page : 1)}};
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/movie/" + std::to_string(movieId) + "/recommendations", q);
    }

    Endpoint movieSimilarEndpoint(int64_t movieId, int page, const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q = {{"page", std::to_string(page > 0 ? page : 1)}};
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/movie/" + std::to_string(movieId) + "/similar", q);
    }

    Endpoint tvDetailsEndpoint(int64_t tvId, const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q;
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/tv/" + std::to_string(tvId), q);
    }

    Endpoint tvSeasonEndpoint(int64_t tvId, int seasonNumber, const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q;
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/tv/" + std::to_string(tvId) + "/season/" + std::to_string(seasonNumber), q);
    }

    Endpoint tvRecommendationsEndpoint(int64_t tvId, int page, const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q = {{"page", std::to_string(page > 0 ? page : 1)}};
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/tv/" + std::to_string(tvId) + "/recommendations", q);
    }

    Endpoint tvSimilarEndpoint(int64_t tvId, int page, const std::string &language) {
        std::vector<std::pair<std::string, std::string>> q = {{"page", std::to_string(page > 0 ? page : 1)}};
        if (!language.empty()) q.push_back({"language", language});
        return rawEndpoint(Method::Get, "/tv/" + std::to_string(tvId) + "/similar", q);
    }

    Endpoint listRequestsEndpoint(int take, int skip, const std::string &filter, const std::string &sort,
                                  const std::string &sortDirection, int64_t requestedBy,
                                  const std::string &mediaType) {
        std::vector<std::pair<std::string, std::string>> q = {
                {"take", std::to_string(take > 0 ? take : 20)},
                {"skip", std::to_string(skip >= 0 ? skip : 0)},
                {"filter", filter.empty() ? "all" : filter},
                {"sort", sort.empty() ? "added" : sort},
                {"sortDirection", sortDirection.empty() ? "desc" : sortDirection},
                {"mediaType", mediaType.empty() ? "all" : mediaType}
        };
        if (requestedBy > 0) q.push_back({"requestedBy", std::to_string(requestedBy)});
        return rawEndpoint(Method::Get, "/request", q);
    }

    Endpoint createRequestEndpoint(const CreateRequestBody &req) {
        json::Value o = json::Value::makeObject();
        o.set("mediaType", json::Value::makeString(mediaTypeKey(req.mediaType)));
        o.set("mediaId", json::Value::makeInt(req.mediaId));
        if (req.tvdbId > 0) o.set("tvdbId", json::Value::makeInt(req.tvdbId));
        if (req.mediaType == MediaType::Tv) {
            if (req.allSeasons) {
                o.set("seasons", json::Value::makeString("all"));
            } else {
                json::Value arr = json::Value::makeArray();
                for (int s: req.seasons) {
                    if (s >= 0) {
                        arr.push(json::Value::makeInt(s));
                    }
                }
                o.set("seasons", std::move(arr));
            }
        }
        if (req.is4k) o.set("is4k", json::Value::makeBool(true));
        if (req.serverId >= 0) o.set("serverId", json::Value::makeInt(req.serverId));
        if (req.profileId >= 0) o.set("profileId", json::Value::makeInt(req.profileId));
        if (!req.rootFolder.empty()) o.set("rootFolder", json::Value::makeString(req.rootFolder));
        if (req.languageProfileId >= 0) o.set("languageProfileId", json::Value::makeInt(req.languageProfileId));
        if (req.userId > 0) o.set("userId", json::Value::makeInt(req.userId));
        if (req.ignoreQuota) o.set("ignoreQuota", json::Value::makeBool(true));
        return rawEndpoint(Method::Post, "/request", {}, json::write(o, false));
    }

    Endpoint updateRequestEndpoint(int64_t requestId, const UpdateRequestBody &req) {
        json::Value o = json::Value::makeObject();
        o.set("mediaType", json::Value::makeString(mediaTypeKey(req.mediaType)));
        if (req.mediaType == MediaType::Tv) {
            json::Value arr = json::Value::makeArray();
            for (int s: req.seasons) {
                if (s >= 0) {
                    arr.push(json::Value::makeInt(s));
                }
            }
            o.set("seasons", std::move(arr));
        }
        if (req.is4k) o.set("is4k", json::Value::makeBool(true));
        if (req.serverId >= 0) o.set("serverId", json::Value::makeInt(req.serverId));
        if (req.profileId >= 0) o.set("profileId", json::Value::makeInt(req.profileId));
        if (!req.rootFolder.empty()) o.set("rootFolder", json::Value::makeString(req.rootFolder));
        if (req.languageProfileId >= 0) o.set("languageProfileId", json::Value::makeInt(req.languageProfileId));
        if (req.userId > 0) o.set("userId", json::Value::makeInt(req.userId));
        return rawEndpoint(Method::Put, "/request/" + std::to_string(requestId), {}, json::write(o, false));
    }

    Endpoint deleteRequestEndpoint(int64_t requestId) {
        return rawEndpoint(Method::Delete, "/request/" + std::to_string(requestId));
    }

    Endpoint retryRequestEndpoint(int64_t requestId) {
        return rawEndpoint(Method::Post, "/request/" + std::to_string(requestId) + "/retry", {}, "{}");
    }

    Endpoint decideRequestEndpoint(int64_t requestId, bool approve) {
        return rawEndpoint(Method::Post, "/request/" + std::to_string(requestId) + (approve ? "/approve" : "/decline"),
                           {}, "{}");
    }

    Endpoint listIssuesEndpoint(int take, int skip, const std::string &filter, const std::string &sort,
                                int64_t requestedBy) {
        std::vector<std::pair<std::string, std::string>> q = {
                {"take", std::to_string(take > 0 ? take : 20)},
                {"skip", std::to_string(skip >= 0 ? skip : 0)},
                {"filter", filter.empty() ? "open" : filter},
                {"sort", sort.empty() ? "added" : sort}
        };
        if (requestedBy > 0) q.push_back({"requestedBy", std::to_string(requestedBy)});
        return rawEndpoint(Method::Get, "/issue", q);
    }

    Endpoint createIssueEndpoint(int issueType, int64_t mediaId, const std::string &message, int64_t userId) {
        json::Value o = json::Value::makeObject();
        o.set("issueType", json::Value::makeInt(issueType));
        o.set("mediaId", json::Value::makeInt(mediaId));
        o.set("message", json::Value::makeString(message));
        if (userId > 0) o.set("userId", json::Value::makeInt(userId));
        return rawEndpoint(Method::Post, "/issue", {}, json::write(o, false));
    }

    Endpoint deleteIssueEndpoint(int64_t issueId) {
        return rawEndpoint(Method::Delete, "/issue/" + std::to_string(issueId));
    }

    Endpoint addWatchlistEndpoint(int64_t tmdbId, MediaType mediaType, const std::string &title) {
        json::Value o = json::Value::makeObject();
        o.set("tmdbId", json::Value::makeInt(tmdbId));
        o.set("mediaType", json::Value::makeString(mediaTypeKey(mediaType)));
        if (!title.empty()) o.set("title", json::Value::makeString(title));
        return rawEndpoint(Method::Post, "/watchlist", {}, json::write(o, false));
    }

    Endpoint deleteWatchlistEndpoint(int64_t tmdbId, MediaType mediaType) {
        return rawEndpoint(Method::Delete, "/watchlist/" + std::to_string(tmdbId),
                           {{"mediaType", mediaTypeKey(mediaType)}});
    }

    // ------------------------------------------------------------------ JSON parsers
    bool parseStatus(const std::string &body, ServerStatus &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || root["version"].asString().empty()) {
            return false;
        }
        out = ServerStatus();
        out.version = root["version"].asString();
        out.commitTag = root["commitTag"].asString();
        out.updateAvailable = root["updateAvailable"].asBool(false);
        out.commitsBehind = (int) root["commitsBehind"].asInt(0);
        out.restartRequired = root["restartRequired"].asBool(false);
        return true;
    }

    bool parsePublicSettings(const std::string &body, PublicSettings &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || !root["initialized"].isBool()) {
            return false;
        }
        out = PublicSettings();
        out.initialized = root["initialized"].asBool(false);
        out.applicationTitle = root["applicationTitle"].asString();
        out.applicationUrl = root["applicationUrl"].asString();
        out.mediaServerType = (int) root["mediaServerType"].asInt(0);
        out.mediaServerLogin = root["mediaServerLogin"].asBool(false);
        out.localLogin = root["localLogin"].asBool(false);
        out.jellyfinExternalHost = root["jellyfinExternalHost"].asString();
        out.hideAvailable = root["hideAvailable"].asBool(false);
        out.hideBlocklisted = root["hideBlocklisted"].asBool(false);
        out.hideRequested = root["hideRequested"].asBool(false);
        out.cacheImages = root["cacheImages"].asBool(false);
        out.discoverRegion = root["discoverRegion"].asString();
        out.streamingRegion = root["streamingRegion"].asString();
        out.originalLanguage = root["originalLanguage"].asString();
        out.movie4kEnabled = root["movie4kEnabled"].asBool(false);
        out.series4kEnabled = root["series4kEnabled"].asBool(false);
        out.partialRequestsEnabled = root["partialRequestsEnabled"].asBool(false);
        out.enableSpecialEpisodes = root["enableSpecialEpisodes"].asBool(false);
        out.locale = root["locale"].asString();
        return true;
    }

    bool parseUser(const std::string &body, User &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || root["id"].asInt(0) <= 0) {
            return false;
        }
        out = User();
        out.id = root["id"].asInt(0);
        out.email = root["email"].asString();
        out.username = root["username"].asString();
        out.displayName = !root["displayName"].asString().empty() ? root["displayName"].asString() : out.username;
        out.avatar = root["avatar"].asString();
        out.userType = root["userType"].asInt(0);
        out.permissions = root["permissions"].asInt(0);
        out.requestCount = (int) root["requestCount"].asInt(0);
        return true;
    }

    bool parseQuickConnectInit(const std::string &body, QuickConnectInit &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject()) {
            return false;
        }
        out.code = root["code"].asString();
        out.secret = root["secret"].asString();
        return !out.code.empty() && !out.secret.empty();
    }

    bool parseQuickConnectCheck(const std::string &body, bool &authenticated) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || !root["authenticated"].isBool()) {
            return false;
        }
        authenticated = root["authenticated"].asBool(false);
        return true;
    }

    bool parsePagedMedia(const std::string &body, PagedMedia &out, MediaType fallbackType) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || !root["results"].isArray()) {
            return false;
        }
        out = PagedMedia();
        out.page = (int) root["page"].asInt(1);
        out.totalPages = (int) root["totalPages"].asInt(1);
        out.totalResults = (int) root["totalResults"].asInt(0);
        const json::Value &arr = root["results"];
        for (size_t i = 0; i < arr.size(); i++) {
            if (arr.at(i).isObject()) {
                out.results.push_back(parseMediaItem(arr.at(i), fallbackType));
            }
        }
        return true;
    }

    bool parseGenres(const std::string &body, std::vector<Genre> &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isArray()) {
            return false;
        }
        out = parseGenreArray(root);
        return true;
    }

    bool parseMovieDetails(const std::string &body, MovieDetails &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || root["id"].asInt(0) <= 0) {
            return false;
        }
        out = MovieDetails();
        out.item = parseMediaItem(root, MediaType::Movie);
        out.imdbId = root["imdbId"].asString();
        out.runtimeMinutes = (int) root["runtime"].asInt(0);
        out.genres = parseGenreArray(root["genres"]);
        out.statusText = root["status"].asString();
        out.tagline = root["tagline"].asString();
        return true;
    }

    bool parseTvDetails(const std::string &body, TvDetails &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || root["id"].asInt(0) <= 0) {
            return false;
        }
        out = TvDetails();
        out.item = parseMediaItem(root, MediaType::Tv);
        out.numberOfSeasons = (int) root["numberOfSeasons"].asInt(root["numberOfSeason"].asInt(0));
        out.numberOfEpisodes = (int) root["numberOfEpisodes"].asInt(0);
        out.genres = parseGenreArray(root["genres"]);
        out.statusText = root["status"].asString();
        if (root["seasons"].isArray()) {
            for (size_t i = 0; i < root["seasons"].size(); i++) {
                const json::Value &s = root["seasons"].at(i);
                if (!s.isObject()) {
                    continue;
                }
                SeasonInfo si;
                si.id = s["id"].asInt(0);
                si.seasonNumber = (int) s["seasonNumber"].asInt(0);
                si.name = s["name"].asString();
                si.overview = s["overview"].asString();
                si.posterPath = s["posterPath"].asString();
                si.airDate = s["airDate"].asString();
                si.episodeCount = (int) s["episodeCount"].asInt(0);
                out.seasons.push_back(std::move(si));
            }
        }
        return true;
    }

    bool parseRequestPage(const std::string &body, RequestPage &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || !root["results"].isArray()) {
            return false;
        }
        out = RequestPage();
        if (root["pageInfo"].isObject()) {
            out.page = (int) root["pageInfo"]["page"].asInt(1);
            out.pages = (int) root["pageInfo"]["pages"].asInt(1);
            out.resultsTotal = (int) root["pageInfo"]["results"].asInt(0);
        }
        for (size_t i = 0; i < root["results"].size(); i++) {
            if (root["results"].at(i).isObject()) {
                out.results.push_back(parseRequestObj(root["results"].at(i)));
            }
        }
        return true;
    }

    bool parseRequest(const std::string &body, MediaRequest &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || root["id"].asInt(0) <= 0) {
            return false;
        }
        out = parseRequestObj(root);
        return true;
    }

    bool parseIssuePage(const std::string &body, IssuePage &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || !root["results"].isArray()) {
            return false;
        }
        out = IssuePage();
        if (root["pageInfo"].isObject()) {
            out.page = (int) root["pageInfo"]["page"].asInt(1);
            out.pages = (int) root["pageInfo"]["pages"].asInt(1);
            out.resultsTotal = (int) root["pageInfo"]["results"].asInt(0);
        }
        for (size_t i = 0; i < root["results"].size(); i++) {
            if (root["results"].at(i).isObject()) {
                out.results.push_back(parseIssueObj(root["results"].at(i)));
            }
        }
        return true;
    }

    bool parseIssue(const std::string &body, Issue &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || root["id"].asInt(0) <= 0) {
            return false;
        }
        out = parseIssueObj(root);
        return true;
    }

    bool parseWatchlistPage(const std::string &body, WatchlistPage &out) {
        json::Value root;
        if (!json::parse(body, root) || !root.isObject() || !root["results"].isArray()) {
            return false;
        }
        out = WatchlistPage();
        out.page = (int) root["page"].asInt(1);
        out.totalPages = (int) root["totalPages"].asInt(1);
        out.totalResults = (int) root["totalResults"].asInt(0);
        for (size_t i = 0; i < root["results"].size(); i++) {
            const json::Value &w = root["results"].at(i);
            if (!w.isObject()) {
                continue;
            }
            WatchlistItem wi;
            wi.tmdbId = w["tmdbId"].asInt(0);
            MediaType mt = MediaType::Movie;
            mediaTypeFromKey(w["type"].asString(), mt);
            wi.type = mt;
            wi.ratingKey = w["ratingKey"].asString();
            wi.title = w["title"].asString();
            out.results.push_back(std::move(wi));
        }
        return true;
    }

    std::string extractSessionCookie(const std::vector<std::string> &setCookies) {
        const std::string prefix = "connect.sid=";
        std::string found;
        for (const std::string &line: setCookies) {
            if (line.compare(0, prefix.size(), prefix) == 0) {
                size_t semi = line.find(';');
                std::string val = line.substr(prefix.size(), semi == std::string::npos ? std::string::npos : semi - prefix.size());
                if (!val.empty()) {
                    found = std::move(val);
                }
            }
        }
        return found;
    }
}

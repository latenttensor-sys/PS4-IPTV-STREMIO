#include "seerr_service.h"

#include "../network/http.h"
#include "../platform/log.h"
#include "../platform/redact.h"
#include "../storage/profile_store.h"
#include "../storage/settings_store.h"

namespace {
    const size_t MAX_SEERR_BYTES = 8u << 20;

    http::Response sendOnce(const std::string &base, const seerr::Endpoint &ep, const std::string &cookie,
                            const CancelToken &token) {
        http::Request req;
        req.url = base + ep.path;
        req.method = seerr::methodName(ep.method);
        req.post = ep.method == seerr::Method::Post;
        req.body = ep.body;
        req.cancel = token.shared();
        req.connectTimeoutMs = 8000;
        req.totalTimeoutMs = 25000;
        req.maxBytes = MAX_SEERR_BYTES;
        req.credentials = true;
        if (!ep.body.empty()) {
            req.headers.push_back("Content-Type: application/json");
        }
        req.headers.push_back("Accept: application/json");
        if (ep.requiresAuth && !cookie.empty()) {
            req.headers.push_back("Cookie: connect.sid=" + cookie);
        }
        return http::get(req);
    }

    bool loginWithJellyfinSync(const std::string &base, const std::string &username, const std::string &password,
                               const std::string &jfServer, const CancelToken &token,
                               std::string &cookieOut, seerr::User &userOut, std::string &errOut) {
        seerr::Endpoint ep = seerr::authJellyfinEndpoint(username, password, jfServer);
        http::Response r = sendOnce(base, ep, "", token);
        if (!r.ok()) {
            errOut = r.status == 401 || r.status == 403 ? "Seerr rejected Jellyfin credentials" : http::describe(r);
            return false;
        }
        std::string sid = seerr::extractSessionCookie(r.setCookies);
        if (sid.empty()) {
            errOut = "Seerr sign-in returned no session cookie";
            return false;
        }
        redact::addSecret(sid);
        cookieOut = sid;
        seerr::parseUser(r.body, userOut);
        return true;
    }
}

SeerrService::SeerrService(JobSystem &j, SettingsStore &s, ProfileStore &p)
        : jobs(j), settingsStore(s), profileStore(p) {}

void SeerrService::registerCookieSecret(const std::string &cookie) {
    if (!cookie.empty()) {
        redact::addSecret(cookie);
    }
}

std::string SeerrService::resolvedBase(std::string &error) const {
    return seerr::serverBase(settingsStore.get().seerrUrl, error);
}

bool SeerrService::configured() const {
    std::string err;
    return !resolvedBase(err).empty();
}

bool SeerrService::signedIn() const {
    std::lock_guard<std::mutex> lock(mu);
    return state.authenticated && !state.sessionCookie.empty();
}

std::string SeerrService::baseUrl() const {
    std::string err;
    return resolvedBase(err);
}

seerr::PublicSettings SeerrService::publicSettings() const {
    std::lock_guard<std::mutex> lock(mu);
    return state.pub;
}

seerr::ServerStatus SeerrService::serverStatus() const {
    std::lock_guard<std::mutex> lock(mu);
    return state.status;
}

seerr::User SeerrService::currentUser() const {
    std::lock_guard<std::mutex> lock(mu);
    return state.user;
}

std::string SeerrService::lastError() const {
    std::lock_guard<std::mutex> lock(mu);
    return state.lastErr;
}

std::string SeerrService::imageUrl(const std::string &tmdbPath, const std::string &tmdbSize, int nextWidth) const {
    std::string base;
    bool cacheImages = false;
    {
        std::lock_guard<std::mutex> lock(mu);
        base = state.base;
        cacheImages = state.pub.cacheImages;
    }
    if (base.empty()) {
        std::string err;
        base = resolvedBase(err);
    }
    return seerr::imageUrl(base, tmdbPath, cacheImages, tmdbSize, nextWidth);
}

const iptv::Profile *SeerrService::linkedJellyfinProfile(bool *multipleOut) const {
    if (multipleOut) {
        *multipleOut = false;
    }
    const std::string wantedId = settingsStore.get().seerrJellyfinProfileId;
    if (!wantedId.empty()) {
        const iptv::Profile *p = profileStore.find(wantedId);
        if (p && p->isMediaServer()) {
            return p;
        }
    }
    const iptv::Profile *first = nullptr;
    int count = 0;
    for (const iptv::Profile &p: profileStore.profiles()) {
        if (p.isMediaServer()) {
            if (!first) {
                first = &p;
            }
            count++;
        }
    }
    if (count > 1) {
        if (multipleOut) {
            *multipleOut = true;
        }
        return nullptr;
    }
    return first;
}

void SeerrService::clearSession() {
    std::lock_guard<std::mutex> lock(mu);
    sessionEpoch++;
    state = SessionState();
}

CancelToken SeerrService::connect(std::function<void(const ConnectOutcome &)> callback) {
    auto out = std::make_shared<ConnectOutcome>();
    std::string err;
    std::string base = resolvedBase(err);
    bool multiple = false;
    const iptv::Profile *jfPtr = linkedJellyfinProfile(&multiple);
    iptv::Profile jf = jfPtr ? *jfPtr : iptv::Profile();
    const bool hasJf = jfPtr != nullptr;
    uint64_t epoch = 0;
    {
        std::lock_guard<std::mutex> lock(mu);
        epoch = sessionEpoch;
    }

    return jobs.submit(JobPriority::High, "seerr connect",
                       [this, out, base, err, hasJf, multiple, jf, epoch](const CancelToken &token) {
                           if (base.empty()) {
                               out->message = err.empty() ? "Seerr URL is not configured" : err;
                               return;
                           }
                           // 1) GET /api/v1/status (resolves redirects cleanly before any POST)
                           http::Response rs = sendOnce(base, seerr::statusEndpoint(), "", token);
                           if (!rs.ok()) {
                               out->message = http::describe(rs);
                               return;
                           }
                           if (!seerr::parseStatus(rs.body, out->status)) {
                               out->message = "Not a Seerr server";
                               return;
                           }
                           // 2) GET /api/v1/settings/public
                           http::Response rp = sendOnce(base, seerr::publicSettingsEndpoint(), "", token);
                           if (!rp.ok() || !seerr::parsePublicSettings(rp.body, out->publicSettings)) {
                               out->message = rp.ok() ? "Unreadable Seerr public settings" : http::describe(rp);
                               return;
                           }
                           if (!out->publicSettings.initialized) {
                               out->message = "Seerr server is not initialized yet";
                               return;
                           }
                           if (!hasJf) {
                               out->needsJellyfinProfile = !multiple;
                               out->multipleJellyfinProfiles = multiple;
                               out->message = multiple ? "Multiple Jellyfin profiles found — choose one in Settings"
                                                       : "Add a Jellyfin profile first to reuse login";
                               return;
                           }
                           if (jf.password.empty()) {
                               out->needsPassword = true;
                               out->message = "Jellyfin profile has no password saved for Seerr login";
                               return;
                           }
                           // 3) POST /api/v1/auth/jellyfin (serialized via loginMu)
                           std::string sid;
                           std::string loginErr;
                           {
                               std::lock_guard<std::mutex> llock(loginMu);
                               if (!loginWithJellyfinSync(base, jf.username, jf.password, jf.server, token, sid, out->user,
                                                          loginErr)) {
                                   out->message = loginErr;
                                   return;
                               }
                               registerCookieSecret(sid);
                               std::lock_guard<std::mutex> lock(mu);
                               if (sessionEpoch != epoch) {
                                   out->message = "Session changed during connect";
                                   return;
                               }
                               state.base = base;
                               state.sessionCookie = sid;
                               state.jfUser = jf.username;
                               state.jfServer = jf.server;
                               state.status = out->status;
                               state.pub = out->publicSettings;
                               state.user = out->user;
                               state.authenticated = true;
                               state.lastErr.clear();
                           }
                           out->ok = true;
                           out->message = "Connected to Seerr " + out->status.version;
                           LOG_I("seerr", "connected to Seerr %s (mediaServerType=%d, cacheImages=%d)",
                                 out->status.version.c_str(), out->publicSettings.mediaServerType,
                                 out->publicSettings.cacheImages ? 1 : 0);
                       },
                       [this, out, epoch, callback]() {
                           if (!out->ok && !out->message.empty()) {
                               std::lock_guard<std::mutex> lock(mu);
                               if (sessionEpoch == epoch) {
                                   state.lastErr = out->message;
                               }
                           }
                           if (callback) {
                               callback(*out);
                           }
                       });
}

CancelToken SeerrService::call(const seerr::Endpoint &endpoint, std::function<void(const ApiResponse &)> callback) {
    auto out = std::make_shared<ApiResponse>();
    std::string err;
    std::string base = resolvedBase(err);
    std::string cookie;
    uint64_t epoch = 0;
    {
        std::lock_guard<std::mutex> lock(mu);
        cookie = state.sessionCookie;
        epoch = sessionEpoch;
    }
    const iptv::Profile *jfPtr = linkedJellyfinProfile();
    iptv::Profile jf = jfPtr ? *jfPtr : iptv::Profile();
    const bool canReauth = jfPtr != nullptr && !jf.password.empty();

    return jobs.submit(JobPriority::Normal, "seerr api",
                       [this, out, base, err, endpoint, cookie, canReauth, jf, epoch](const CancelToken &token) {
                           if (base.empty()) {
                               out->error = err.empty() ? "Seerr URL is not configured" : err;
                               return;
                           }
                           auto ensureLogin = [&](const std::string &failedCookie, std::string &cookieOut) -> bool {
                               std::lock_guard<std::mutex> llock(loginMu);
                               {
                                   std::lock_guard<std::mutex> lock(mu);
                                   if (sessionEpoch != epoch) {
                                       return false;
                                   }
                                   // Reuse session if another worker already signed in
                                   if (!state.sessionCookie.empty() && state.sessionCookie != failedCookie) {
                                       cookieOut = state.sessionCookie;
                                       return true;
                                   }
                               }
                               seerr::ServerStatus st;
                               seerr::PublicSettings ps;
                               http::Response rs = sendOnce(base, seerr::statusEndpoint(), "", token);
                               if (rs.ok()) {
                                   seerr::parseStatus(rs.body, st);
                               }
                               http::Response rp = sendOnce(base, seerr::publicSettingsEndpoint(), "", token);
                               if (rp.ok()) {
                                   seerr::parsePublicSettings(rp.body, ps);
                               }
                               seerr::User u;
                               std::string lerr;
                               if (!loginWithJellyfinSync(base, jf.username, jf.password, jf.server, token,
                                                          cookieOut, u, lerr)) {
                                   return false;
                               }
                               std::lock_guard<std::mutex> lock(mu);
                               if (sessionEpoch != epoch) {
                                   return false;
                               }
                               state.base = base;
                               state.sessionCookie = cookieOut;
                               if (!st.version.empty()) state.status = st;
                               if (ps.initialized) state.pub = ps;
                               state.user = u;
                               state.authenticated = true;
                               return true;
                           };

                           std::string activeCookie = cookie;
                           if (endpoint.requiresAuth && activeCookie.empty() && canReauth) {
                               ensureLogin("", activeCookie);
                           }
                           http::Response r = sendOnce(base, endpoint, activeCookie, token);
                           // Auto re-auth once if session expired (401)
                           if (endpoint.requiresAuth && r.status == 401 && canReauth) {
                               std::string newCookie;
                               if (ensureLogin(activeCookie, newCookie)) {
                                   r = sendOnce(base, endpoint, newCookie, token);
                               }
                           }
                           out->httpStatus = r.status;
                           out->body = std::move(r.body);
                           out->ok = r.ok();
                           if (!out->ok) {
                               out->error = r.error == http::Error::None && r.status == 401
                                            ? "Seerr session expired — check Jellyfin login"
                                            : http::describe(r);
                           }
                       },
                       [out, callback]() {
                           if (callback) {
                               callback(*out);
                           }
                       });
}

CancelToken SeerrService::discoverTrending(
        int page, const std::string &mediaType, const std::string &timeWindow,
        std::function<void(bool, const seerr::PagedMedia &, const std::string &)> cb) {
    return call(seerr::discoverTrendingEndpoint(page, mediaType, timeWindow),
                [cb](const ApiResponse &r) {
                    seerr::PagedMedia data;
                    bool parsed = r.ok && seerr::parsePagedMedia(r.body, data);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr response") : r.error);
                });
}

CancelToken SeerrService::discoverMovies(
        const seerr::DiscoverFilter &filter,
        std::function<void(bool, const seerr::PagedMedia &, const std::string &)> cb) {
    return call(seerr::discoverMoviesEndpoint(filter),
                [cb](const ApiResponse &r) {
                    seerr::PagedMedia data;
                    bool parsed = r.ok && seerr::parsePagedMedia(r.body, data, seerr::MediaType::Movie);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr response") : r.error);
                });
}

CancelToken SeerrService::discoverTv(
        const seerr::DiscoverFilter &filter,
        std::function<void(bool, const seerr::PagedMedia &, const std::string &)> cb) {
    return call(seerr::discoverTvEndpoint(filter),
                [cb](const ApiResponse &r) {
                    seerr::PagedMedia data;
                    bool parsed = r.ok && seerr::parsePagedMedia(r.body, data, seerr::MediaType::Tv);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr response") : r.error);
                });
}

CancelToken SeerrService::search(
        const std::string &query, int page,
        std::function<void(bool, const seerr::PagedMedia &, const std::string &)> cb) {
    return call(seerr::searchEndpoint(query, page),
                [cb](const ApiResponse &r) {
                    seerr::PagedMedia data;
                    bool parsed = r.ok && seerr::parsePagedMedia(r.body, data);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr response") : r.error);
                });
}

CancelToken SeerrService::movieDetails(
        int64_t movieId,
        std::function<void(bool, const seerr::MovieDetails &, const std::string &)> cb) {
    return call(seerr::movieDetailsEndpoint(movieId),
                [cb](const ApiResponse &r) {
                    seerr::MovieDetails data;
                    bool parsed = r.ok && seerr::parseMovieDetails(r.body, data);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr movie details") : r.error);
                });
}

CancelToken SeerrService::tvDetails(
        int64_t tvId,
        std::function<void(bool, const seerr::TvDetails &, const std::string &)> cb) {
    return call(seerr::tvDetailsEndpoint(tvId),
                [cb](const ApiResponse &r) {
                    seerr::TvDetails data;
                    bool parsed = r.ok && seerr::parseTvDetails(r.body, data);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr TV details") : r.error);
                });
}

CancelToken SeerrService::listRequests(
        int take, int skip, const std::string &filter,
        std::function<void(bool, const seerr::RequestPage &, const std::string &)> cb) {
    return call(seerr::listRequestsEndpoint(take, skip, filter),
                [cb](const ApiResponse &r) {
                    seerr::RequestPage data;
                    bool parsed = r.ok && seerr::parseRequestPage(r.body, data);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr requests") : r.error);
                });
}

CancelToken SeerrService::createRequest(
        const seerr::CreateRequestBody &req,
        std::function<void(bool, const seerr::MediaRequest &, const std::string &)> cb) {
    return call(seerr::createRequestEndpoint(req),
                [cb](const ApiResponse &r) {
                    seerr::MediaRequest data;
                    bool parsed = r.ok && seerr::parseRequest(r.body, data);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr request response") : r.error);
                });
}

CancelToken SeerrService::updateRequest(
        int64_t requestId, const seerr::UpdateRequestBody &req,
        std::function<void(bool, const seerr::MediaRequest &, const std::string &)> cb) {
    return call(seerr::updateRequestEndpoint(requestId, req),
                [cb](const ApiResponse &r) {
                    seerr::MediaRequest data;
                    bool parsed = r.ok && seerr::parseRequest(r.body, data);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr request response") : r.error);
                });
}

CancelToken SeerrService::deleteRequest(int64_t requestId, std::function<void(bool, const std::string &)> cb) {
    return call(seerr::deleteRequestEndpoint(requestId),
                [cb](const ApiResponse &r) {
                    cb(r.ok, r.ok ? "" : r.error);
                });
}

CancelToken SeerrService::decideRequest(
        int64_t requestId, bool approve,
        std::function<void(bool, const seerr::MediaRequest &, const std::string &)> cb) {
    return call(seerr::decideRequestEndpoint(requestId, approve),
                [cb](const ApiResponse &r) {
                    seerr::MediaRequest data;
                    bool parsed = r.ok && seerr::parseRequest(r.body, data);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr request response") : r.error);
                });
}

CancelToken SeerrService::createIssue(
        int issueType, int64_t mediaId, const std::string &message,
        std::function<void(bool, const seerr::Issue &, const std::string &)> cb) {
    return call(seerr::createIssueEndpoint(issueType, mediaId, message),
                [cb](const ApiResponse &r) {
                    seerr::Issue data;
                    bool parsed = r.ok && seerr::parseIssue(r.body, data);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr issue response") : r.error);
                });
}

CancelToken SeerrService::genres(
        bool tv, std::function<void(bool, const std::vector<seerr::Genre> &, const std::string &)> cb) {
    return call(tv ? seerr::tvGenresSliderEndpoint() : seerr::movieGenresSliderEndpoint(),
                [cb](const ApiResponse &r) {
                    std::vector<seerr::Genre> data;
                    bool parsed = r.ok && seerr::parseGenres(r.body, data);
                    cb(parsed, data, r.ok ? (parsed ? "" : "Unreadable Seerr genres") : r.error);
                });
}

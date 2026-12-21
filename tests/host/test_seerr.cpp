// Host unit tests for Seerr REST API v1 client builders, parsers, and full 218-op registry.
#include <string>
#include <vector>

#include "check.h"
#include "../../src/iptv/seerr_api.h"

using namespace seerr;

TEST(seerr_operation_registry_matches_openapi_218) {
    const size_t n = operationCount();
    CHECK_EQ(n, (size_t) 218);
    int gets = 0, posts = 0, puts = 0, dels = 0;
    const OperationSpec *ops = operations();
    for (size_t i = 0; i < n; i++) {
        CHECK_EQ(ops[i].id, (int) (i + 1));
        CHECK(ops[i].pathTemplate != nullptr && ops[i].pathTemplate[0] == '/');
        switch (ops[i].method) {
            case Method::Get: gets++; break;
            case Method::Post: posts++; break;
            case Method::Put: puts++; break;
            case Method::Delete: dels++; break;
        }
    }
    CHECK_EQ(gets, 115);
    CHECK_EQ(posts, 75);
    CHECK_EQ(puts, 11);
    CHECK_EQ(dels, 17);
    CHECK(findOperation(Method::Post, "/auth/jellyfin") != nullptr);
    CHECK(findOperation(Method::Put, "/request/{requestId}") != nullptr);
    CHECK(findOperation(Method::Delete, "/watchlist/{tmdbId}") != nullptr);
    CHECK(findOperation(Method::Get, "/nonexistent") == nullptr);
}

TEST(seerr_server_base_and_image_urls) {
    std::string err;
    CHECK_EQ(serverBase("192.168.1.224:5055", err), std::string("http://192.168.1.224:5055"));
    CHECK_EQ(serverBase("http://192.168.1.224:5055/login", err), std::string("http://192.168.1.224:5055"));
    CHECK_EQ(serverBase("http://192.168.1.224:5055/api/v1", err), std::string("http://192.168.1.224:5055"));
    CHECK(serverBase("", err).empty());

    std::string imgProxy = imageUrl("http://192.168.1.224:5055", "/abc.jpg", true);
    CHECK_EQ(imgProxy, std::string("http://192.168.1.224:5055/imageproxy/tmdb/t/p/w500/abc.jpg"));
    std::string imgNext = imageUrl("http://192.168.1.224:5055", "/abc.jpg", false, "w500", 640);
    CHECK(imgNext.find("http://192.168.1.224:5055/_next/image?url=") == 0);
    CHECK(imgNext.find("&w=640&q=75") != std::string::npos);
    CHECK_EQ(imageUrl("", "/abc.jpg", false), std::string("https://image.tmdb.org/t/p/w500/abc.jpg"));
}

TEST(seerr_builders_parsers_and_cookie_extraction) {
    DiscoverFilter f;
    f.page = 2;
    f.genre = "28,878";
    f.sortBy = "vote_average.desc";
    f.voteAverageGte = 7.5;
    f.watchRegion = "US";
    f.watchProviders = "8";
    Endpoint dm = discoverMoviesEndpoint(f);
    CHECK(dm.method == Method::Get);
    CHECK(dm.path.find("/api/v1/discover/movies?") == 0);
    CHECK(dm.path.find("page=2") != std::string::npos);
    CHECK(dm.path.find("sortBy=vote_average.desc") != std::string::npos);
    CHECK(dm.path.find("watchRegion=US") != std::string::npos);

    CreateRequestBody allTv;
    allTv.mediaType = MediaType::Tv;
    allTv.mediaId = 1396;
    allTv.allSeasons = true;
    Endpoint eAll = createRequestEndpoint(allTv);
    CHECK(eAll.method == Method::Post);
    CHECK(eAll.body.find("\"seasons\":\"all\"") != std::string::npos);

    UpdateRequestBody upd;
    upd.mediaType = MediaType::Tv;
    upd.seasons = {1, 3};
    Endpoint eUpd = updateRequestEndpoint(42, upd);
    CHECK(eUpd.method == Method::Put);
    CHECK_EQ(eUpd.path, std::string("/api/v1/request/42"));
    CHECK(eUpd.body.find("[1,3]") != std::string::npos);

    const OperationSpec *delWatch = findOperation(Method::Delete, "/watchlist/{tmdbId}");
    CHECK(delWatch != nullptr);
    Endpoint built;
    std::string err;
    CHECK(buildOperation(*delWatch, {{"tmdbId", "550"}}, {{"mediaType", "movie"}}, "", built, err));
    CHECK(built.method == Method::Delete);
    CHECK_EQ(built.path, std::string("/api/v1/watchlist/550?mediaType=movie"));

    // Skips empty cookie clearing headers and keeps latest non-empty value
    std::string cookie = extractSessionCookie({"connect.sid=; Path=/", "other=1; Path=/",
                                               "connect.sid=s%3Aabc123; Path=/; HttpOnly"});
    CHECK_EQ(cookie, std::string("s%3Aabc123"));

    ServerStatus st;
    CHECK(parseStatus(R"({"version":"3.5.2","commitTag":"abc","updateAvailable":false,"commitsBehind":0,"restartRequired":false})", st));
    CHECK_EQ(st.version, std::string("3.5.2"));

    PublicSettings ps;
    CHECK(parsePublicSettings(R"({"initialized":true,"mediaServerType":2,"mediaServerLogin":true,"partialRequestsEnabled":true,"cacheImages":false})", ps));
    CHECK(ps.initialized && ps.mediaServerType == 2 && ps.mediaServerLogin && ps.partialRequestsEnabled && !ps.cacheImages);

    PagedMedia pm;
    CHECK(parsePagedMedia(R"({"page":1,"totalPages":5,"totalResults":100,"results":[{"id":693134,"mediaType":"movie","title":"Dune: Part Two","releaseDate":"2024-02-27","voteAverage":8.2,"posterPath":"/d.jpg","mediaInfo":{"id":9,"tmdbId":693134,"status":5}}]})", pm));
    CHECK_EQ(pm.results.size(), (size_t) 1);
    CHECK_EQ(pm.results[0].year, 2024);
    CHECK(pm.results[0].mediaInfo.status == MediaStatus::Available);
}

TEST(seerr_auth_jellyfin_hostname_omission) {
    Endpoint omitted = authJellyfinEndpoint("u", "p");
    CHECK(omitted.method == Method::Post);
    CHECK_EQ(omitted.path, std::string("/api/v1/auth/jellyfin"));
    CHECK(omitted.body.find("\"username\":\"u\"") != std::string::npos);
    CHECK(omitted.body.find("\"password\":\"p\"") != std::string::npos);
    CHECK(omitted.body.find("hostname") == std::string::npos);

    Endpoint explicitHost = authJellyfinEndpoint("u", "p", "http://192.168.1.10:8096");
    CHECK(explicitHost.body.find("\"hostname\":\"http://192.168.1.10:8096\"") != std::string::npos);
}

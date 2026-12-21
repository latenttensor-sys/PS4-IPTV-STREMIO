// Host unit tests for Seerr REST API v1 client builders, parsers, and full 218-op registry.
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

#include "iptv/seerr_api.h"

using namespace seerr;

static void checkRegistry() {
    const size_t n = operationCount();
    assert(n == 218);
    int gets = 0, posts = 0, puts = 0, dels = 0;
    const OperationSpec *ops = operations();
    for (size_t i = 0; i < n; i++) {
        assert(ops[i].id == (int) (i + 1));
        assert(ops[i].pathTemplate != nullptr && ops[i].pathTemplate[0] == '/');
        switch (ops[i].method) {
            case Method::Get: gets++; break;
            case Method::Post: posts++; break;
            case Method::Put: puts++; break;
            case Method::Delete: dels++; break;
        }
    }
    assert(gets == 115);
    assert(posts == 75);
    assert(puts == 11);
    assert(dels == 17);
    assert(findOperation(Method::Post, "/auth/jellyfin") != nullptr);
    assert(findOperation(Method::Put, "/request/{requestId}") != nullptr);
    assert(findOperation(Method::Delete, "/watchlist/{tmdbId}") != nullptr);
    assert(findOperation(Method::Get, "/nonexistent") == nullptr);
}

static void checkServerAndImages() {
    std::string err;
    assert(serverBase("192.168.1.224:5055", err) == "http://192.168.1.224:5055");
    assert(serverBase("http://192.168.1.224:5055/login", err) == "http://192.168.1.224:5055");
    assert(serverBase("http://192.168.1.224:5055/api/v1", err) == "http://192.168.1.224:5055");
    assert(serverBase("", err).empty());

    std::string imgProxy = imageUrl("http://192.168.1.224:5055", "/abc.jpg", true);
    assert(imgProxy == "http://192.168.1.224:5055/imageproxy/tmdb/t/p/w500/abc.jpg");
    std::string imgNext = imageUrl("http://192.168.1.224:5055", "/abc.jpg", false, "w500", 640);
    assert(imgNext.find("http://192.168.1.224:5055/_next/image?url=") == 0);
    assert(imgNext.find("&w=640&q=75") != std::string::npos);
    assert(imageUrl("", "/abc.jpg", false) == "https://image.tmdb.org/t/p/w500/abc.jpg");
}

static void checkBuildersAndParsers() {
    DiscoverFilter f;
    f.page = 2;
    f.genre = "28,878";
    f.sortBy = "vote_average.desc";
    f.voteAverageGte = 7.5;
    f.watchRegion = "US";
    f.watchProviders = "8";
    Endpoint dm = discoverMoviesEndpoint(f);
    assert(dm.method == Method::Get);
    assert(dm.path.find("/api/v1/discover/movies?") == 0);
    assert(dm.path.find("page=2") != std::string::npos);
    assert(dm.path.find("sortBy=vote_average.desc") != std::string::npos);
    assert(dm.path.find("watchRegion=US") != std::string::npos);

    CreateRequestBody allTv;
    allTv.mediaType = MediaType::Tv;
    allTv.mediaId = 1396;
    allTv.allSeasons = true;
    Endpoint eAll = createRequestEndpoint(allTv);
    assert(eAll.method == Method::Post);
    assert(eAll.body.find("\"seasons\":\"all\"") != std::string::npos);

    UpdateRequestBody upd;
    upd.mediaType = MediaType::Tv;
    upd.seasons = {1, 3};
    Endpoint eUpd = updateRequestEndpoint(42, upd);
    assert(eUpd.method == Method::Put);
    assert(eUpd.path == "/api/v1/request/42");
    assert(eUpd.body.find("[1,3]") != std::string::npos);

    const OperationSpec *delWatch = findOperation(Method::Delete, "/watchlist/{tmdbId}");
    assert(delWatch != nullptr);
    Endpoint built;
    std::string err;
    assert(buildOperation(*delWatch, {{"tmdbId", "550"}}, {{"mediaType", "movie"}}, "", built, err));
    assert(built.method == Method::Delete);
    assert(built.path == "/api/v1/watchlist/550?mediaType=movie");

    std::string cookie = extractSessionCookie({"other=1; Path=/", "connect.sid=s%3Aabc123; Path=/; HttpOnly"});
    assert(cookie == "s%3Aabc123");

    ServerStatus st;
    assert(parseStatus(R"({"version":"3.5.2","commitTag":"abc","updateAvailable":false,"commitsBehind":0,"restartRequired":false})", st));
    assert(st.version == "3.5.2");

    PublicSettings ps;
    assert(parsePublicSettings(R"({"initialized":true,"mediaServerType":2,"mediaServerLogin":true,"partialRequestsEnabled":true,"cacheImages":false})", ps));
    assert(ps.initialized && ps.mediaServerType == 2 && ps.mediaServerLogin && ps.partialRequestsEnabled && !ps.cacheImages);

    PagedMedia pm;
    assert(parsePagedMedia(R"({"page":1,"totalPages":5,"totalResults":100,"results":[{"id":693134,"mediaType":"movie","title":"Dune: Part Two","releaseDate":"2024-02-27","voteAverage":8.2,"posterPath":"/d.jpg","mediaInfo":{"id":9,"tmdbId":693134,"status":5}}]})", pm));
    assert(pm.results.size() == 1);
    assert(pm.results[0].year == 2024);
    assert(pm.results[0].mediaInfo.status == MediaStatus::Available);
}

int main() {
    checkRegistry();
    checkServerAndImages();
    checkBuildersAndParsers();
    std::printf("test_seerr: OK (218 ops verified)\n");
    return 0;
}

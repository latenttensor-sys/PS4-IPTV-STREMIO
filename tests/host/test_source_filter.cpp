// §4 (next cycle) / NEXT3 §12: the quality selector over the automatic order, subtitle evidence; nothing invented
// NEXT1-FIX1 §3: audio confirmed / advertised / inferred, five subtitle levels, the personalized order
#include "check.h"

#include <map>
#include <set>
#include <string>
#include <vector>

#include "../../src/app/source_filter.h"

using namespace sourcefilter;

namespace {
    sources::StreamOption stream(const std::string &name, const std::string &description, bool torrent = false) {
        sources::StreamOption o;
        o.url = torrent ? "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567" : "https://example.invalid/v.mkv";
        o.name = name;
        o.description = description;
        if (torrent) {
            o.torrent.infoHash = "0123456789abcdef0123456789abcdef01234567";
            o.torrent.fileIdx = 0;
        }
        return o;
    }

    streamchoice::Context context() {
        streamchoice::Context c;
        c.audioLanguage = "tr";
        c.subtitleLanguage = "tr";
        c.runtimeSeconds = 7200;
        return c;
    }
}

TEST(source_subtitle_evidence_levels_from_real_evidence_only) {
    const streamchoice::Context c = context();
    sources::StreamOption plain = stream("Torrentio 1080p", "Film.2019.1080p.WEB-DL.x264");
    quality::Advertised a = quality::parse(plain.name, plain.description, plain.filename);
    CHECK(subtitleEvidence(plain, a, "tr", nullptr, nullptr, nullptr) == SubtitleEvidence::Unknown);
    TitleSubtitles title;
    title.languages = {"tur", "eng"};
    CHECK(subtitleEvidence(plain, a, "tr", nullptr, nullptr, &title) == SubtitleEvidence::TitleOnly);
    TitleSubtitles other;
    other.languages = {"eng"};
    CHECK(subtitleEvidence(plain, a, "tr", nullptr, nullptr, &other) == SubtitleEvidence::Unknown);
    // a subtitle add-on names this stream's exact release
    sources::StreamOption named = plain;
    named.filename = "Film.2019.1080p.WEB-DL.x264-GRP.mkv";
    TitleSubtitles releases = title;
    releases.releases.push_back({"tur", "Film 2019 1080p WEB-DL x264-GRP"});
    CHECK(subtitleEvidence(named, a, "tr", nullptr, nullptr, &releases) == SubtitleEvidence::ReleaseMatch);
    releases.releases[0].second = "Film.2019.720p.BluRay.x264-OTHER";
    CHECK(subtitleEvidence(named, a, "tr", nullptr, nullptr, &releases) == SubtitleEvidence::TitleOnly);
    CHECK(sameRelease("Film.2019.1080p.WEB-DL.x264-GRP.srt", "film 2019 1080p web dl x264 grp.mkv"));
    CHECK(!sameRelease("", "") && !sameRelease("Film", "Film") && !sameRelease("Film.2019.1080p", "Film.2019.720p"));
    // the release text states Turkish subtitles
    sources::StreamOption stated = stream("1080p", "Film.2019.1080p.WEB-DL TR Altyazılı");
    quality::Advertised as = quality::parse(stated.name, stated.description, stated.filename);
    CHECK(subtitleEvidence(stated, as, "tr", nullptr, nullptr, &title) == SubtitleEvidence::Advertised);   // probable
    // a subtitle file the add-on attached to this stream
    sources::StreamOption attached = plain;
    attached.subtitles.push_back({"https://example.invalid/s.srt", "tur", ""});
    CHECK(subtitleEvidence(attached, a, "tr", nullptr, nullptr, nullptr) == SubtitleEvidence::ReleaseMatch);
    // the server's playlist lists a Turkish track: in the stream itself
    streamfacts::Check check;
    check.hls = true;
    check.master.subtitleLanguages = {"tr"};
    CHECK(subtitleEvidence(plain, a, "tr", &check, nullptr, nullptr) == SubtitleEvidence::Confirmed);
    const std::vector<std::string> measured = {"tur"};
    CHECK(subtitleEvidence(plain, a, "tr", nullptr, &measured, nullptr) == SubtitleEvidence::Confirmed);
    // no preferred language: nothing to say
    CHECK(subtitleEvidence(stated, as, "", &check, &measured, &title) == SubtitleEvidence::Unknown);
}

// NEXT3 §12: one quality selector over the one automatic order; a stream that states no resolution is unknown, not
// missing: All shows it, no class claims it
TEST(source_quality_selector_keeps_the_automatic_order_and_unknown_in_all) {
    const streamchoice::Context c = context();
    std::vector<sources::StreamOption> o = {
        stream("4K", "Film.2019.2160p.HEVC.HDR 18.2 GB 👤 40", true),
        stream("1080p", "Film.2019.1080p.x264 2.1 GB TR Dublaj"),
        stream("720p", "Film.2019.720p 900 MB 👤 3", true),
        stream("Film", "Film.2019"),   // states nothing
        stream("1440p", "Film.2019.1440p.x265 6 GB"),
        stream("480p", "Film.2019.480p.XviD 700 MB"),
    };
    std::vector<Facts> f;
    for (const auto &s: o) {
        f.push_back(factsOf(s, c));
    }
    CHECK(f[0].height == 2160 && f[1].height == 1080 && f[2].height == 720 && f[3].height == 0);
    CHECK(f[0].seeders == 40 && f[2].seeders == 3 && f[1].seeders == -1 && f[3].seeders == -1);
    CHECK((view(f, Quality::All) == std::vector<size_t>{0, 1, 2, 3, 4, 5}));   // every stream, in the given order
    CHECK((view(f, Quality::Uhd) == std::vector<size_t>{0}));
    CHECK((view(f, Quality::FullHd) == std::vector<size_t>{1, 4}));            // 1440p: up to below 4K
    CHECK((view(f, Quality::HdOrLower) == std::vector<size_t>{2, 5}));         // "says nothing" is not 720p
    CHECK(qualityOf(0) == Quality::All && qualityOf(900) == Quality::All);    // unknown / odd: All only
    CHECK((counts(f) == std::vector<size_t>{6, 1, 2, 2}));
    // L2 / R2 stop at the ends
    CHECK(step(Quality::All, -1) == Quality::All && step(Quality::All, 1) == Quality::Uhd);
    CHECK(step(Quality::HdOrLower, 1) == Quality::HdOrLower && step(Quality::FullHd, -1) == Quality::Uhd);
    CHECK(std::string(qualityKey(Quality::All)) == "source.quality.all");
    CHECK(std::string(qualityKey(Quality::HdOrLower)) == "source.quality.hd");
    // a letterboxed 4K HLS picture (3840 x 1600) is 4K, a 1920 x 800 one 1080p (the server's playlist, checked)
    std::map<std::string, streamfacts::Check> checks;
    sources::StreamOption scope = stream("Live", "Film");
    scope.url = "https://example.invalid/scope.m3u8";
    streamfacts::Check k;
    k.state = streamfacts::Check::State::Available;
    k.hls = true;
    streamfacts::HlsVariant v;
    v.bandwidth = 20000000;
    v.width = 3840;
    v.height = 1600;
    k.master.variants.push_back(v);
    checks[scope.url] = k;
    streamchoice::Context withChecks = c;
    withChecks.checks = &checks;
    CHECK(qualityOf(factsOf(scope, withChecks).height) == Quality::Uhd);
    checks[scope.url].master.variants[0].width = 1920;
    checks[scope.url].master.variants[0].height = 800;
    CHECK(qualityOf(factsOf(scope, withChecks).height) == Quality::FullHd);
}

// NEXT1-FIX1 §3: how sure the audio in the preferred language is; a release match outranks the release text alone
TEST(source_language_evidence_audio_levels_and_subtitle_order) {
    using langevidence::Audio;
    using langevidence::Subtitles;
    const quality::Advertised dub = quality::parse("1080p", "Film.2019.1080p TR Dublaj", "");
    const quality::Advertised multi = quality::parse("1080p", "Film.2019.1080p MULTi", "");
    const quality::Advertised plain = quality::parse("1080p", "Film.2019.1080p", "");
    CHECK(langevidence::audio(dub, "tr", nullptr, nullptr) == Audio::Advertised);
    CHECK(langevidence::audio(multi, "tr", nullptr, nullptr) == Audio::Inferred);
    CHECK(langevidence::audio(plain, "tr", nullptr, nullptr) == Audio::Unknown);
    const std::vector<std::string> hls = {"tr", "en"};
    CHECK(langevidence::audio(plain, "tur", &hls, nullptr) == Audio::Confirmed);   // the server's playlist
    const std::vector<std::string> played = {"tur"};
    CHECK(langevidence::audio(multi, "tr", nullptr, &played) == Audio::Confirmed);  // the player saw the track here
    CHECK(langevidence::audio(dub, "", &hls, &played) == Audio::Unknown);           // Auto: nothing to say
    CHECK(langevidence::audio(multi, "mul", nullptr, nullptr) == Audio::Unknown);
    // the release text states subtitles AND the add-on attached a file for this stream: the stronger one
    sources::StreamOption both = stream("1080p", "Film.2019.1080p.WEB-DL TR Altyazılı");
    both.subtitles.push_back({"https://example.invalid/s.srt", "tur", ""});
    const quality::Advertised a = quality::parse(both.name, both.description, both.filename);
    CHECK(langevidence::subtitles(both, a, "tr", nullptr, nullptr, nullptr) == Subtitles::ReleaseMatch);
    // points: confirmed > advertised (a dub a little more) > inferred; subtitles only when wanted
    CHECK(langevidence::points(Audio::Confirmed, false, Subtitles::Unknown, true, false) == 10);
    CHECK(langevidence::points(Audio::Advertised, true, Subtitles::Unknown, true, false) == 9);
    CHECK(langevidence::points(Audio::Advertised, false, Subtitles::Unknown, true, false) == 8);
    CHECK(langevidence::points(Audio::Inferred, false, Subtitles::Unknown, true, false) == 3);
    // the audio is in the viewer's language: subtitles add nothing in Auto mode, they do in "always"
    CHECK(langevidence::points(Audio::Advertised, false, Subtitles::Confirmed, true, false) == 8);
    CHECK(langevidence::points(Audio::Advertised, false, Subtitles::Confirmed, true, true) == 12);
    CHECK(langevidence::points(Audio::Unknown, false, Subtitles::Confirmed, true, false) == 4);
    CHECK(langevidence::points(Audio::Unknown, false, Subtitles::ReleaseMatch, true, false) == 3);
    CHECK(langevidence::points(Audio::Unknown, false, Subtitles::Advertised, true, false) == 2);
    CHECK(langevidence::points(Audio::Unknown, false, Subtitles::TitleOnly, true, false) == 0);   // alike for all
    CHECK(langevidence::points(Audio::Unknown, false, Subtitles::Confirmed, false, false) == 0);  // subtitles off
    CHECK(std::string(langevidence::name(Subtitles::ReleaseMatch)) == "release-match");
}

// NEXT1-FIX1 §3: the automatic order: playability first, then how sure the languages are (NEXT3 §12: always)
TEST(source_personal_order_playability_first_then_language_confidence) {
    streamchoice::Context c = context();
    std::vector<sources::StreamOption> o = {
        stream("1080p", "Film.2019.1080p.x264 2.1 GB"),                       // nothing about languages
        stream("1080p", "Film.2019.1080p.x264 2.1 GB MULTi"),                 // TR possible
        stream("1080p", "Film.2019.1080p.x264 2.1 GB TR Dublaj"),             // TR stated
        stream("4K", "Film.2019.2160p.HEVC.HDR 18.2 GB TR Dublaj"),          // TR stated, may not play here
    };
    std::vector<size_t> order = streamchoice::rank(o, c);
    CHECK(order.size() == 4);
    CHECK(order[0] == 2 && order[1] == 1 && order[2] == 0 && order[3] == 3);   // playability, then confidence
    // the stream confirmed by what the player saw here goes ahead of the one that only states it
    quality::Verified played;
    played.audioLanguages = {"tur"};
    c.measured = [&played](const sources::StreamOption &s) {
        return s.description.find("MULTi") != std::string::npos ? &played : nullptr;
    };
    order = streamchoice::rank(o, c);
    CHECK(order[0] == 1 && order[1] == 2);
    CHECK(factsOf(o[1], c).audio == AudioEvidence::Confirmed && factsOf(o[1], c).audioMatch);
    CHECK(factsOf(o[0], c).audio == AudioEvidence::Unknown && !factsOf(o[0], c).audioMatch);
    // a subtitle file attached to a stream by its add-on counts when the audio is not known to match
    streamchoice::Context subs = context();
    subs.audioLanguage = "en";
    std::vector<sources::StreamOption> s2 = {stream("1080p", "Film.2019.1080p.x264 2.1 GB"),
                                             stream("1080p", "Film.2019.1080p.x264 2.1 GB")};
    s2[1].url = "https://example.invalid/w.mkv";
    s2[1].subtitles.push_back({"https://example.invalid/s.srt", "tur", ""});
    order = streamchoice::rank(s2, subs);
    CHECK(order[0] == 1);
}

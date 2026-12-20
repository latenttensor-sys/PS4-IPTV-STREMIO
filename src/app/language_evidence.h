// NEXT1-FIX1 §3: what is known about a stream's audio and subtitles in the viewer's languages, and how sure it is
// (host-testable, no platform calls). Used by the automatic order (streamchoice::order: the personalized ranking),
// the source sheet's filters (app/source_filter.h) and its rows.
//
// Nothing is invented: each level names where the knowledge comes from, the strongest that applies wins.
//
// Audio in the preferred language:
//   Confirmed    the stream's own track list has it: the server's HLS playlist (EXT-X-MEDIA TYPE=AUDIO, checked), or
//                the player saw the track when this stream played here
//   Advertised   the stream's name / description / file name states the language (a flag, "Turkish", "TR Dublaj")
//   Inferred     multi-audio is stated ("MULTi", "Dual audio") without naming the language: it may be one of them
//   Unknown
//
// Subtitles in the preferred subtitle language:
//   Confirmed     embedded in the stream: the server's HLS playlist lists it (checked), or the player saw the track
//                 here. A track inside the stream is timed to that stream.
//   ReleaseMatch  release-specific: the add-on attached a subtitle file in the language to this very stream, or a
//                 subtitle add-on names this stream's exact release for one (same release name). Its timing is NOT
//                 checked: a match is never proof that it is in sync.
//   Advertised    the release text says so ("TR Altyazılı", "ESub"): probable, not checked
//   TitleOnly     subtitle add-ons offer the language for the title, not for this release: the timing may differ
//   Unknown       nothing known (also when the add-ons were not asked yet)
//
// The ranking points (languagePoints): audio Confirmed 10, Advertised 8 (a dub 9), Inferred 3; subtitles (only when
// they are wanted: the subtitle mode is "always", or the audio is not at least Advertised) Confirmed 4,
// ReleaseMatch 3, Advertised 2, TitleOnly 0 (every stream of the title has it alike). The highest sum (14) stays
// below the gap between a stream this console plays and one it may not (quality::rank: 20 points): playability first.

#ifndef PS4IPTV_APP_LANGUAGE_EVIDENCE_H
#define PS4IPTV_APP_LANGUAGE_EVIDENCE_H

#include <set>
#include <string>
#include <utility>
#include <vector>

#include "source_types.h"
#include "../iptv/stream_quality.h"

namespace langevidence {

    enum class Audio { Unknown, Inferred, Advertised, Confirmed };
    enum class Subtitles { Unknown, TitleOnly, Advertised, ReleaseMatch, Confirmed };

    // what subtitle add-ons offer for the title (asked without a file: no hash match is possible here)
    struct TitleSubtitles {
        std::set<std::string> languages;                            // normalized ISO 639-2/T
        std::vector<std::pair<std::string, std::string>> releases;  // (language, release name) when the add-on said
    };

    // the same release: the names without extension, case, and separators (". _ - space") are equal; "" never
    bool sameRelease(const std::string &a, const std::string &b);

    // language: the preferred audio language ("" = Auto: Unknown). hlsAudioLanguages: the server's playlist (nullptr =
    // not checked); measuredAudioLanguages: the player's tracks when it played here (nullptr = it did not play)
    Audio audio(const quality::Advertised &advertised, const std::string &language,
                const std::vector<std::string> *hlsAudioLanguages,
                const std::vector<std::string> *measuredAudioLanguages);

    // hlsSubtitleLanguages / measuredSubtitleLanguages / titleSubtitles: nullptr = not known
    Subtitles subtitles(const sources::StreamOption &option, const quality::Advertised &advertised,
                        const std::string &language, const std::vector<std::string> *hlsSubtitleLanguages,
                        const std::vector<std::string> *measuredSubtitleLanguages,
                        const TitleSubtitles *titleSubtitles);

    // subtitlesAlways: the subtitle mode shows subtitles even when the audio is in the viewer's language
    double points(Audio audio, bool dubbed, Subtitles subtitles, bool subtitlesWanted, bool subtitlesAlways);

    // "confirmed", "advertised", ... (logs and tests)
    const char *name(Audio audio);
    const char *name(Subtitles subtitles);
}

#endif // PS4IPTV_APP_LANGUAGE_EVIDENCE_H

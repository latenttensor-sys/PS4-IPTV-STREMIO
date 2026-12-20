// A title's Stremio streams on the source sheet: the one quality selector, and what is known about each stream
// (host-testable, no platform calls).
//
// NEXT3 §12 (owner): the sheet has no sort and no filters any more. Every list is the one automatic order
// (streamchoice::order, audited in docs/v7-next3/SOURCE-ORDER.md), and a single quality selector narrows it:
//   All               every stream, the default; a stream that states no resolution is shown here
//   4K                2160 lines or more (or a 3840-wide HLS picture, letterboxed)
//   1080p             1080 up to below 4K (1440p included)
//   720p and lower    720 lines or fewer, stated or checked
// A stream that states no resolution is never put in 4K / 1080p / 720p: it is only unknown, not missing; All keeps it.
// The viewer can always pick any stream (nothing is hidden in All, nothing is blocked).
//
// What is known about audio and subtitles in the viewer's languages, and how sure it is: app/language_evidence.h
// (audio confirmed / advertised / inferred; subtitles confirmed embedded / release match / advertised / title only /
// unknown). None of these claims that subtitles are in sync.

#ifndef PS4IPTV_APP_SOURCE_FILTER_H
#define PS4IPTV_APP_SOURCE_FILTER_H

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "stream_choice.h"

namespace sourcefilter {

    enum class Quality {
        All,
        Uhd,            // 4K
        FullHd,         // 1080p (up to below 4K)
        HdOrLower,      // 720p and below (stated or checked)
        COUNT
    };

    using SubtitleEvidence = langevidence::Subtitles;
    using AudioEvidence = langevidence::Audio;
    using TitleSubtitles = langevidence::TitleSubtitles;
    using langevidence::sameRelease;

    // what one stream states, measured or checked: 0 / -1 = unknown
    struct Facts {
        int height = 0;
        int64_t size = 0;
        double mbps = 0;
        int seeders = -1;
        bool torrent = false;
        quality::Fit fit = quality::Fit::Good;
        bool fitStated = false;   // fit comes from something the stream said (not "nothing said")
        bool audioMatch = false;   // audio Advertised or Confirmed (multi-audio alone is not proof)
        AudioEvidence audio = AudioEvidence::Unknown;
        SubtitleEvidence subtitles = SubtitleEvidence::Unknown;
    };

    // check: the server's answer (nullptr = not asked); measuredSubtitleLanguages: the languages the player saw in this
    // stream here (nullptr = it did not play); titleSubtitles: what subtitle add-ons offer for the title (nullptr = not
    // asked)
    SubtitleEvidence subtitleEvidence(const sources::StreamOption &option, const quality::Advertised &advertised,
                                      const std::string &language, const streamfacts::Check *check,
                                      const std::vector<std::string> *measuredSubtitleLanguages,
                                      const TitleSubtitles *titleSubtitles);

    // everything known from the context: its checks (by the option's address), what was measured, the title's subtitles
    Facts factsOf(const sources::StreamOption &option, const streamchoice::Context &context);

    // the class of a picture height (0 = unknown: All only)
    Quality qualityOf(int height);

    bool matches(Quality quality, const Facts &facts);

    // the positions of `order` (the automatic order) the selector shows, in that order; facts[i] belongs to order[i]
    std::vector<size_t> view(const std::vector<Facts> &facts, Quality quality);

    // how many streams each class holds (the selector's counts); [All] = every stream
    std::vector<size_t> counts(const std::vector<Facts> &facts);

    // the next class for L2 / R2 (dir -1 / +1), stopping at the ends
    Quality step(Quality quality, int dir);

    // i18n key: "source.quality.<name>"
    const char *qualityKey(Quality quality);
}

#endif // PS4IPTV_APP_SOURCE_FILTER_H

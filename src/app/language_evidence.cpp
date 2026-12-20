#include "language_evidence.h"

#include <algorithm>

#include "../player/tracks.h"

namespace langevidence {

    namespace {
        bool has(const std::vector<std::string> *list, const std::string &language) {
            if (list == nullptr) {
                return false;
            }
            for (const auto &l: *list) {
                if (tracks::normalizeLanguage(l) == language) {
                    return true;
                }
            }
            return false;
        }
    }

    bool sameRelease(const std::string &a, const std::string &b) {
        auto norm = [](std::string s) {
            const size_t dot = s.rfind('.');
            if (dot != std::string::npos && s.size() - dot <= 5) {
                const std::string ext = s.substr(dot + 1);
                bool letters = !ext.empty();
                for (char ch: ext) {
                    letters &= (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
                }
                if (letters && ext.find_first_not_of("0123456789") != std::string::npos) {
                    s.erase(dot);   // "mkv", "mp4", "srt" (not "1080" or "264" of a release name)
                }
            }
            std::string out;
            for (char ch: s) {
                if (ch == '.' || ch == '_' || ch == '-' || ch == ' ') {
                    continue;
                }
                out += (char) ((ch >= 'A' && ch <= 'Z') ? ch - 'A' + 'a' : ch);
            }
            return out;
        };
        const std::string x = norm(a), y = norm(b);
        return !x.empty() && x.size() >= 8 && x == y;
    }

    Audio audio(const quality::Advertised &a, const std::string &language,
                const std::vector<std::string> *hlsAudioLanguages,
                const std::vector<std::string> *measuredAudioLanguages) {
        const std::string lang = tracks::normalizeLanguage(language);
        if (lang.empty() || lang == "mul") {
            return Audio::Unknown;
        }
        if (has(hlsAudioLanguages, lang) || has(measuredAudioLanguages, lang)) {
            return Audio::Confirmed;
        }
        if (std::find(a.languages.begin(), a.languages.end(), lang) != a.languages.end()) {
            return Audio::Advertised;
        }
        if (std::find(a.languages.begin(), a.languages.end(), "mul") != a.languages.end()) {
            return Audio::Inferred;
        }
        return Audio::Unknown;
    }

    Subtitles subtitles(const sources::StreamOption &option, const quality::Advertised &advertised,
                        const std::string &language, const std::vector<std::string> *hlsSubtitleLanguages,
                        const std::vector<std::string> *measuredSubtitleLanguages,
                        const TitleSubtitles *titleSubtitles) {
        const std::string lang = tracks::normalizeLanguage(language);
        if (lang.empty()) {
            return Subtitles::Unknown;
        }
        if (has(hlsSubtitleLanguages, lang) || has(measuredSubtitleLanguages, lang)) {
            return Subtitles::Confirmed;
        }
        for (const auto &s: option.subtitles) {
            if (tracks::normalizeLanguage(s.lang) == lang) {
                return Subtitles::ReleaseMatch;   // given with this very stream by its add-on
            }
        }
        if (titleSubtitles != nullptr) {
            for (const auto &r: titleSubtitles->releases) {
                if (tracks::normalizeLanguage(r.first) == lang
                    && (sameRelease(r.second, option.filename) || sameRelease(r.second, option.torrent.filename))) {
                    return Subtitles::ReleaseMatch;
                }
            }
        }
        if (has(&advertised.subtitleLanguages, lang)) {
            return Subtitles::Advertised;
        }
        if (titleSubtitles != nullptr && titleSubtitles->languages.count(lang) > 0) {
            return Subtitles::TitleOnly;
        }
        return Subtitles::Unknown;
    }

    double points(Audio audio, bool dubbed, Subtitles subtitles, bool subtitlesWanted, bool subtitlesAlways) {
        double p = 0;
        switch (audio) {
            case Audio::Confirmed: p += 10; break;
            case Audio::Advertised: p += dubbed ? 9 : 8; break;
            case Audio::Inferred: p += 3; break;
            default: break;
        }
        const bool audioKnown = audio == Audio::Confirmed || audio == Audio::Advertised;
        if (subtitlesWanted && (subtitlesAlways || !audioKnown)) {
            switch (subtitles) {
                case Subtitles::Confirmed: p += 4; break;
                case Subtitles::ReleaseMatch: p += 3; break;
                case Subtitles::Advertised: p += 2; break;
                default: break;
            }
        }
        return p;
    }

    const char *name(Audio audio) {
        switch (audio) {
            case Audio::Confirmed: return "confirmed";
            case Audio::Advertised: return "advertised";
            case Audio::Inferred: return "inferred";
            default: return "unknown";
        }
    }

    const char *name(Subtitles subtitles) {
        switch (subtitles) {
            case Subtitles::Confirmed: return "confirmed";
            case Subtitles::ReleaseMatch: return "release-match";
            case Subtitles::Advertised: return "advertised";
            case Subtitles::TitleOnly: return "title-only";
            default: return "unknown";
        }
    }
}

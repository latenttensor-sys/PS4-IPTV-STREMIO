// §9 (NEXT1): a source's own playback preferences (Sources > Options > Playback preferences).
//
// A side menu, one row per preference the source can use, each showing its value: "Like Settings (English)" while
// the source follows the global setting, the value itself when the source sets its own. A row opens the shared choice
// picker; its first choice is always "Like Settings", which removes the source's own value. The last row removes them
// all. Nothing is stored for a source that sets nothing (storage/settings_store.h, SourceOverrides).

#include <algorithm>

#include "../app/app.h"
#include "../app/screens.h"
#include "../i18n/i18n.h"
#include "../platform/log.h"
#include "../player/tracks.h"
#include "../storage/settings_store.h"
#include "common.h"

using i18n::tr;

namespace {

    enum class Row {
        Audio,
        Subtitles,
        SubtitleLanguage,
        StreamChoice,
        LiveFormat,
        Reset
    };

    // the languages offered: the common ones, those met in played files, and the values already in use
    std::vector<std::string> languageCodes(App &app, const SourceOverrides *o) {
        std::vector<std::string> codes;
        auto add = [&codes](const std::string &c) {
            const std::string n = tracks::normalizeLanguage(c);
            if (!n.empty() && std::find(codes.begin(), codes.end(), n) == codes.end()) {
                codes.push_back(n);
            }
        };
        for (const auto &c: tracks::commonLanguages()) add(c);
        for (const auto &c: app.session().seenLanguages) add(c);
        const Settings &g = app.settings().get();
        add(g.audioLanguage);
        add(g.subtitleLanguage);
        if (o != nullptr) {
            if (o->audioLanguage) add(*o->audioLanguage);
            if (o->subtitleLanguage) add(*o->subtitleLanguage);
        }
        return codes;
    }

    std::string audioText(const std::string &code) {
        return code.empty() ? tr("settings.audio_language.auto") : tracks::languageName(code);
    }

    std::string subtitleLanguageText(const std::string &code) {
        return code.empty() ? tr("settings.subtitle_language.same") : tracks::languageName(code);
    }

    std::string subtitleModeText(tracks::SubtitleMode m) {
        return tr(m == tracks::SubtitleMode::Off ? "common.off"
                  : m == tracks::SubtitleMode::Always ? "settings.subtitles.always" : "settings.subtitles.auto");
    }

    std::string preferenceText(quality::Preference p) {
        return tr(p == quality::Preference::Picture ? "settings.sources.picture"
                  : p == quality::Preference::Light ? "settings.sources.light" : "settings.sources.balanced");
    }

    std::string formatText(StreamFormat f) {
        return tr(f == StreamFormat::Ts ? "settings.stream_format.ts"
                  : f == StreamFormat::Hls ? "settings.stream_format.hls" : "settings.stream_format.auto");
    }

    std::string inherit(const std::string &globalValue) {
        return tr("source_prefs.inherit", {globalValue});
    }

    void save(App &app) {
        std::string err;
        if (!app.settings().save(&err)) {
            LOG_E("settings", "save failed: %s", err.c_str());
            app.toast(tr("settings.save_failed"), ToastKind::Error);
        }
    }

    // the overrides of a source, created when it sets its first value; removed when it no longer sets any
    SourceOverrides &overrides(App &app, const std::string &id) {
        return app.settings().get().sourceOverrides[id];
    }

    void tidy(App &app, const std::string &id) {
        auto &all = app.settings().get().sourceOverrides;
        auto it = all.find(id);
        if (it != all.end() && it->second.empty()) {
            all.erase(it);
        }
    }

    // one preference: the picker, "Like Settings" first; then the menu again
    template<typename T>
    void pick(App &app, const std::string &id, int menuRow, const std::string &title, const std::string &globalText,
              const std::vector<T> &values, const std::vector<std::string> &names, std::optional<T> SourceOverrides::*field) {
        const SourceOverrides *o = app.settings().get().overridesOf(id);
        int current = 0;
        if (o != nullptr && (o->*field)) {
            for (size_t i = 0; i < values.size(); i++) {
                if (values[i] == *(o->*field)) {
                    current = (int) i + 1;
                }
            }
        }
        std::vector<std::string> options = {inherit(globalText)};
        options.insert(options.end(), names.begin(), names.end());
        app.push(screens::makeChoicePicker(app, title, options, current, [&app, id, menuRow, values, field](int c) {
            if (c >= 0 && app.profiles().find(id) != nullptr) {
                SourceOverrides &w = overrides(app, id);
                if (c == 0) {
                    w.*field = std::nullopt;
                } else {
                    w.*field = values[(size_t) c - 1];
                }
                tidy(app, id);
                save(app);
                LOG_I("settings", "source %s: playback preference %d %s", id.c_str(), menuRow,
                      c == 0 ? "follows Settings" : "set");
            }
            screens::showSourcePreferences(app, id);
        }));
    }
}

namespace screens {

    bool hasSourcePreferences(const iptv::Profile &p) {
        // M3U playlists play their channels as the playlist gives them; helper add-ons are never opened
        return !p.isPlaylist() && !p.isHelperAddon();
    }

    std::string sourcePreferencesSummary(App &app, const iptv::Profile &p) {
        const SourceOverrides *o = app.settings().get().overridesOf(p.id);
        if (o == nullptr) {
            return tr("source_prefs.follows");
        }
        std::vector<std::string> parts;
        if (o->audioLanguage) parts.push_back(tr("source_prefs.audio_is", {audioText(*o->audioLanguage)}));
        if (o->subtitleMode) parts.push_back(tr("source_prefs.subtitles_are", {subtitleModeText(*o->subtitleMode)}));
        if (o->subtitleLanguage) {
            parts.push_back(tr("source_prefs.subtitle_language_is", {subtitleLanguageText(*o->subtitleLanguage)}));
        }
        if (o->sourcePreference) parts.push_back(tr("source_prefs.choice_is", {preferenceText(*o->sourcePreference)}));
        if (o->streamFormat) parts.push_back(tr("source_prefs.format_is", {formatText(*o->streamFormat)}));
        std::string out;
        for (const auto &part: parts) {
            out += (out.empty() ? "" : " \xC2\xB7 ") + part;   // one line: the details panel is short
        }
        return out;
    }

    void showSourcePreferences(App &app, const std::string &id) {
        const iptv::Profile *p = app.profiles().find(id);
        if (p == nullptr || !hasSourcePreferences(*p)) {
            return;
        }
        const Settings &g = app.settings().get();
        const SourceOverrides *o = g.overridesOf(id);
        std::vector<Row> rows = {Row::Audio, Row::Subtitles, Row::SubtitleLanguage};
        if (p->isAddon()) {
            rows.push_back(Row::StreamChoice);   // several streams per title: how they are ordered
        }
        if (p->type == iptv::SourceType::Xtream) {
            rows.push_back(Row::LiveFormat);     // the only Live TV source with a format choice (see the live player)
        }
        if (o != nullptr) {
            rows.push_back(Row::Reset);
        }
        std::vector<std::string> names, details;
        for (Row r: rows) {
            switch (r) {
                case Row::Audio:
                    names.push_back(tr("settings.audio_language"));
                    details.push_back(o && o->audioLanguage ? audioText(*o->audioLanguage) : inherit(audioText(g.audioLanguage)));
                    break;
                case Row::Subtitles:
                    names.push_back(tr("settings.subtitles"));
                    details.push_back(o && o->subtitleMode ? subtitleModeText(*o->subtitleMode)
                                                           : inherit(subtitleModeText(g.subtitleMode)));
                    break;
                case Row::SubtitleLanguage:
                    names.push_back(tr("settings.subtitle_language"));
                    details.push_back(o && o->subtitleLanguage ? subtitleLanguageText(*o->subtitleLanguage)
                                                               : inherit(subtitleLanguageText(g.subtitleLanguage)));
                    break;
                case Row::StreamChoice:
                    names.push_back(tr("settings.sources"));
                    details.push_back(o && o->sourcePreference ? preferenceText(*o->sourcePreference)
                                                               : inherit(preferenceText(g.sourcePreference)));
                    break;
                case Row::LiveFormat:
                    names.push_back(tr("settings.stream_format"));
                    details.push_back(o && o->streamFormat ? formatText(*o->streamFormat) : inherit(formatText(g.streamFormat)));
                    break;
                case Row::Reset:
                    names.push_back(tr("source_prefs.reset"));
                    details.push_back(tr("source_prefs.reset_detail"));
                    break;
            }
        }
        const std::string title = tr("source_prefs.title_of", {p->name});
        app.push(makeMenu(app, title, names, -1, [&app, id, rows](int c) {
            if (c < 0 || c >= (int) rows.size() || app.profiles().find(id) == nullptr) {
                return;
            }
            const Settings &g = app.settings().get();
            const std::vector<std::string> codes = languageCodes(app, g.overridesOf(id));
            std::vector<std::string> langNames;
            for (const auto &code: codes) langNames.push_back(tracks::languageName(code));
            switch (rows[(size_t) c]) {
                case Row::Audio: {
                    std::vector<std::string> values = {""};
                    values.insert(values.end(), codes.begin(), codes.end());
                    std::vector<std::string> n = {tr("settings.audio_language.auto")};
                    n.insert(n.end(), langNames.begin(), langNames.end());
                    pick<std::string>(app, id, c, tr("settings.audio_language"), audioText(g.audioLanguage), values, n,
                                      &SourceOverrides::audioLanguage);
                    break;
                }
                case Row::Subtitles:
                    pick<tracks::SubtitleMode>(app, id, c, tr("settings.subtitles"), subtitleModeText(g.subtitleMode),
                                               {tracks::SubtitleMode::Off, tracks::SubtitleMode::Auto,
                                                tracks::SubtitleMode::Always},
                                               {tr("common.off"), tr("settings.subtitles.auto"),
                                                tr("settings.subtitles.always")}, &SourceOverrides::subtitleMode);
                    break;
                case Row::SubtitleLanguage: {
                    std::vector<std::string> values = {""};
                    values.insert(values.end(), codes.begin(), codes.end());
                    std::vector<std::string> n = {tr("settings.subtitle_language.same")};
                    n.insert(n.end(), langNames.begin(), langNames.end());
                    pick<std::string>(app, id, c, tr("settings.subtitle_language"),
                                      subtitleLanguageText(g.subtitleLanguage), values, n,
                                      &SourceOverrides::subtitleLanguage);
                    break;
                }
                case Row::StreamChoice:
                    pick<quality::Preference>(app, id, c, tr("settings.sources"), preferenceText(g.sourcePreference),
                                              {quality::Preference::Balanced, quality::Preference::Picture,
                                               quality::Preference::Light},
                                              {tr("settings.sources.balanced"), tr("settings.sources.picture"),
                                               tr("settings.sources.light")}, &SourceOverrides::sourcePreference);
                    break;
                case Row::LiveFormat:
                    pick<StreamFormat>(app, id, c, tr("settings.stream_format"), formatText(g.streamFormat),
                                       {StreamFormat::Auto, StreamFormat::Ts, StreamFormat::Hls},
                                       {tr("settings.stream_format.auto"), tr("settings.stream_format.ts"),
                                        tr("settings.stream_format.hls")}, &SourceOverrides::streamFormat);
                    break;
                case Row::Reset:
                    app.settings().get().sourceOverrides.erase(id);
                    save(app);
                    LOG_I("settings", "source %s: every playback preference follows Settings", id.c_str());
                    if (const iptv::Profile *q = app.profiles().find(id)) {
                        app.toast(tr("source_prefs.reset_done", {q->name}), ToastKind::Success);
                    }
                    break;
            }
        }, details));
    }
}

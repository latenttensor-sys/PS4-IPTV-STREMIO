// Application UI localization (host-testable).
//
// Every user-facing text of the app comes from a table of stable keys ("home.live_tv", "download.pause")
// per UI language: strings_en.cpp (English, the default and the fallback), strings_tr.cpp (Türkçe) and, since the
// next cycle (§10), strings_es.cpp (Español), strings_fr.cpp (Français), strings_de.cpp (Deutsch), strings_pt.cpp
// (Português do Brasil) and strings_ru.cpp (Русский).
// Provider metadata (titles, channel names, categories, plots) is never translated.
//
//   i18n::tr("player.buffering")                    -> "Buffering…" / "Arabelleğe alınıyor…"
//   i18n::tr("download.size_of", {done, total})     -> "{0} of {1}" with the arguments substituted
//   i18n::count("home.channels", 573)               -> key "home.channels.one" / ".other", {0} = the number
//                                                      (Russian also ".few" / ".many": pluralForm)
//
// The UI language is global to the app (Settings > Language), never chosen from the account, provider or
// region. tr() may be called from any thread: the tables are immutable and the language is atomic.
// tests/host/test_i18n.cpp checks that both tables have the same keys and placeholders, that no text is
// blank, that every key used in src/ exists, and that screens do not bypass the tables.

#ifndef PS4IPTV_I18N_I18N_H
#define PS4IPTV_I18N_I18N_H

#include <initializer_list>
#include <string>
#include <vector>

namespace i18n {

    // the order of Settings > Language (stored by code, never by index)
    enum class Language {
        English,
        Turkish,
        Spanish,
        French,
        German,
        Portuguese,   // Brazilian Portuguese
        Russian,
        COUNT
    };

    // every UI language, in the order of Settings > Language
    const std::vector<Language> &languages();

    // the plural form of a count in a language (CLDR cardinal rules for integers): "one", "few", "many" or "other"
    const char *pluralForm(Language language, long long n);

    // the language's ISO 639-2 code for audio / subtitle tracks ("eng", "tur", "spa", "fra", "deu", "por", "rus": tracks::normalizeLanguage forms)
    const char *trackLanguage(Language language);

    struct Entry {
        const char *key;
        const char *text;
    };

    // the string tables (strings_en.cpp / strings_tr.cpp), in source order
    const std::vector<Entry> &table(Language language);

    void setLanguage(Language language);

    Language language();

    // settings.json value: "en", "tr", "es", "fr", "de", "pt", "ru"
    const char *code(Language language);

    // unknown or empty codes -> English (the default of every installation)
    Language fromCode(const std::string &code);

    // the language's own name for the Language setting: "English", "Türkçe", "Español"...
    const char *nativeName(Language language);

    // text of a key in the current language; English when the language lacks it; the key itself when no
    // table has it (logged once - the host tests make sure this never happens in a release)
    const std::string &tr(const char *key);

    // with {0}, {1} ... replaced by the arguments
    std::string tr(const char *key, std::initializer_list<std::string> args);

    // key + "." + pluralForm(language, n) ("one", "few", "many", "other"; a form the table lacks falls back to
    // ".other"); {0} is the number
    std::string count(const char *key, long long n);

    // {0} {1} substitution (exposed for tests)
    std::string substitute(const std::string &text, std::initializer_list<std::string> args);

    // lookup in a specific table ("" when absent)
    std::string lookup(Language language, const std::string &key);
}

#endif // PS4IPTV_I18N_I18N_H

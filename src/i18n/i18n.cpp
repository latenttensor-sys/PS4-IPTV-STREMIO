#include <atomic>
#include <mutex>
#include <set>
#include <unordered_map>

#include "i18n.h"
#include "../platform/log.h"

namespace i18n {

    // defined in strings_<code>.cpp
    extern const Entry STRINGS_EN[];
    extern const size_t STRINGS_EN_COUNT;
    extern const Entry STRINGS_TR[];
    extern const size_t STRINGS_TR_COUNT;
    extern const Entry STRINGS_ES[];
    extern const size_t STRINGS_ES_COUNT;
    extern const Entry STRINGS_FR[];
    extern const size_t STRINGS_FR_COUNT;
    extern const Entry STRINGS_DE[];
    extern const size_t STRINGS_DE_COUNT;
    extern const Entry STRINGS_PT[];
    extern const size_t STRINGS_PT_COUNT;
    extern const Entry STRINGS_RU[];
    extern const size_t STRINGS_RU_COUNT;

    namespace {
        struct LanguageInfo {
            Language language;
            const char *code;
            const char *name;
            const char *track;
        };

        // i18n-exempt-begin: language names in their own language and codes
        const LanguageInfo LANGUAGES[] = {
                {Language::English, "en", "English", "eng"},
                {Language::Turkish, "tr", "T\xC3\xBCrk\xC3\xA7" "e", "tur"},
                {Language::Spanish, "es", "Espa\xC3\xB1ol", "spa"},
                {Language::French, "fr", "Fran\xC3\xA7" "ais", "fra"},
                {Language::German, "de", "Deutsch", "deu"},
                {Language::Portuguese, "pt", "Portugu\xC3\xAAs (Brasil)", "por"},
                {Language::Russian, "ru", "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9", "rus"},
        };
        // i18n-exempt-end

        const LanguageInfo &info(Language l) {
            for (const auto &i: LANGUAGES) {
                if (i.language == l) {
                    return i;
                }
            }
            return LANGUAGES[0];
        }
    }

    namespace {
        std::atomic<int> g_language{(int) Language::English};

        struct Table {
            std::vector<Entry> entries;
            std::unordered_map<std::string, std::string> map;
        };

        Table build(const Entry *e, size_t n) {
            Table t;
            t.entries.assign(e, e + n);
            t.map.reserve(n);
            for (size_t i = 0; i < n; i++) {
                t.map.emplace(e[i].key, e[i].text);
            }
            return t;
        }

        const Table &tableOf(Language l) {
            static const Table en = build(STRINGS_EN, STRINGS_EN_COUNT);
            static const Table tr = build(STRINGS_TR, STRINGS_TR_COUNT);
            static const Table es = build(STRINGS_ES, STRINGS_ES_COUNT);
            static const Table fr = build(STRINGS_FR, STRINGS_FR_COUNT);
            static const Table de = build(STRINGS_DE, STRINGS_DE_COUNT);
            static const Table pt = build(STRINGS_PT, STRINGS_PT_COUNT);
            static const Table ru = build(STRINGS_RU, STRINGS_RU_COUNT);
            switch (l) {
                case Language::Turkish: return tr;
                case Language::Spanish: return es;
                case Language::French: return fr;
                case Language::German: return de;
                case Language::Portuguese: return pt;
                case Language::Russian: return ru;
                default: return en;
            }
        }

        // keys missing from every table: kept alive so tr() can return a reference
        std::mutex g_missingMutex;
        std::set<std::string> g_missing;
    }

    const std::vector<Entry> &table(Language l) {
        return tableOf(l).entries;
    }

    void setLanguage(Language l) {
        g_language.store((int) l);
    }

    Language language() {
        return (Language) g_language.load();
    }

    const std::vector<Language> &languages() {
        static const std::vector<Language> all = [] {
            std::vector<Language> v;
            for (const auto &i: LANGUAGES) {
                v.push_back(i.language);
            }
            return v;
        }();
        return all;
    }

    const char *code(Language l) {
        return info(l).code;
    }

    Language fromCode(const std::string &c) {
        for (const auto &i: LANGUAGES) {
            if (c == i.code) {
                return i.language;
            }
        }
        return Language::English;
    }

    const char *nativeName(Language l) {
        return info(l).name;
    }

    const char *trackLanguage(Language l) {
        return info(l).track;
    }

    const char *pluralForm(Language l, long long n) {
        const long long a = n < 0 ? -n : n;
        switch (l) {
            case Language::French:
            case Language::Portuguese:
                return a <= 1 ? "one" : "other";   // CLDR fr / pt: 0 and 1 are singular
            case Language::Russian: {
                const long long m10 = a % 10, m100 = a % 100;
                if (m10 == 1 && m100 != 11) return "one";
                if (m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14)) return "few";
                return "many";
            }
            default:
                return a == 1 ? "one" : "other";
        }
    }

    const std::string &tr(const char *key) {
        const Table &t = tableOf(language());
        auto it = t.map.find(key);
        if (it != t.map.end()) {
            return it->second;
        }
        const Table &en = tableOf(Language::English);
        it = en.map.find(key);
        if (it != en.map.end()) {
            return it->second;
        }
        std::lock_guard<std::mutex> lock(g_missingMutex);
        auto ins = g_missing.insert(key);
        if (ins.second) {
            LOG_E("i18n", "missing localization key '%s'", key);
        }
        return *ins.first;
    }

    std::string substitute(const std::string &text, std::initializer_list<std::string> args) {
        std::string out;
        out.reserve(text.size() + 16);
        for (size_t i = 0; i < text.size(); i++) {
            if (text[i] == '{' && i + 2 < text.size() && text[i + 1] >= '0' && text[i + 1] <= '9' && text[i + 2] == '}') {
                size_t n = (size_t) (text[i + 1] - '0');
                if (n < args.size()) {
                    out += *(args.begin() + n);
                }
                i += 2;
                continue;
            }
            out += text[i];
        }
        return out;
    }

    std::string tr(const char *key, std::initializer_list<std::string> args) {
        return substitute(tr(key), args);
    }

    std::string count(const char *key, long long n) {
        std::string k = std::string(key) + "." + pluralForm(language(), n);
        if (tableOf(language()).map.find(k) == tableOf(language()).map.end()) {
            k = std::string(key) + (std::string(pluralForm(language(), n)) == "one" ? ".one" : ".other");
        }
        return substitute(tr(k.c_str()), {std::to_string(n)});
    }

    std::string lookup(Language l, const std::string &key) {
        const Table &t = tableOf(l);
        auto it = t.map.find(key);
        return it == t.map.end() ? std::string() : it->second;
    }
}

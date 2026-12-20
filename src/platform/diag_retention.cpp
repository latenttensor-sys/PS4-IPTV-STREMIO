#include "diag_retention.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cstdio>
#include <vector>

#include "fs.h"

namespace diagkeep {

    namespace {

        bool startsWith(const std::string &s, const char *p) { return s.compare(0, std::char_traits<char>::length(p), p) == 0; }

        bool endsWith(const std::string &s, const char *p) {
            const size_t n = std::char_traits<char>::length(p);
            return s.size() >= n && s.compare(s.size() - n, n, p) == 0;
        }

        void remove(const std::string &path, int64_t size, Result &r) {
            if (fs::removeFile(path)) {
                r.removed++;
                r.bytes += size;
            } else {
                r.failed++;
            }
        }

        // files of one kind in a folder: those of another build go; of this build only the newest `keep` (their names
        // count up, so the largest names are the newest)
        void sweep(const std::string &dir, bool (*kind)(const std::string &), const std::string &mine, int keep,
                   Result &r) {
            std::vector<fs::Entry> own;
            for (const fs::Entry &e: fs::listDir(dir)) {
                if (e.dir || !kind(e.name)) continue;
                if (e.name.find(mine) == std::string::npos) {
                    remove(dir + e.name, e.size, r);
                } else {
                    own.push_back(e);
                }
            }
            std::sort(own.begin(), own.end(), [](const fs::Entry &a, const fs::Entry &b) { return a.name > b.name; });
            for (size_t i = (size_t) std::max(0, keep); i < own.size(); i++) {
                remove(dir + own[i].name, own[i].size, r);
            }
        }

        bool isTrace(const std::string &n) { return startsWith(n, "V7-Player-") && n.find("-lifecycle-run") != std::string::npos && endsWith(n, ".bin"); }

        bool isDecoderLog(const std::string &n) { return startsWith(n, "V7-HWDIAG-") && n.find(".log") != std::string::npos; }

        bool isResult(const std::string &n) {
            return (startsWith(n, "console-") && (endsWith(n, "-journal.txt") || endsWith(n, "-journal.txt.bak")))
                   || (startsWith(n, "V7-") && (endsWith(n, "-results.txt") || endsWith(n, ".zip")));
        }
    }

    namespace {
        bool moveTo(const std::string &from, const std::string &to) {
            return std::rename(from.c_str(), to.c_str()) == 0;
        }

        // NG17-FIX3: the build before keeps its last evidence (how its last runs ended) across the update
        // NEXT4 §10: a folder name under <data>/logs/history/ not used yet ("" if none could be found)
        std::string freeHistoryName(const std::string &history, const std::string &base) {
            for (int n = 1; n < 1000; n++) {
                const std::string name = base + (n == 1 ? std::string() : "-" + std::to_string(n));
                if (!fs::exists(history + name)) return name;
            }
            return "";
        }

        void archivePrevious(const std::string &dataDir, const std::string &before, const std::string &build, Result &r) {
            const std::string logs = dataDir + "logs/", keep = logs + PREVIOUS_DIR;
            // NEXT4 §10: the archive of the build before that one is no longer deleted: the whole folder moves to
            // logs/history/<its build>/ (one rename; nothing is replaced). Only if that fails do its files stay where
            // they are and the new archive goes in beside them (a file of the same name is then not replaced either).
            bool cleared = true;
            if (fs::exists(keep)) {
                std::string was;
                fs::readFile(keep + "BUILD.txt", was, 256);
                while (!was.empty() && (was.back() == '\n' || was.back() == '\r')) was.pop_back();
                bool safe = !was.empty();
                for (char c: was) safe = safe && (std::isalnum((unsigned char) c) || c == '-' || c == '_' || c == '.');
                const std::string history = logs + HISTORY_DIR;
                fs::ensureDir(history);
                const std::string name = freeHistoryName(history, safe ? was : std::string("unknown-build"));
                cleared = !name.empty() && moveTo(logs + std::string(PREVIOUS_DIR).substr(0, std::strlen(PREVIOUS_DIR) - 1),
                                                  history + name);
                if (cleared) r.retired++;
            }
            fs::ensureDir(keep);
            auto into = [&](const std::string &from, const std::string &name) {
                return (cleared || !fs::exists(keep + name)) && moveTo(from, keep + name);
            };
            for (const char *name: {"log.txt", "log.prev.txt", "log.hwdec-crash.txt"}) {
                if (fs::exists(logs + name) && into(logs + name, name)) r.archived++;
            }
            auto newest = [&](const std::string &dir, bool (*kind)(const std::string &), const std::string &mine, int n) {
                std::vector<std::string> names;
                for (const fs::Entry &e: fs::listDir(dir)) {
                    if (!e.dir && kind(e.name) && (mine.empty() || e.name.find(mine) != std::string::npos)
                        && e.name.find("-" + build + "-") == std::string::npos) names.push_back(e.name);
                }
                std::sort(names.rbegin(), names.rend());
                for (size_t i = 0; i < names.size() && (int) i < n; i++) {
                    if (into(dir + names[i], names[i])) r.archived++;
                }
            };
            newest(logs, isTrace, before.empty() ? "" : "-" + before + "-lifecycle-run", PREVIOUS_RUNS);
            newest(dataDir + "hwdec/", isDecoderLog, before.empty() ? "" : "-" + before + "-run", 2);
            for (const fs::Entry &e: fs::listDir(dataDir)) {
                if (e.dir || e.name.find("-" + build + "-") != std::string::npos) continue;
                if (endsWith(e.name, ".zip") && startsWith(e.name, "V7-")) {   // an earlier build's report: kept
                    fs::ensureDir(dataDir + "reports/");
                    if (!fs::exists(dataDir + "reports/" + e.name) && moveTo(dataDir + e.name, dataDir + "reports/" + e.name)) {
                        r.archived++;
                    }
                } else if (!before.empty() && e.name.find(before) != std::string::npos && isResult(e.name)) {
                    if (into(dataDir + e.name, e.name)) r.archived++;
                }
            }
            fs::writeFileReplace(keep + "BUILD.txt", (before.empty() ? std::string("unknown") : before) + "\n");
        }
    }

    Result keepOnly(const std::string &dataDir, const std::string &build, int newestRuns) {
        Result r;
        if (build.empty()) {
            return r;
        }
        const std::string logs = dataDir + "logs/", marker = logs + "BUILD.txt";
        std::string before;
        fs::readFile(marker, before, 256);
        while (!before.empty() && (before.back() == '\n' || before.back() == '\r')) before.pop_back();
        r.buildChanged = before != build;
        if (r.buildChanged) {
            archivePrevious(dataDir, before, build, r);
            for (const char *name: {"log.txt", "log.prev.txt", "log.hwdec-crash.txt"}) {
                const std::string path = logs + name;
                for (const fs::Entry &e: fs::listDir(logs)) {
                    if (!e.dir && e.name == name) remove(path, e.size, r);
                }
            }
        }
        sweep(logs, isTrace, "-" + build + "-lifecycle-run", newestRuns, r);
        sweep(dataDir + "hwdec/", isDecoderLog, "-" + build + "-run", newestRuns, r);
        // results of this build stay (one journal, one results file, the report). NEXT4 §10: the others are no longer
        // deleted ("Do not automatically delete historical reports"): they move to <data>/reports/history/ (never
        // replacing a file there; one that cannot move stays where it is)
        for (const fs::Entry &e: fs::listDir(dataDir)) {
            if (e.dir || !isResult(e.name) || e.name.find(build) != std::string::npos) continue;
            const std::string history = dataDir + "reports/history/";
            fs::ensureDir(dataDir + "reports/");
            fs::ensureDir(history);
            if (!fs::exists(history + e.name) && moveTo(dataDir + e.name, history + e.name)) {
                r.retired++;
            } else {
                r.failed++;
            }
        }
        if (r.buildChanged) {
            fs::ensureDir(logs);
            fs::writeFileReplace(marker, build + "\n");
        }
        return r;
    }
}

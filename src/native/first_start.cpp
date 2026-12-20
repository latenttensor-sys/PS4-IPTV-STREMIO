// SPDX-License-Identifier: GPL-3.0-only
#include "first_start.h"

#include <algorithm>

#include "../platform/fs.h"

namespace native::firststart {

    namespace {
        constexpr size_t LARGEST = 32u << 20;

        // the stores' own files: no logs, no reports, no caches, no downloads
        constexpr const char *FILES[] = {
                "profiles.mediaservers.json", "profiles.stalker.json", "favorites.json", "history.json", "local-resume.json",
                "stream_choices.json", "network_shares.json", "profiles.json", "settings.json"};
        constexpr const char *FOLDERS[] = {"stremio", "playlists"};

        // a source that is a playlist file names it with its folder (m3u::LOCAL_PLAYLIST_DIR): the copy's is here now
        void moved(std::string &text, const std::string &from, const std::string &to) {
            for (size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) {
                text.replace(at, from.size(), to);
            }
        }

        void copy(const std::string &from, const std::string &to, Result &r, const std::string &oldFolder = "", const std::string &newFolder = "") {
            std::string bytes;
            if (!fs::exists(from)) {
                return;
            }
            std::string error;
            if (!fs::readFile(from, bytes, LARGEST, &error)) {
                r.failed++;
                return;
            }
            if (!oldFolder.empty()) {
                moved(bytes, oldFolder, newFolder);
            }
            if (!fs::writeFileReplace(to, bytes, &error)) {
                r.failed++;
                return;
            }
            r.copied++;
        }
    }

    Result import(const std::string &from, const std::string &to) {
        Result r;
        if (from.empty() || to.empty() || from == to || !fs::isDir(from) || fs::exists(fs::join(to, "settings.json"))
            || fs::exists(fs::join(to, "profiles.json"))) {
            return r;
        }
        r.tried = true;
        if (!fs::ensureDir(to)) {
            r.failed++;
            return r;
        }
        for (const char *folder: FOLDERS) {
            const std::string source = fs::join(from, folder);
            if (!fs::isDir(source)) {
                continue;
            }
            const std::string target = fs::join(to, folder);
            if (!fs::ensureDir(target)) {
                r.failed++;
                continue;
            }
            for (const fs::Entry &e: fs::listDir(source)) {
                if (!e.dir && e.size <= (int64_t) LARGEST) {
                    copy(fs::join(source, e.name), fs::join(target, e.name), r);
                }
            }
        }
        for (const char *name: FILES) {   // last: they are what says that the copy was made
            copy(fs::join(from, name), fs::join(to, name), r, fs::join(from, "playlists/"), fs::join(to, "playlists/"));
        }
        return r;
    }
}

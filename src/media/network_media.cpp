// SPDX-License-Identifier: GPL-3.0-or-later
#include "network_media.h"

#include <cstdio>

#include "../platform/fs.h"
#include "../player/subtitle_files.h"
#include "../smb/smb_reader.h"

namespace netmedia {

    Browser::Browser(smb::Server server) : srv(std::move(server)) {}

    void Browser::close() {
        std::lock_guard<std::mutex> l(mutex);
        conn.close();
        connectedShare.clear();
    }

    smb::Result Browser::ensure(const std::string &share, const std::atomic<bool> *cancel) {
        if (conn.connected() && connectedShare == share) {
            return {};
        }
        connectedShare.clear();
        smb::Result r = conn.open(srv, share, cancel);
        if (r.ok()) {
            connectedShare = share;
        }
        return r;
    }

    smb::Result Browser::shares(std::vector<smb::ShareInfo> &out, const std::atomic<bool> *cancel) {
        std::lock_guard<std::mutex> l(mutex);
        smb::Result r;
        for (int attempt = 0; attempt < 2; attempt++) {
            r = ensure("IPC$", cancel);   // i18n-exempt: the protocol's share
            if (r.ok()) {
                r = conn.shares(out, cancel);
            }
            if (r.ok() || !smb::transient(r.error)) {
                break;
            }
            conn.close();   // the connection was gone (idle): once more with a new one
            connectedShare.clear();
        }
        return r;
    }

    smb::Result Browser::list(const std::string &share, const std::string &folder, const localmedia::Formats &formats,
                              localmedia::Listing &out, std::vector<std::string> *fileNames,
                              const std::atomic<bool> *cancel) {
        std::lock_guard<std::mutex> l(mutex);
        out = localmedia::Listing();
        if (fileNames != nullptr) {
            fileNames->clear();
        }
        std::string clean;
        if (!smb::validShare(share) || !smb::normalizePath(folder, clean)) {
            return {smb::Error::NotFound, "refused path"};
        }
        std::vector<smb::DirEntry> entries;
        bool truncated = false;
        smb::Result r;
        for (int attempt = 0; attempt < 2; attempt++) {
            r = ensure(share, cancel);
            if (r.ok()) {
                r = conn.list(clean, entries, truncated, cancel);
            }
            if (r.ok() || !smb::transient(r.error)) {
                break;
            }
            conn.close();
            connectedShare.clear();
        }
        if (!r.ok()) {
            return r;
        }
        std::vector<localmedia::Entry> raw;
        raw.reserve(entries.size());
        int unsafe = 0;
        for (const auto &e: entries) {
            if (!smb::safeName(e.name)) {
                unsafe++;
                continue;
            }
            if (fileNames != nullptr && !e.directory) {
                fileNames->push_back(e.name);
            }
            localmedia::Entry x;
            x.name = e.name;
            x.path = smb::join(clean, e.name);
            x.directory = e.directory;
            x.size = e.size;
            raw.push_back(std::move(x));
        }
        const size_t before = raw.size();
        out.entries = localmedia::prepare(std::move(raw), formats);
        out.skipped = unsafe + (int) (before - out.entries.size());
        out.truncated = truncated;
        if (out.entries.size() > localmedia::MAX_ENTRIES) {
            out.entries.resize(localmedia::MAX_ENTRIES);
            out.truncated = true;
        }
        out.ok = true;
        return {};
    }

    Browser::Prepared Browser::prepare(const std::string &share, const std::string &path,
                                       const std::vector<std::string> &folderNames, const std::string &cacheDir,
                                       const std::atomic<bool> *cancel) {
        Prepared p;
        std::string clean;
        if (!smb::validShare(share) || !smb::normalizePath(path, clean) || clean.empty()) {
            p.result = {smb::Error::NotFound, "refused path"};
            return p;
        }
        const size_t slash = clean.rfind('/');
        const std::string name = slash == std::string::npos ? clean : clean.substr(slash + 1);
        const std::string folder = smb::parent(clean);
        // the resume identity: the same samples as localmedia::resumeId reads from a drive
        {
            smb::Reader reader(srv, share, clean);
            p.result = reader.open(cancel);
            if (!p.result.ok()) {
                return p;
            }
            p.size = reader.size();
            auto sample = [&reader, cancel](int64_t at, size_t n, std::string &out) {
                out.assign(n, '\0');
                size_t got = 0;
                while (got < n) {
                    const int64_t r = reader.read(at + (int64_t) got, &out[got], (int64_t) (n - got), cancel);
                    if (r <= 0) {
                        break;
                    }
                    got += (size_t) r;
                }
                out.resize(got);
                return got == n;
            };
            std::string head, middle;
            const size_t n = (size_t) std::min<int64_t>(p.size, (int64_t) localmedia::RESUME_SAMPLE_BYTES);
            bool ok = p.size > 0 && sample(0, n, head);
            if (ok && p.size > 2 * (int64_t) localmedia::RESUME_SAMPLE_BYTES) {
                ok = sample(p.size / 2, localmedia::RESUME_SAMPLE_BYTES, middle);
            }
            if (ok) {
                p.resumeId = localmedia::resumeIdOf(name, p.size, head, middle);
            }
        }
        if (cacheDir.empty()) {
            return p;
        }
        // one film's copies at a time: the folder is emptied first, also for a film without subtitle files (no growth
        // across films, nothing of the film before kept)
        fs::ensureDir(cacheDir);
        for (const fs::Entry &e: fs::listDir(cacheDir)) {
            if (!e.dir) {
                fs::removeFile(fs::join(cacheDir, e.name));
            }
        }
        // the subtitle files next to it
        const std::vector<subfiles::Sidecar> found = subfiles::match(name, folderNames);
        if (found.empty()) {
            return p;
        }
        std::lock_guard<std::mutex> l(mutex);
        size_t total = 0;
        for (const subfiles::Sidecar &s: found) {
            std::vector<std::string> files = {s.name};
            const std::string ext = localmedia::extensionOf(s.name);
            if (ext == "idx") {   // i18n-exempt: an extension (a VobSub pair: its .sub holds the pictures)
                files.push_back(s.name.substr(0, s.name.size() - 3) + "sub");   // i18n-exempt
            }
            for (const std::string &f: files) {
                if (!smb::safeName(f) || total >= MAX_SUBTITLES_TOTAL) {
                    continue;
                }
                std::string text;
                smb::Result r = ensure(share, cancel);
                if (r.ok()) {
                    r = conn.readSmall(smb::join(folder, f), MAX_SUBTITLE_BYTES, text, cancel);
                }
                if (!r.ok() || text.empty() || total + text.size() > MAX_SUBTITLES_TOTAL) {
                    continue;   // missing, too large or unreadable: that subtitle is not offered
                }
                if (fs::writeFileAtomic(fs::join(cacheDir, f), text)) {
                    total += text.size();
                    p.subtitles += f == s.name;
                }
            }
        }
        if (p.subtitles > 0) {
            p.sidecarDir = cacheDir;
        }
        return p;
    }

}

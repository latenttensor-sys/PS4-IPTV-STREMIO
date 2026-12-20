// SPDX-License-Identifier: GPL-3.0-or-later
#include "mpv_bridge.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>

#include <mpv/client.h>
#include <mpv/stream_cb.h>

#include "smb_reader.h"
#include "../platform/log.h"

namespace smb {
    namespace bridge {

        namespace {
            struct Entry {
                int id;
                Server server;
                std::string share, path;
            };

            constexpr size_t KEEP = 64;
            std::mutex g_mutex;
            std::deque<Entry> g_files;
            int g_next = 1;

            struct Cookie {
                std::unique_ptr<Reader> reader;
                int64_t pos = 0;
                std::atomic<bool> cancel{false};
                int id = 0;
            };

            int64_t readFn(void *cookie, char *buf, uint64_t nbytes) {
                auto *c = static_cast<Cookie *>(cookie);
                const int64_t n = c->reader->read(c->pos, buf, (int64_t) std::min<uint64_t>(nbytes, MAX_CHUNK), &c->cancel);
                if (n > 0) {
                    c->pos += n;
                    return n;
                }
                if (n < 0 && !c->cancel.load()) {
                    const Result r = c->reader->lastError();
                    LOG_W("smb", "player: file %d: read failed at %lld: %s (%s)", c->id, (long long) c->pos,
                          errorName(r.error), r.detail.c_str());
                }
                return n == 0 ? 0 : -1;   // 0: the end; -1: failed or cancelled (mpv stops reading)
            }

            int64_t seekFn(void *cookie, int64_t offset) {
                auto *c = static_cast<Cookie *>(cookie);
                const int64_t size = c->reader->size();
                if (offset < 0 || (size >= 0 && offset > size)) {
                    return MPV_ERROR_GENERIC;
                }
                c->pos = offset;
                return offset;
            }

            int64_t sizeFn(void *cookie) {
                const int64_t size = static_cast<Cookie *>(cookie)->reader->size();
                return size >= 0 ? size : (int64_t) MPV_ERROR_UNSUPPORTED;
            }

            void closeFn(void *cookie) {
                auto *c = static_cast<Cookie *>(cookie);
                const ReaderStats s = c->reader->stats();
                LOG_I("smb", "player: file %d closed: %s, %lld MB read in %lld requests of %u KB (%lld waited, %lld "
                             "ready), at most %d in flight, %d reconnection(s)", c->id, s.dialect.c_str(),
                      (long long) (s.bytes >> 20), (long long) s.requests, s.chunk >> 10, (long long) s.waits,
                      (long long) s.hits, s.maxInFlight, s.reconnects);
                delete c;
            }

            void cancelFn(void *cookie) {
                static_cast<Cookie *>(cookie)->cancel = true;
            }

            int openFn(void *, char *uri, mpv_stream_cb_info *info) {
                const int id = idOf(uri != nullptr ? uri : "");
                Entry e;
                bool found = false;
                {
                    std::lock_guard<std::mutex> l(g_mutex);
                    for (const Entry &f: g_files) {
                        if (f.id == id) {
                            e = f;
                            found = true;
                        }
                    }
                }
                if (!found) {
                    LOG_W("smb", "player: file %d is not known", id);
                    return MPV_ERROR_LOADING_FAILED;
                }
                auto *c = new Cookie();
                c->id = id;
                c->reader.reset(new Reader(e.server, e.share, e.path));
                const Result r = c->reader->open(&c->cancel);
                if (!r.ok()) {
                    LOG_W("smb", "player: file %d could not be opened: %s (%s)", id, errorName(r.error), r.detail.c_str());
                    delete c;
                    return MPV_ERROR_LOADING_FAILED;
                }
                LOG_I("smb", "player: file %d open: %s, %lld bytes", id, c->reader->stats().dialect.c_str(),
                      (long long) c->reader->size());
                info->cookie = c;
                info->read_fn = readFn;
                info->seek_fn = seekFn;
                info->size_fn = sizeFn;
                info->close_fn = closeFn;
                info->cancel_fn = cancelFn;
                return 0;
            }
        }

        std::string registerFile(const Server &server, const std::string &share, const std::string &path) {
            std::lock_guard<std::mutex> l(g_mutex);
            for (const Entry &f: g_files) {
                if (f.server.id == server.id && f.server.host == server.host && f.server.port == server.port
                    && f.server.user == server.user && f.server.password == server.password
                    && f.server.domain == server.domain && f.share == share && f.path == path) {
                    return std::string(SCHEME) + "://" + std::to_string(f.id);
                }
            }
            const int id = g_next++;
            g_files.push_back({id, server, share, path});
            while (g_files.size() > KEEP) {
                g_files.pop_front();
            }
            return std::string(SCHEME) + "://" + std::to_string(id);
        }

        bool install(mpv_handle *handle) {
            if (handle == nullptr) {
                return false;
            }
            const int r = mpv_stream_cb_add_ro(handle, SCHEME, nullptr, openFn);
            if (r < 0) {
                LOG_W("smb", "player: protocol not registered: %s", mpv_error_string(r));
                return false;
            }
            return true;
        }

        int idOf(const std::string &address) {
            const std::string prefix = std::string(SCHEME) + "://";
            if (address.compare(0, prefix.size(), prefix) != 0 || address.size() == prefix.size()
                || address.size() > prefix.size() + 9) {
                return -1;
            }
            int id = 0;
            for (size_t i = prefix.size(); i < address.size(); i++) {
                if (address[i] < '0' || address[i] > '9') {
                    return -1;
                }
                id = id * 10 + (address[i] - '0');
            }
            return id;
        }

        bool isAddress(const std::string &address) {
            return idOf(address) >= 0;
        }
    }
}

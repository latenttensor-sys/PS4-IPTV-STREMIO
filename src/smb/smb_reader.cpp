// SPDX-License-Identifier: GPL-3.0-or-later
#include "smb_reader.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <thread>

#include <smb2/smb2.h>
#include <smb2/libsmb2.h>

#include "../platform/clock.h"

namespace smb {

    struct Reader::Chunk {
        int64_t index = 0;
        std::vector<uint8_t> data;
        bool done = false;
        int status = 0;        // bytes read, or a negative errno
    };

    namespace {
        // one pread in flight: owns a reference to its chunk until libsmb2 answers (or shuts the context down)
        struct Pending {
            std::shared_ptr<void> keep;
            Reader *owner;
            void *chunk;
        };

        struct OpenWait {
            bool done = false;
            int status = 0;
            void *data = nullptr;
        };

        void onOpen(struct smb2_context *, int status, void *command_data, void *private_data) {
            auto *w = static_cast<OpenWait *>(private_data);
            w->status = status;
            w->data = command_data;
            w->done = true;
        }
    }

    Reader::Reader(Server s, std::string sh, std::string p) : server(std::move(s)), share(std::move(sh)), path(std::move(p)) {}

    Reader::~Reader() {
        close();
    }

    int64_t Reader::size() const {
        std::lock_guard<std::mutex> l(mutex);
        return fileSize;
    }

    ReaderStats Reader::stats() const {
        std::lock_guard<std::mutex> l(mutex);
        return st;
    }

    Result Reader::lastError() const {
        std::lock_guard<std::mutex> l(mutex);
        return last;
    }

    size_t Reader::chunksHeld() const {
        std::lock_guard<std::mutex> l(mutex);
        return chunks.size() + orphans.size();
    }

    void Reader::setMaxAhead(int n) {
        std::lock_guard<std::mutex> l(mutex);
        maxAhead = std::max(0, std::min(n, 16));
    }

    int Reader::inFlight() const {
        int n = 0;
        for (const auto &c: chunks) {
            n += !c.second->done;
        }
        for (const auto &c: orphans) {
            n += !c->done;
        }
        return n;
    }

    void Reader::dropAll() {
        // the connection is gone (closed below or already): every pending answer came as SMB2_STATUS_SHUTDOWN
        chunks.clear();
        orphans.clear();
        fh = nullptr;   // freed with the context
    }

    void Reader::close() {
        std::lock_guard<std::mutex> l(mutex);
        conn.close();
        dropAll();
    }

    Result Reader::connectAndOpen(const std::atomic<bool> *cancel, double seconds) {
        conn.close();
        dropAll();
        Result r = conn.open(server, share, cancel, seconds);
        if (!r.ok()) {
            return r;
        }
        OpenWait w;
        int rc = smb2_open_async(conn.context(), path.c_str(), O_RDONLY, onOpen, &w);
        if (rc < 0) {
            r = conn.failure(rc, Step::Open);
            conn.close();
            return r;
        }
        r = conn.pump([&w]() { return w.done; }, cancel, REQUEST_SECONDS, Step::Open);
        if (!r.ok()) {
            return r;
        }
        if (w.status < 0 || w.data == nullptr) {
            r = conn.failure(w.status < 0 ? w.status : -EPROTO, Step::Open);
            conn.close();
            return r;
        }
        fh = static_cast<smb2fh *>(w.data);
        smb2_stat_64 s{};
        OpenWait sw;
        rc = smb2_fstat_async(conn.context(), fh, &s, onOpen, &sw);
        if (rc < 0) {
            r = conn.failure(rc, Step::Open);
            conn.close();
            dropAll();
            return r;
        }
        r = conn.pump([&sw]() { return sw.done; }, cancel, REQUEST_SECONDS, Step::Open);
        if (!r.ok()) {
            dropAll();
            return r;
        }
        if (sw.status < 0) {
            r = conn.failure(sw.status, Step::Open);
            conn.close();
            dropAll();
            return r;
        }
        if (s.smb2_type == SMB2_TYPE_DIRECTORY) {
            conn.close();
            dropAll();
            return {Error::NotFound, "a folder, not a file"};
        }
        if (fileSize >= 0 && (int64_t) s.smb2_size != fileSize) {
            // the file changed while it played (another copy written over it): the positions would not match
            conn.close();
            dropAll();
            return {Error::NotFound, "the file changed on the server"};
        }
        fileSize = (int64_t) s.smb2_size;
        everOpened = true;
        chunkSize = std::max<uint32_t>(64u << 10, std::min<uint32_t>(conn.maxRead(), MAX_CHUNK));
        st.chunk = chunkSize;
        st.dialect = conn.dialect();
        return {};
    }

    Result Reader::open(const std::atomic<bool> *cancel) {
        std::lock_guard<std::mutex> l(mutex);
        last = connectAndOpen(cancel);
        return last;
    }

    void Reader::request(int64_t index) {
        if (fh == nullptr || chunks.count(index) || index < 0 || index * (int64_t) chunkSize >= fileSize) {
            return;
        }
        auto c = std::make_shared<Chunk>();
        c->index = index;
        const int64_t offset = index * (int64_t) chunkSize;
        const uint32_t want = (uint32_t) std::min<int64_t>(chunkSize, fileSize - offset);
        c->data.resize(want);
        auto *p = new Pending{c, this, c.get()};
        int rc = smb2_pread_async(conn.context(), fh, c->data.data(), want, (uint64_t) offset,
                                  [](struct smb2_context *, int status, void *, void *data) {
                                      auto *pd = static_cast<Pending *>(data);
                                      auto *ch = static_cast<Chunk *>(pd->chunk);
                                      ch->status = status;
                                      ch->done = true;
                                      delete pd;
                                  }, p);
        if (rc < 0) {
            delete p;
            c->done = true;
            c->status = rc;
        }
        chunks[index] = c;
        st.requests++;
        st.maxInFlight = std::max(st.maxInFlight, inFlight());
    }

    void Reader::trim(int64_t index, int keepAhead) {
        for (auto it = chunks.begin(); it != chunks.end();) {
            if (it->first < index - 1 || it->first > index + keepAhead) {
                if (!it->second->done) {
                    orphans.push_back(it->second);   // its answer still has to arrive into it
                }
                it = chunks.erase(it);
            } else {
                ++it;
            }
        }
        orphans.erase(std::remove_if(orphans.begin(), orphans.end(), [](const std::shared_ptr<Chunk> &c) { return c->done; }),
                      orphans.end());
    }

    int64_t Reader::read(int64_t pos, char *buf, int64_t n, const std::atomic<bool> *cancel) {
        std::lock_guard<std::mutex> l(mutex);
        if (pos < 0 || n <= 0) {
            return 0;
        }
        double failingSince = -1;
        for (;;) {
            if (cancel != nullptr && cancel->load()) {
                last = {Error::Cancelled, "cancelled"};
                return -1;
            }
            if (fh == nullptr || !conn.connected()) {
                // a connection attempt never runs past the reconnection time
                const double left = failingSince < 0 ? REQUEST_SECONDS + 3
                                                     : RECONNECT_SECONDS - (clockx::monotonic() - failingSince);
                if (left < 1) {
                    return -1;   // `last` says why the connection went
                }
                const double tried = clockx::monotonic();
                Result r = connectAndOpen(cancel, std::min<double>(REQUEST_SECONDS + 3, left));
                if (!r.ok()) {
                    last = r;
                    // a server that served this file before cannot be an SMB1-only one: a connection closed at the
                    // negotiation is the server still starting up (a NAS restarting), worth another attempt
                    if (!transient(r.error) && !(r.error == Error::Protocol && everOpened)) {
                        return -1;
                    }
                    const double t = clockx::monotonic();
                    if (failingSince < 0) {
                        failingSince = tried;   // the attempt's own wait counts
                    }
                    if (t - failingSince > RECONNECT_SECONDS) {
                        return -1;
                    }
                    // refused at once (the server restarting): wait a second; an attempt that timed out waited already
                    for (int i = 0; t - tried < 1 && i < 10 && !(cancel != nullptr && cancel->load()); i++) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                    continue;
                }
                if (failingSince >= 0 || st.requests > 0) {
                    st.reconnects++;
                }
            }
            if (pos >= fileSize) {
                return 0;
            }
            const int64_t index = pos / chunkSize;
            // forward reading widens the read-ahead, a jump (seek) starts it over
            ahead = index == lastIndex || index == lastIndex + 1 ? std::min(ahead + (index != lastIndex), maxAhead)
                                                                : std::min(1, maxAhead);
            lastIndex = index;
            trim(index, ahead);
            const bool asked = chunks.count(index) > 0;
            const bool had = asked && chunks[index]->done;
            st.reads++;
            st.ahead += asked;
            for (int64_t i = index; i <= index + ahead; i++) {
                request(i);
            }
            std::shared_ptr<Chunk> c = chunks[index];
            if (!c->done) {
                st.waits++;
                Result r = conn.pump([&c]() { return c->done; }, cancel, REQUEST_SECONDS, Step::Read);
                if (!r.ok()) {
                    // the connection was closed by the failure: pending answers ended, start again
                    dropAll();
                    last = r;
                    if (r.error == Error::Cancelled) {
                        return -1;
                    }
                    if (failingSince < 0) {
                        failingSince = clockx::monotonic();
                    }
                    continue;
                }
            } else if (had) {
                st.hits++;
            }
            if (c->status < 0) {
                Result r = conn.failure(c->status, Step::Read);
                last = r;
                if (!transient(r.error)) {
                    return -1;
                }
                conn.close();
                dropAll();
                if (failingSince < 0) {
                    failingSince = clockx::monotonic();
                } else if (clockx::monotonic() - failingSince > RECONNECT_SECONDS) {
                    return -1;
                }
                continue;
            }
            const int64_t offset = pos - index * (int64_t) chunkSize;
            if (c->status <= offset) {
                // shorter than asked: the file ended early on the server (it shrank): the end
                return 0;
            }
            const int64_t count = std::min<int64_t>(n, c->status - offset);
            memcpy(buf, c->data.data() + offset, (size_t) count);
            st.bytes += count;
            last = {};
            return count;
        }
    }
}

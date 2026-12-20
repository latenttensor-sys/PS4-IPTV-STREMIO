// SPDX-License-Identifier: GPL-3.0-or-later
#include "smb_client.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>

#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <smb2/libsmb2-dcerpc-srvsvc.h>
#include <smb2/libsmb2-raw.h>

#include "../platform/clock.h"

namespace smb {

    namespace {
        // never std::chrono::steady_clock: on the console it counts the process's processor time (platform/clock.h)
        double now() {
            return clockx::monotonic();
        }

        // one asynchronous request's outcome
        struct Wait {
            bool done = false;
            int status = 0;
            void *data = nullptr;
        };

        void onDone(struct smb2_context *, int status, void *command_data, void *private_data) {
            auto *w = static_cast<Wait *>(private_data);
            w->status = status;
            w->data = command_data;
            w->done = true;
        }

        std::string dialectName(uint16_t d) {
            switch (d) {
                case SMB2_VERSION_0202: return "SMB 2.0.2";
                case SMB2_VERSION_0210: return "SMB 2.1";
                case SMB2_VERSION_0300: return "SMB 3.0";
                case SMB2_VERSION_0302: return "SMB 3.0.2";
                case SMB2_VERSION_0311: return "SMB 3.1.1";
                default: break;
            }
            char b[24];
            snprintf(b, sizeof b, "SMB 0x%04x", (unsigned) d);
            return b;
        }
    }

    struct Connection::Impl {
        smb2_context *ctx = nullptr;
        std::string share;
        bool tcpUp = false;   // the TCP connection was established (a later failure is the server's answer)
        uint16_t dialect = 0; // negotiated (0: not yet), kept when the connection closes

        void destroy() {
            if (ctx != nullptr) {
                smb2_destroy_context(ctx);   // pending requests end with SMB2_STATUS_SHUTDOWN
                ctx = nullptr;
            }
        }
    };

    Connection::Connection() : impl(new Impl()) {}

    Connection::~Connection() {
        close();
    }

    void Connection::close() {
        if (impl->ctx != nullptr) {
            // no goodbye to the server: a clean disconnect would wait for its answer; closing the socket ends the
            // session on the server's side as well
            impl->destroy();
        }
        impl->share.clear();
    }

    bool Connection::connected() const {
        return impl->ctx != nullptr;
    }

    smb2_context *Connection::context() const {
        return impl->ctx;
    }

    uint32_t Connection::maxRead() const {
        return impl->ctx != nullptr ? smb2_get_max_read_size(impl->ctx) : 0;
    }

    std::string Connection::dialect() const {
        return impl->ctx != nullptr ? dialectName(smb2_get_dialect(impl->ctx)) : "";
    }

    Result Connection::failure(int status, Step step) const {
        Result r;
        const uint32_t ntStatus = impl->ctx != nullptr ? (uint32_t) smb2_get_nterror(impl->ctx) : 0;
        r.error = classify(status, ntStatus, step);
        if (r.error == Error::None) {
            r.error = Error::Other;
        }
        char b[64];
        snprintf(b, sizeof b, " (status %d, NT 0x%08x)", status, (unsigned) ntStatus);
        r.detail = std::string(impl->ctx != nullptr ? smb2_get_error(impl->ctx) : "") + b;
        return r;
    }

    Result Connection::pump(const std::function<bool()> &done, const std::atomic<bool> *cancel, double seconds, Step step) {
        const double end = now() + seconds;
        while (!done()) {
            if (cancel != nullptr && cancel->load()) {
                close();
                return {Error::Cancelled, "cancelled"};
            }
            if (impl->ctx == nullptr) {
                return {Error::Other, "not connected"};
            }
            if (now() > end) {
                close();
                return {Error::Timeout, "no answer in time"};
            }
            size_t count = 0;
            int connectTimeout = -1;
            const t_socket *fds = smb2_get_fds(impl->ctx, &count, &connectTimeout);
            impl->dialect = smb2_get_dialect(impl->ctx);
            pollfd p[8];
            nfds_t n = 0;
            const short events = (short) smb2_which_events(impl->ctx);
            for (size_t i = 0; i < count && n < 8; i++) {
                p[n].fd = fds[i];
                p[n].events = events;
                p[n].revents = 0;
                n++;
            }
            if (n == 0) {
                const t_socket fd = smb2_get_fd(impl->ctx);
                if (fd >= 0) {
                    p[0].fd = fd;
                    p[0].events = events;
                    p[0].revents = 0;
                    n = 1;
                }
            }
            const int wait = connectTimeout >= 0 ? std::min(connectTimeout, 100) : 100;
            const int r = n > 0 ? poll(p, n, wait) : 0;
            if (r < 0 && errno != EINTR) {
                const Result f = failure(-errno, step);
                close();
                return f;
            }
            if (r == 0 && connectTimeout >= 0 && n > 0) {
                // happy eyeballs: this address did not connect in its time, try the next one in parallel
                smb2_service_fd(impl->ctx, -1, 0);
            }
            bool failed = false;
            for (nfds_t i = 0; i < n && !failed; i++) {
                if ((p[i].revents & POLLOUT) && !(p[i].revents & (POLLERR | POLLHUP))) {
                    impl->tcpUp = true;   // a socket that can be written to: connected (a refused one reports an error)
                }
                if (p[i].revents != 0 && smb2_service_fd(impl->ctx, p[i].fd, p[i].revents) < 0) {
                    failed = true;
                }
            }
            if (!failed && r == 0 && count == 0) {
                failed = smb2_service(impl->ctx, 0) < 0;   // no events: libsmb2 ends requests past its timeout
            }
            if (failed && !done()) {
                const Result f = failure(-ECONNRESET, step);
                close();
                return f;
            }
        }
        return {};
    }

    Result Connection::open(const Server &server, const std::string &share, const std::atomic<bool> *cancel,
                            double seconds) {
        Result r = openWith(server, share, cancel, SMB2_VERSION_ANY, seconds);
        if (server.guest() && r.error == Error::Denied && share != "IPC$") {
            // libsmb2 6.3 signs a guest's tree connect on SMB 3.1.1 with the empty session key a guest has, which the
            // server refuses (Samba: "Bad SMB2 signature"). A guest session is never signed or encrypted anyway, so
            // the older dialect costs no protection: 3.0.2, then 2.1 (found with tests/smb/run-smb-it.sh)
            for (const uint16_t v: {(uint16_t) SMB2_VERSION_0302, (uint16_t) SMB2_VERSION_0210}) {
                Result again = openWith(server, share, cancel, v, seconds);
                if (again.ok() || again.error != Error::Denied) {
                    return again;
                }
            }
        }
        return r;
    }

    Result Connection::openWith(const Server &server, const std::string &share, const std::atomic<bool> *cancel,
                                int version, double seconds) {
        close();
        impl->ctx = smb2_init_context();
        impl->tcpUp = false;
        impl->dialect = 0;
        if (impl->ctx == nullptr) {
            return {Error::Other, "no memory for a connection"};
        }
        smb2_context *c = impl->ctx;
        smb2_set_version(c, (enum smb2_negotiate_version) version);   // ANY: 2.0.2 .. 3.1.1; libsmb2 has no SMB1
        smb2_set_security_mode(c, SMB2_NEGOTIATE_SIGNING_ENABLED);
        smb2_set_timeout(c, REQUEST_SECONDS);
        smb2_set_workstation(c, "PS4");          // i18n-exempt: a protocol value
        if (!server.domain.empty()) {
            smb2_set_domain(c, server.domain.c_str());
        }
        // guest: libsmb2 signs in anonymously-as-guest with "Guest" and no password (Samba "map to guest", Windows
        // shares with the guest account on)
        const std::string user = server.guest() ? "Guest" : server.user;   // i18n-exempt: an account name
        smb2_set_user(c, user.c_str());
        smb2_set_password(c, server.guest() ? "" : server.password.c_str());
        Wait w;
        const std::string target = connectTarget(server);
        int rc = smb2_connect_share_async(c, target.c_str(), share.c_str(), user.c_str(), onDone, &w);
        if (rc < 0) {
            // refused before anything was sent: the name did not resolve, or no address could be used
            Result f = failure(rc, Step::Connect);
            f.error = Error::Unreachable;
            close();
            return f;
        }
        // the server took the connection and closed it at the first SMB2 message: it speaks no SMB2 / SMB3 - an
        // SMB1-only server (refused on purpose: SMB1 is insecure and V7 never offers it)
        auto noSmb2 = [this](Result f) {
            if (impl->tcpUp && impl->dialect == 0 && f.error == Error::Unreachable) {
                f.error = Error::Protocol;
                f.detail = "the server closed the connection at the SMB2 negotiation (SMB1 only?): " + f.detail;
            }
            return f;
        };
        Result r = pump([&w]() { return w.done; }, cancel, seconds, Step::Connect);
        if (!r.ok()) {
            return noSmb2(r);
        }
        if (w.status < 0) {
            Result f = noSmb2(failure(w.status, share == "IPC$" ? Step::Connect : Step::Share));
            // libsmb2 reports a failed tree connect with the NT status of the share; a failed sign-in as EACCES
            close();
            return f;
        }
        impl->share = share;
        return {};
    }

    Result Connection::shares(std::vector<ShareInfo> &out, const std::atomic<bool> *cancel) {
        out.clear();
        if (impl->ctx == nullptr) {
            return {Error::Other, "not connected"};
        }
        Wait w;
        int rc = smb2_share_enum_async(impl->ctx, SHARE_INFO_1, onDone, &w);
        if (rc < 0) {
            return failure(rc, Step::List);
        }
        Result r = pump([&w]() { return w.done; }, cancel, REQUEST_SECONDS, Step::List);
        if (!r.ok()) {
            return r;
        }
        if (w.status != 0 || w.data == nullptr) {
            return failure(w.status != 0 ? w.status : -EPROTO, Step::List);
        }
        auto *rep = static_cast<srvsvc_NetrShareEnum_rep *>(w.data);
        const auto &l1 = rep->ses.ShareInfo.Level1;
        for (uint32_t i = 0; l1.Buffer != nullptr && i < l1.EntriesRead && i < 4096; i++) {
            const srvsvc_SHARE_INFO_1 &s = l1.Buffer->share_info_1[i];
            if ((s.type & 3) != SHARE_TYPE_DISKTREE || (s.type & SHARE_TYPE_HIDDEN) || s.netname.utf8 == nullptr) {
                continue;
            }
            const std::string name = s.netname.utf8;
            if (name.empty() || name.back() == '$' || !validShare(name)) {
                continue;   // administrative shares (C$, ADMIN$) and names no path could hold
            }
            out.push_back({name, s.remark.utf8 != nullptr ? s.remark.utf8 : ""});
        }
        smb2_free_data(impl->ctx, rep);
        std::sort(out.begin(), out.end(), [](const ShareInfo &a, const ShareInfo &b) { return a.name < b.name; });
        return {};
    }

    Result Connection::list(const std::string &path, std::vector<DirEntry> &out, bool &truncated,
                            const std::atomic<bool> *cancel) {
        out.clear();
        truncated = false;
        if (impl->ctx == nullptr) {
            return {Error::Other, "not connected"};
        }
        Wait w;
        int rc = smb2_opendir_async(impl->ctx, path.c_str(), onDone, &w);
        if (rc < 0) {
            return failure(rc, Step::List);
        }
        Result r = pump([&w]() { return w.done; }, cancel, REQUEST_SECONDS * 2, Step::List);
        if (!r.ok()) {
            return r;
        }
        if (w.status < 0 || w.data == nullptr) {
            return failure(w.status < 0 ? w.status : -EPROTO, Step::List);
        }
        auto *dir = static_cast<smb2dir *>(w.data);
        while (smb2dirent *e = smb2_readdir(impl->ctx, dir)) {
            if (e->name == nullptr || !strcmp(e->name, ".") || !strcmp(e->name, "..")) {
                continue;
            }
            if (out.size() >= MAX_LIST) {
                truncated = true;
                break;
            }
            DirEntry d;
            d.name = e->name;
            d.directory = e->st.smb2_type == SMB2_TYPE_DIRECTORY;
            d.size = d.directory ? -1 : (int64_t) e->st.smb2_size;
            d.modified = (int64_t) e->st.smb2_mtime;
            out.push_back(std::move(d));
        }
        smb2_closedir(impl->ctx, dir);
        return {};
    }

    Result Connection::stat(const std::string &path, DirEntry &out, const std::atomic<bool> *cancel) {
        if (impl->ctx == nullptr) {
            return {Error::Other, "not connected"};
        }
        smb2_stat_64 st{};
        Wait w;
        int rc = smb2_stat_async(impl->ctx, path.c_str(), &st, onDone, &w);
        if (rc < 0) {
            return failure(rc, Step::Open);
        }
        Result r = pump([&w]() { return w.done; }, cancel, REQUEST_SECONDS, Step::Open);
        if (!r.ok()) {
            return r;
        }
        if (w.status < 0) {
            return failure(w.status, Step::Open);
        }
        const size_t slash = path.rfind('/');
        out.name = slash == std::string::npos ? path : path.substr(slash + 1);
        out.directory = st.smb2_type == SMB2_TYPE_DIRECTORY;
        out.size = out.directory ? -1 : (int64_t) st.smb2_size;
        out.modified = (int64_t) st.smb2_mtime;
        return {};
    }

    Result Connection::readSmall(const std::string &path, size_t maxBytes, std::string &out,
                                 const std::atomic<bool> *cancel) {
        out.clear();
        if (impl->ctx == nullptr) {
            return {Error::Other, "not connected"};
        }
        Wait w;
        int rc = smb2_open_async(impl->ctx, path.c_str(), O_RDONLY, onDone, &w);
        if (rc < 0) {
            return failure(rc, Step::Open);
        }
        Result r = pump([&w]() { return w.done; }, cancel, REQUEST_SECONDS, Step::Open);
        if (!r.ok()) {
            return r;
        }
        if (w.status < 0 || w.data == nullptr) {
            return failure(w.status < 0 ? w.status : -EPROTO, Step::Open);
        }
        auto *fh = static_cast<smb2fh *>(w.data);
        const uint32_t chunk = std::max<uint32_t>(4096, std::min<uint32_t>(maxRead(), 1u << 20));
        Result result;
        std::vector<uint8_t> buf(chunk);
        for (;;) {
            Wait rw;
            rc = smb2_pread_async(impl->ctx, fh, buf.data(), chunk, (uint64_t) out.size(), onDone, &rw);
            if (rc < 0) {
                result = failure(rc, Step::Read);
                break;
            }
            result = pump([&rw]() { return rw.done; }, cancel, REQUEST_SECONDS, Step::Read);
            if (!result.ok()) {
                return result;   // the connection is closed: the handle went with it
            }
            if (rw.status < 0) {
                result = failure(rw.status, Step::Read);
                break;
            }
            if (rw.status == 0) {
                break;
            }
            if (out.size() + (size_t) rw.status > maxBytes) {
                result = {Error::Other, "larger than allowed"};
                out.clear();
                break;
            }
            out.append(reinterpret_cast<const char *>(buf.data()), (size_t) rw.status);
        }
        Wait cw;
        if (impl->ctx != nullptr && smb2_close_async(impl->ctx, fh, onDone, &cw) == 0) {
            pump([&cw]() { return cw.done; }, cancel, REQUEST_SECONDS, Step::Read);
        }
        return result;
    }

    Result listShares(const Server &server, std::vector<ShareInfo> &out, const std::atomic<bool> *cancel) {
        Connection c;
        Result r = c.open(server, "IPC$", cancel);   // i18n-exempt: the protocol's share
        if (!r.ok()) {
            return r;
        }
        return c.shares(out, cancel);
    }

    Result testServer(const Server &server, std::string &summary, const std::atomic<bool> *cancel) {
        summary.clear();
        Connection c;
        if (server.share.empty()) {
            Result r = c.open(server, "IPC$", cancel);   // i18n-exempt: the protocol's share
            if (!r.ok()) {
                return r;
            }
            std::vector<ShareInfo> shares;
            r = c.shares(shares, cancel);
            if (r.ok()) {
                summary = c.dialect() + ", " + std::to_string(shares.size()) + " shares";
            }
            return r;
        }
        Result r = c.open(server, server.share, cancel);
        if (!r.ok()) {
            return r;
        }
        std::vector<DirEntry> entries;
        bool truncated = false;
        r = c.list("", entries, truncated, cancel);
        if (r.ok()) {
            summary = c.dialect() + ", " + std::to_string(entries.size()) + " entries";
        }
        return r;
    }

    const char *libraryVersion() {
        return "libsmb2 6.3";   // i18n-exempt: a version
    }
}

// SPDX-License-Identifier: GPL-3.0-or-later
// One SMB2 / SMB3 connection (libsmb2) to one share of a saved server: sign-in, the share list, folders, file
// facts and reads. Every call runs libsmb2's asynchronous API in an own wait loop, so a call ends when it is done,
// when the user / the player cancels (the flag is looked at 10 times a second), or at its deadline - never later.
// A cancelled or failed call leaves the connection closed (libsmb2 cannot abandon a request half-way): the next call
// connects again. Not thread-safe: one thread uses a Connection at a time.
#ifndef PS4IPTV_SMB_SMB_CLIENT_H
#define PS4IPTV_SMB_SMB_CLIENT_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "smb_share.h"

struct smb2_context;
struct smb2fh;

namespace smb {

    struct Result {
        Error error = Error::None;
        std::string detail;    // technical, for the log (libsmb2's text + the NT status); never holds the password

        bool ok() const { return error == Error::None; }
    };

    struct ShareInfo {
        std::string name;
        std::string remark;
    };

    struct DirEntry {
        std::string name;
        bool directory = false;
        int64_t size = -1;
        int64_t modified = 0;   // seconds since 1970
    };

    // seconds a single request may take before the connection counts as gone (the server is on the home network)
    constexpr int REQUEST_SECONDS = 12;

    // folder entries one listing keeps at most (as Local Media)
    constexpr size_t MAX_LIST = 50000;

    class Connection {
    public:
        Connection();
        ~Connection();
        Connection(const Connection &) = delete;
        Connection &operator=(const Connection &) = delete;

        // signs in and connects to `share` ("IPC$" for the share list), within `seconds`
        Result open(const Server &server, const std::string &share, const std::atomic<bool> *cancel,
                    double seconds = REQUEST_SECONDS + 3);
        void close();
        bool connected() const;

        // the connected server's shares (open(..., "IPC$") first): disk shares only, hidden ones ("C$") left out
        Result shares(std::vector<ShareInfo> &out, const std::atomic<bool> *cancel);

        // one folder of the share ("" = its top); "." and ".." are never returned
        Result list(const std::string &path, std::vector<DirEntry> &out, bool &truncated, const std::atomic<bool> *cancel);

        Result stat(const std::string &path, DirEntry &out, const std::atomic<bool> *cancel);

        // reads a whole small file (a subtitle: at most maxBytes, Error::Other when larger)
        Result readSmall(const std::string &path, size_t maxBytes, std::string &out, const std::atomic<bool> *cancel);

        // the raw handles, for smb::Reader (its pipelined reads)
        smb2_context *context() const;
        uint32_t maxRead() const;
        std::string dialect() const;   // "SMB 3.1.1"; "" when not connected

        // runs the event loop until done() or the deadline (seconds) / cancel. A failure closes the connection.
        Result pump(const std::function<bool()> &done, const std::atomic<bool> *cancel, double seconds, Step step);

        // the error libsmb2 reported last, classified (for a callback's status)
        Result failure(int status, Step step) const;

    private:
        Result openWith(const Server &server, const std::string &share, const std::atomic<bool> *cancel, int version,
                        double seconds);
        struct Impl;
        std::unique_ptr<Impl> impl;
    };

    // connects to IPC$ and lists the shares (the connection is closed again)
    Result listShares(const Server &server, std::vector<ShareInfo> &out, const std::atomic<bool> *cancel);

    // a connection test for the server form: signs in, and lists the share's top (or the shares when none is set).
    // summary: "SMB 3.1.1, 4 shares" / "SMB 3.0.2, 12 entries" (for the screen and the log)
    Result testServer(const Server &server, std::string &summary, const std::atomic<bool> *cancel);

    // libsmb2's library version, for the log
    const char *libraryVersion();
}

#endif // PS4IPTV_SMB_SMB_CLIENT_H

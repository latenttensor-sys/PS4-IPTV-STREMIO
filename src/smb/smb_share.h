// SPDX-License-Identifier: GPL-3.0-or-later
// Network shares (SMB / NAS) for Local Media: the rules that need no network (host-tested without a server).
//
// A saved server: a host (name, IPv4 or [IPv6]), an optional port, an optional share (empty: the server's shares are
// listed and one is picked), and a user name with its password (both empty: a guest connection). SMB2 and SMB3 only:
// libsmb2 (scripts/build-libsmb2.sh) has no SMB1 at all, so no insecure dialect can ever be negotiated.
//
// Paths inside a share use '/' and never leave it: "..", "." and empty segments, backslashes and control characters
// are refused, as Local Media refuses them on a drive (media/local_media.h).
//
// The password is a secret: it is kept in the app's own folder (storage/smb_store), registered with redact:: when
// loaded so no log line or exported diagnostic can show it, and never part of an address mpv or a log sees (playback
// goes through "v7smb://<id>", smb/mpv_bridge.h).
#ifndef PS4IPTV_SMB_SMB_SHARE_H
#define PS4IPTV_SMB_SMB_SHARE_H

#include <cstdint>
#include <string>
#include <vector>

namespace smb {

    constexpr int DEFAULT_PORT = 445;

    struct Server {
        std::string id;           // "smb-<n>": stable, never shown
        std::string name;         // shown ("" = the host)
        std::string host;         // "nas.local", "192.168.1.20", "[fe80::1]"
        int port = DEFAULT_PORT;
        std::string share;        // "" = list the server's shares
        std::string user;         // "" = guest
        std::string password;     // a secret (see above)
        std::string domain;       // "" = none (the server's own accounts)
        int64_t createdAt = 0;
        int64_t lastUsedAt = 0;

        bool guest() const { return user.empty(); }

        std::string title() const { return name.empty() ? host : name; }
    };

    // "nas.local", "192.168.1.20", "[fe80::1]": letters, digits, '-', '_', '.'; or a bracketed IPv6 literal
    bool validHost(const std::string &host);

    // a share name: 1-80 characters, none of / \ : * ? " < > | and no control characters
    bool validShare(const std::string &share);

    // What a user types in the host field, as the console's own or a PC's file manager writes it:
    //   "nas.local", "nas.local:4450", "\\nas\Movies", "//nas/Movies/Films", "smb://user@nas:445/Movies/Films"
    // -> host, port, share, path. A user name in the address is kept apart (never a password: "user:pass@" is
    // refused, the password has its own field). false + the reason key ("smb.error_address") when it is not an address.
    struct Address {
        std::string host;
        int port = DEFAULT_PORT;
        std::string share;
        std::string path;
        std::string user;
    };
    bool parseAddress(const std::string &text, Address &out);

    // "a//b/./c/" -> "a/b/c" (relative to the share; "" is the share itself); false for ".." and unsafe names
    bool normalizePath(const std::string &path, std::string &out);

    // a directory entry name that may be joined to its folder (as localmedia::safeName)
    bool safeName(const std::string &name);

    std::string join(const std::string &dir, const std::string &name);   // "" + "a" = "a"

    std::string parent(const std::string &path);                         // "a/b" -> "a", "a" -> ""

    // "smb://nas.local/Movies/Films/A.mkv" (lower-case host, port when not 445): what the resume position and the
    // subtitle check are kept under. Independent of the saved server's name and id, so a server added again finds
    // its positions; never holds a user name or a password.
    std::string resumeId(const Server &s, const std::string &share, const std::string &path);

    // the server's address as shown: "nas.local", "nas.local:4450"
    std::string hostLabel(const Server &s);

    // "host:port" as libsmb2 connects to it ("[v6]:port" for IPv6)
    std::string connectTarget(const Server &s);

    // What went wrong, for the user (smb.error_* in the languages) and the log. classify() maps what libsmb2 reports
    // (a negative errno and the server's NT status) to one of these.
    enum class Error {
        None,
        Unreachable,   // no answer, refused, no route, the name does not resolve
        Timeout,       // the server stopped answering
        Auth,          // wrong user name or password (or the guest account is off)
        Denied,        // signed in, but this share / folder / file is not allowed
        NoShare,       // no such share
        NotFound,      // no such folder or file
        Protocol,      // no common dialect (an SMB1-only server: refused on purpose) or a broken answer
        Encryption,    // the share demands encryption the connection could not set up
        Cancelled,     // stopped by the user / the player
        Other,
    };

    // NT status values (MS-ERREF) the classification needs
    namespace nt {
        constexpr uint32_t LOGON_FAILURE = 0xC000006Du;
        constexpr uint32_t ACCOUNT_DISABLED = 0xC0000072u;
        constexpr uint32_t ACCOUNT_RESTRICTION = 0xC000006Eu;
        constexpr uint32_t PASSWORD_EXPIRED = 0xC0000071u;
        constexpr uint32_t WRONG_PASSWORD = 0xC000006Au;
        constexpr uint32_t NO_SUCH_USER = 0xC0000064u;
        constexpr uint32_t ACCESS_DENIED = 0xC0000022u;
        constexpr uint32_t BAD_NETWORK_NAME = 0xC00000CCu;
        constexpr uint32_t OBJECT_NAME_NOT_FOUND = 0xC0000034u;
        constexpr uint32_t OBJECT_PATH_NOT_FOUND = 0xC000003Au;
        constexpr uint32_t NOT_SUPPORTED = 0xC00000BBu;
        constexpr uint32_t IO_TIMEOUT = 0xC00000B5u;
        constexpr uint32_t CANCELLED = 0xC0000120u;
        constexpr uint32_t NETWORK_SESSION_EXPIRED = 0xC000035Cu;
        constexpr uint32_t USER_SESSION_DELETED = 0xC0000203u;
        constexpr uint32_t CONNECTION_RESET = 0xC000020Du;
        constexpr uint32_t CONNECTION_REFUSED = 0xC0000236u;
        constexpr uint32_t HOST_UNREACHABLE = 0xC000023Du;
        constexpr uint32_t NETWORK_UNREACHABLE = 0xC000023Cu;
        constexpr uint32_t BAD_NETWORK_PATH = 0xC00000BEu;
    }

    // status: libsmb2's result (negative errno; 0 when only the NT status is known). context: what was being done
    // (a connect cannot be "not found": a missing share).
    enum class Step { Connect, Share, Open, List, Read };
    Error classify(int status, uint32_t ntStatus, Step step);

    // the i18n key of an error ("smb.error_auth"...)
    const char *errorKey(Error e);

    // a short technical name for the log ("auth", "unreachable"...)
    const char *errorName(Error e);

    // errors worth reconnecting for while playing (the network dropped or the session ended); never auth / denied /
    // not found, which another attempt cannot change
    bool transient(Error e);
}

#endif // PS4IPTV_SMB_SMB_SHARE_H

// SPDX-License-Identifier: GPL-3.0-or-later
#include "smb_share.h"

#include <cerrno>
#include <cctype>

namespace smb {

    namespace {
        bool hostChar(char c) {
            return std::isalnum((unsigned char) c) || c == '-' || c == '_' || c == '.';
        }

        std::string lower(std::string s) {
            for (char &c: s) {
                c = (char) std::tolower((unsigned char) c);
            }
            return s;
        }

        bool parsePort(const std::string &s, int &port) {
            if (s.empty() || s.size() > 5) {
                return false;
            }
            int v = 0;
            for (char c: s) {
                if (c < '0' || c > '9') {
                    return false;
                }
                v = v * 10 + (c - '0');
            }
            if (v < 1 || v > 65535) {
                return false;
            }
            port = v;
            return true;
        }
    }

    bool validHost(const std::string &host) {
        if (host.empty() || host.size() > 253) {
            return false;
        }
        if (host.front() == '[') {
            if (host.size() < 4 || host.back() != ']') {
                return false;
            }
            for (size_t i = 1; i + 1 < host.size(); i++) {
                const char c = host[i];
                if (!std::isxdigit((unsigned char) c) && c != ':' && c != '.' && c != '%') {
                    return false;
                }
            }
            return host.find(':') != std::string::npos;
        }
        if (host.front() == '.' || host.front() == '-' || host.back() == '-') {
            return false;
        }
        for (char c: host) {
            if (!hostChar(c)) {
                return false;
            }
        }
        return host.find("..") == std::string::npos;
    }

    bool validShare(const std::string &share) {
        if (share.empty() || share.size() > 80) {
            return false;
        }
        for (char c: share) {
            if ((unsigned char) c < 0x20 || c == 0x7f || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?'
                || c == '"' || c == '<' || c == '>' || c == '|') {
                return false;
            }
        }
        return share != "." && share != "..";
    }

    bool safeName(const std::string &name) {
        if (name.empty() || name == "." || name == ".." || name.size() > 255) {
            return false;
        }
        for (char c: name) {
            if ((unsigned char) c < 0x20 || c == 0x7f || c == '/' || c == '\\') {
                return false;
            }
        }
        return true;
    }

    bool normalizePath(const std::string &path, std::string &out) {
        out.clear();
        size_t i = 0;
        while (i <= path.size()) {
            size_t j = path.find('/', i);
            if (j == std::string::npos) {
                j = path.size();
            }
            const std::string seg = path.substr(i, j - i);
            i = j + 1;
            if (seg.empty() || seg == ".") {
                continue;
            }
            if (!safeName(seg)) {
                out.clear();
                return false;
            }
            if (!out.empty()) {
                out += '/';
            }
            out += seg;
        }
        return true;
    }

    std::string join(const std::string &dir, const std::string &name) {
        return dir.empty() ? name : dir + "/" + name;
    }

    std::string parent(const std::string &path) {
        const size_t slash = path.rfind('/');
        return slash == std::string::npos ? "" : path.substr(0, slash);
    }

    bool parseAddress(const std::string &input, Address &out) {
        out = Address();
        std::string text;
        // trim spaces at both ends (a typed address)
        size_t a = 0, b = input.size();
        while (a < b && std::isspace((unsigned char) input[a])) {
            a++;
        }
        while (b > a && std::isspace((unsigned char) input[b - 1])) {
            b--;
        }
        text = input.substr(a, b - a);
        for (char &c: text) {
            if (c == '\\') {
                c = '/';   // \\nas\Movies (Windows) -> //nas/Movies
            }
        }
        const std::string scheme = "smb://";
        if (lower(text.substr(0, scheme.size())) == scheme) {
            text = text.substr(scheme.size());
        } else if (text.compare(0, 2, "//") == 0) {
            text = text.substr(2);
        } else if (text.find("://") != std::string::npos) {
            return false;   // http://, ftp://...: not a network share
        }
        size_t slash = text.find('/');
        std::string authority = text.substr(0, slash);
        std::string rest = slash == std::string::npos ? "" : text.substr(slash + 1);
        const size_t at = authority.rfind('@');
        if (at != std::string::npos) {
            std::string user = authority.substr(0, at);
            authority = authority.substr(at + 1);
            if (user.find(':') != std::string::npos) {
                return false;   // a password in the address: it has its own field, never typed into an address
            }
            const size_t semi = user.find(';');   // "DOMAIN;user" (libsmb2's spelling): the user name only
            out.user = semi == std::string::npos ? user : user.substr(semi + 1);
            if (out.user.empty()) {
                return false;
            }
        }
        std::string host = authority;
        if (!authority.empty() && authority.front() == '[') {
            const size_t close = authority.find(']');
            if (close == std::string::npos) {
                return false;
            }
            host = authority.substr(0, close + 1);
            const std::string after = authority.substr(close + 1);
            if (!after.empty() && (after[0] != ':' || !parsePort(after.substr(1), out.port))) {
                return false;
            }
        } else {
            const size_t colon = authority.find(':');
            if (colon != std::string::npos) {
                host = authority.substr(0, colon);
                if (!parsePort(authority.substr(colon + 1), out.port)) {
                    return false;
                }
            }
        }
        if (!validHost(host)) {
            return false;
        }
        out.host = host;
        const size_t s2 = rest.find('/');
        const std::string share = rest.substr(0, s2);
        if (!share.empty()) {
            if (!validShare(share)) {
                return false;
            }
            out.share = share;
            if (s2 != std::string::npos && !normalizePath(rest.substr(s2 + 1), out.path)) {
                return false;
            }
        }
        return true;
    }

    std::string hostLabel(const Server &s) {
        return s.port == DEFAULT_PORT ? s.host : s.host + ":" + std::to_string(s.port);
    }

    std::string connectTarget(const Server &s) {
        return s.host + ":" + std::to_string(s.port);
    }

    std::string resumeId(const Server &s, const std::string &share, const std::string &path) {
        std::string id = "smb://" + lower(s.host);
        if (s.port != DEFAULT_PORT) {
            id += ":" + std::to_string(s.port);
        }
        // share names are case-insensitive on every SMB server; file names may not be (Samba on a case-sensitive file
        // system): the path keeps its case
        return id + "/" + lower(share) + (path.empty() ? "" : "/" + path);
    }

    Error classify(int status, uint32_t ntStatus, Step step) {
        switch (ntStatus) {
            case nt::LOGON_FAILURE:
            case nt::ACCOUNT_DISABLED:
            case nt::ACCOUNT_RESTRICTION:
            case nt::PASSWORD_EXPIRED:
            case nt::WRONG_PASSWORD:
            case nt::NO_SUCH_USER:
                return Error::Auth;
            case nt::ACCESS_DENIED:
                return Error::Denied;
            case nt::BAD_NETWORK_NAME:
                return Error::NoShare;
            case nt::OBJECT_NAME_NOT_FOUND:
            case nt::OBJECT_PATH_NOT_FOUND:
                return Error::NotFound;
            case nt::IO_TIMEOUT:
                return Error::Timeout;
            case nt::CANCELLED:
                return Error::Cancelled;
            case nt::NETWORK_SESSION_EXPIRED:
            case nt::USER_SESSION_DELETED:
            case nt::CONNECTION_RESET:
                return Error::Timeout;   // the session went away: transient (a new connection may work)
            case nt::CONNECTION_REFUSED:
            case nt::HOST_UNREACHABLE:
            case nt::NETWORK_UNREACHABLE:
            case nt::BAD_NETWORK_PATH:
                return Error::Unreachable;
            case nt::NOT_SUPPORTED:
                return Error::Protocol;
            default:
                break;
        }
        const int e = status < 0 ? -status : status;
        switch (e) {
            case 0:
                return Error::None;
            case ECONNREFUSED:
            case EHOSTUNREACH:
            case ENETUNREACH:
            case EADDRNOTAVAIL:
                return Error::Unreachable;
            case ETIMEDOUT:
                return Error::Timeout;
            case ECONNRESET:
            case EPIPE:
            case ENOTCONN:
            case ESHUTDOWN:
                return step == Step::Connect ? Error::Unreachable : Error::Timeout;
            case EACCES:
            case EPERM:
                return step == Step::Connect ? Error::Auth : Error::Denied;
            case ENOENT:
            case ENOTDIR:
                return step == Step::Share || step == Step::Connect ? Error::NoShare : Error::NotFound;
            case EINTR:
            case ECANCELED:
                return Error::Cancelled;
            case EPROTO:
            case EPROTONOSUPPORT:
            case EOPNOTSUPP:
                return Error::Protocol;
            default:
                return Error::Other;
        }
    }

    const char *errorKey(Error e) {
        switch (e) {
            case Error::None: return "smb.ok";
            case Error::Unreachable: return "smb.error_unreachable";
            case Error::Timeout: return "smb.error_timeout";
            case Error::Auth: return "smb.error_auth";
            case Error::Denied: return "smb.error_denied";
            case Error::NoShare: return "smb.error_no_share";
            case Error::NotFound: return "smb.error_not_found";
            case Error::Protocol: return "smb.error_protocol";
            case Error::Encryption: return "smb.error_encryption";
            case Error::Cancelled: return "smb.error_cancelled";
            case Error::Other: break;
        }
        return "smb.error_other";
    }

    const char *errorName(Error e) {
        switch (e) {
            case Error::None: return "ok";
            case Error::Unreachable: return "unreachable";
            case Error::Timeout: return "timeout";
            case Error::Auth: return "auth";
            case Error::Denied: return "denied";
            case Error::NoShare: return "no-share";
            case Error::NotFound: return "not-found";
            case Error::Protocol: return "protocol";
            case Error::Encryption: return "encryption";
            case Error::Cancelled: return "cancelled";
            case Error::Other: break;
        }
        return "other";
    }

    bool transient(Error e) {
        return e == Error::Unreachable || e == Error::Timeout || e == Error::Other;
    }
}

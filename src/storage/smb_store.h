// SPDX-License-Identifier: GPL-3.0-or-later
// The saved network shares (SMB / NAS servers of Local Media) in <dataDir>/network_shares.json (version 1,
// crash-safe writes, the .bak copy when the file is unreadable). Kept apart from profiles.json: a network share is
// not a source (no catalogs), and older builds never see this file.
//
// Credentials: a user name and password have to be kept on the console to sign in again (the console offers
// homebrew no protected key store, so the file is plain JSON in the app's own folder, as the sources' passwords).
// They are registered with redact:: the moment they are loaded or edited, so no log line can show them; the host
// names are handed to the diagnostics export's mask (hosts()), and the file itself is never part of an export.
#ifndef PS4IPTV_STORAGE_SMB_STORE_H
#define PS4IPTV_STORAGE_SMB_STORE_H

#include <string>
#include <vector>

#include "../smb/smb_share.h"

class SmbStore {
public:
    explicit SmbStore(std::string dataDir);

    // a missing file is not an error; `warning`: a recovery that happened (the .bak copy used)
    bool load(std::string *warning = nullptr);
    bool save(std::string *error = nullptr);

    const std::vector<smb::Server> &servers() const { return items; }
    const smb::Server *find(const std::string &id) const;

    // inserts (empty id -> a new one) or replaces by id; returns the id
    std::string upsert(smb::Server server, int64_t now);
    bool remove(const std::string &id);
    void touch(const std::string &id, int64_t now);

    // the servers' host names, for the diagnostics mask
    std::vector<std::string> hosts() const;

    // tests: the file's text
    std::string serialize() const;
    bool deserialize(const std::string &text, std::string *error = nullptr);

    static constexpr size_t MAX_SERVERS = 32;

private:
    std::string path() const;
    std::string newId() const;

    std::string dir;
    std::vector<smb::Server> items;
};

#endif // PS4IPTV_STORAGE_SMB_STORE_H

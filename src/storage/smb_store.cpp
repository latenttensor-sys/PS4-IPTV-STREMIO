// SPDX-License-Identifier: GPL-3.0-or-later
#include "smb_store.h"

#include "../core/json.h"
#include "../platform/fs.h"
#include "../platform/redact.h"

namespace {
    constexpr int FORMAT_VERSION = 1;
    constexpr size_t MAX_FILE_BYTES = 256 * 1024;

    void registerSecrets(const smb::Server &s) {
        redact::addSecret(s.password);
    }
}

SmbStore::SmbStore(std::string dataDir) : dir(std::move(dataDir)) {}

std::string SmbStore::path() const {
    return fs::join(dir, "network_shares.json");   // i18n-exempt: a file name
}

std::string SmbStore::newId() const {
    for (int n = 1;; n++) {
        const std::string id = "smb-" + std::to_string(n);   // i18n-exempt: an id
        if (find(id) == nullptr) {
            return id;
        }
    }
}

std::string SmbStore::serialize() const {
    json::Value root = json::Value::makeObject();
    root.set("version", json::Value::makeInt(FORMAT_VERSION));
    json::Value list = json::Value::makeArray();
    for (const auto &s: items) {
        json::Value o = json::Value::makeObject();
        o.set("id", json::Value::makeString(s.id));
        o.set("name", json::Value::makeString(s.name));
        o.set("host", json::Value::makeString(s.host));
        o.set("port", json::Value::makeInt(s.port));
        o.set("share", json::Value::makeString(s.share));
        o.set("user", json::Value::makeString(s.user));
        o.set("password", json::Value::makeString(s.password));
        o.set("domain", json::Value::makeString(s.domain));
        o.set("createdAt", json::Value::makeInt(s.createdAt));
        o.set("lastUsedAt", json::Value::makeInt(s.lastUsedAt));
        list.push(std::move(o));
    }
    root.set("servers", std::move(list));
    return json::write(root);
}

bool SmbStore::deserialize(const std::string &text, std::string *error) {
    json::Value root;
    std::string err;
    if (!json::parse(text, root, &err) || !root.isObject()) {
        if (error) *error = "network_shares.json is corrupt: " + err;
        return false;
    }
    if (root["version"].asInt(0) != FORMAT_VERSION) {
        if (error) *error = "network_shares.json has an unsupported version";
        return false;
    }
    std::vector<smb::Server> loaded;
    for (const auto &o: root["servers"].items()) {
        smb::Server s;
        s.id = o["id"].asString();
        s.name = o["name"].asString();
        s.host = o["host"].asString();
        s.port = (int) o["port"].asInt(smb::DEFAULT_PORT);
        s.share = o["share"].asString();
        s.user = o["user"].asString();
        s.password = o["password"].asString();
        s.domain = o["domain"].asString();
        s.createdAt = o["createdAt"].asInt(0);
        s.lastUsedAt = o["lastUsedAt"].asInt(0);
        // an entry this build could not connect to safely is skipped, never repaired by guessing
        if (s.id.empty() || !smb::validHost(s.host) || s.port < 1 || s.port > 65535
            || (!s.share.empty() && !smb::validShare(s.share)) || loaded.size() >= MAX_SERVERS) {
            continue;
        }
        bool duplicate = false;
        for (const auto &x: loaded) duplicate |= x.id == s.id;
        if (duplicate) {
            continue;
        }
        registerSecrets(s);
        loaded.push_back(std::move(s));
    }
    items = std::move(loaded);
    return true;
}

bool SmbStore::load(std::string *warning) {
    items.clear();
    const std::string p = path();
    if (!fs::exists(p) && !fs::exists(p + ".bak")) {
        return true;
    }
    std::string text, err;
    if (fs::exists(p) && fs::readFile(p, text, MAX_FILE_BYTES, &err) && deserialize(text, &err)) {
        return true;
    }
    const std::string first = err;
    std::string bak;
    if (fs::exists(p + ".bak") && fs::readFile(p + ".bak", bak, MAX_FILE_BYTES) && deserialize(bak)) {
        if (warning) *warning = "network_shares.json unreadable (" + first + "), restored the previous copy";
        return true;
    }
    if (warning) *warning = "network shares could not be loaded: " + first;
    items.clear();
    return false;
}

bool SmbStore::save(std::string *error) {
    if (!fs::ensureDir(dir, error)) {
        return false;
    }
    return fs::writeFileAtomic(path(), serialize(), error);
}

const smb::Server *SmbStore::find(const std::string &id) const {
    for (const auto &s: items) {
        if (s.id == id) {
            return &s;
        }
    }
    return nullptr;
}

std::string SmbStore::upsert(smb::Server server, int64_t now) {
    registerSecrets(server);
    for (auto &s: items) {
        if (!server.id.empty() && s.id == server.id) {
            server.createdAt = s.createdAt;
            s = std::move(server);
            return s.id;
        }
    }
    if (items.size() >= MAX_SERVERS) {
        return "";
    }
    server.id = newId();
    server.createdAt = now;
    items.push_back(std::move(server));
    return items.back().id;
}

bool SmbStore::remove(const std::string &id) {
    for (auto it = items.begin(); it != items.end(); ++it) {
        if (it->id == id) {
            items.erase(it);
            return true;
        }
    }
    return false;
}

void SmbStore::touch(const std::string &id, int64_t now) {
    for (auto &s: items) {
        if (s.id == id) {
            s.lastUsedAt = now;
        }
    }
}

std::vector<std::string> SmbStore::hosts() const {
    std::vector<std::string> out;
    for (const auto &s: items) {
        out.push_back(s.host);
    }
    return out;
}

// SPDX-License-Identifier: GPL-3.0-or-later
// Reading one file of a network share for the player: pipelined read-ahead and reconnection.
//
// The file is read in chunks (the server's largest read, at most 1 MiB). While reading goes forward, up to
// MAX_AHEAD chunks after the one being read are already asked for, so the network keeps working while mpv decodes
// (a request's round trip is not paid per chunk). A seek starts over with one chunk ahead and widens again as reading
// goes on. Memory: at most (MAX_AHEAD + 2) chunks per open file (6 MiB), whatever the file's size; mpv's own demuxer
// cache does the long read-ahead (player/stability.cpp), exactly as for an HTTP stream.
//
// When the connection drops (Wi-Fi, the NAS restarting, a session that expired during a long pause), the next read
// connects again, opens the file again and goes on at the same position: for up to RECONNECT_SECONDS, then the read
// fails and the player says so. Sign-in or permission errors never retry (another attempt cannot change them).
#ifndef PS4IPTV_SMB_SMB_READER_H
#define PS4IPTV_SMB_SMB_READER_H

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "smb_client.h"

namespace smb {

    constexpr int MAX_AHEAD = 4;
    constexpr uint32_t MAX_CHUNK = 1u << 20;
    constexpr double RECONNECT_SECONDS = 20;

    struct ReaderStats {
        int64_t bytes = 0;          // read from the network
        int64_t requests = 0;
        int64_t reads = 0;
        int64_t hits = 0;           // reads answered by a chunk that had already arrived
        int64_t ahead = 0;          // reads whose chunk had been asked for before (by the read-ahead, or a read before)
        int64_t waits = 0;          // reads that had to wait for their chunk
        int reconnects = 0;
        int maxInFlight = 0;
        uint32_t chunk = 0;
        std::string dialect;
    };

    class Reader {
    public:
        Reader(Server server, std::string share, std::string path);
        ~Reader();

        // connects, opens the file and learns its size
        Result open(const std::atomic<bool> *cancel);

        int64_t size() const;

        // up to n bytes at pos: the count, 0 at the end, -1 on failure (lastError())
        int64_t read(int64_t pos, char *buf, int64_t n, const std::atomic<bool> *cancel);

        void close();

        ReaderStats stats() const;
        Result lastError() const;

        // tests: what the reader holds right now (chunks kept, requests in flight)
        size_t chunksHeld() const;

        // tests / measurements: the most chunks asked for ahead (0 = one request at a time, no read-ahead)
        void setMaxAhead(int n);

    private:
        struct Chunk;
        Result connectAndOpen(const std::atomic<bool> *cancel, double seconds = REQUEST_SECONDS + 3);
        void request(int64_t index);
        void trim(int64_t index, int ahead);
        void dropAll();
        int inFlight() const;

        mutable std::mutex mutex;
        Server server;
        std::string share, path;
        Connection conn;
        struct smb2fh *fh = nullptr;
        int64_t fileSize = -1;
        uint32_t chunkSize = 0;
        std::map<int64_t, std::shared_ptr<Chunk>> chunks;
        std::vector<std::shared_ptr<Chunk>> orphans;   // asked for, no longer wanted: kept until their answer came
        int64_t lastIndex = -2;
        int ahead = 1;
        int maxAhead = MAX_AHEAD;
        bool everOpened = false;
        ReaderStats st;
        Result last;
    };
}

#endif // PS4IPTV_SMB_SMB_READER_H

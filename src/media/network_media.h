// SPDX-License-Identifier: GPL-3.0-or-later
// Local Media on a network share (SMB / NAS): what the screen asks for, run on a worker (src/smb does the protocol).
//
// One Browser per opened server keeps its connection between folders (a sign-in per folder would cost a round of
// requests each time); a call that finds the connection gone connects again once. A folder is shown exactly as a
// drive's: folders first, then the playable files (localmedia::prepare: the formats of the linked FFmpeg), hidden
// and unsafe names left out.
//
// Playing a file: its resume identity is the same as on a drive (localmedia::resumeIdOf: name, size and two 64 KB
// samples), read through the share - a film copied from the NAS to a USB drive keeps its position. The subtitle files
// next to it (subfiles::match) are copied to the app's cache (a few MB at most) and loaded like a drive's.
#ifndef PS4IPTV_MEDIA_NETWORK_MEDIA_H
#define PS4IPTV_MEDIA_NETWORK_MEDIA_H

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "local_media.h"
#include "../smb/smb_client.h"

namespace netmedia {

    constexpr size_t MAX_SUBTITLE_BYTES = 8u << 20;    // one subtitle file
    constexpr size_t MAX_SUBTITLES_TOTAL = 32u << 20;  // all of one film's

    class Browser {
    public:
        explicit Browser(smb::Server server);

        const smb::Server &server() const { return srv; }

        smb::Result shares(std::vector<smb::ShareInfo> &out, const std::atomic<bool> *cancel);

        // one folder of `share` ("" = its top); entries' paths are relative to the share. fileNames: every file's
        // name as listed (the subtitle files among them, which the listing itself leaves out)
        smb::Result list(const std::string &share, const std::string &folder, const localmedia::Formats &formats,
                         localmedia::Listing &out, std::vector<std::string> *fileNames, const std::atomic<bool> *cancel);

        struct Prepared {
            smb::Result result;
            std::string resumeId;      // "local:..." (as a drive's); "" when the samples could not be read
            int64_t size = -1;
            std::string sidecarDir;    // the copied subtitle files ("" when none)
            int subtitles = 0;
        };

        // folderNames: the names the folder listing returned (the subtitle files are matched among them)
        Prepared prepare(const std::string &share, const std::string &path, const std::vector<std::string> &folderNames,
                         const std::string &cacheDir, const std::atomic<bool> *cancel);

        void close();

    private:
        smb::Result ensure(const std::string &share, const std::atomic<bool> *cancel);

        std::mutex mutex;
        smb::Server srv;
        smb::Connection conn;
        std::string connectedShare;
    };

}

#endif // PS4IPTV_MEDIA_NETWORK_MEDIA_H

// SPDX-License-Identifier: GPL-3.0-or-later
// How the player reads a file of a network share: an mpv protocol of the app's own, "v7smb://<id>" (libmpv's
// stream_cb API, as the torrents' "v7t://", torrent/mpv_bridge.h). The address holds only a number: the server, the
// share, the path and the password stay in the app (registerFile), so nothing mpv logs or shows can reveal them.
// mpv's demuxer reads through smb::Reader on its own thread (connection, read-ahead, reconnection: smb/smb_reader.h);
// mpv's cancellation (stop, another file, quit) ends a waiting read at once.
#ifndef PS4IPTV_SMB_MPV_BRIDGE_H
#define PS4IPTV_SMB_MPV_BRIDGE_H

#include <string>

#include "smb_share.h"

struct mpv_handle;

namespace smb {
    namespace bridge {

        constexpr const char *SCHEME = "v7smb";

        // remembers the file (the 64 most recent ones) and returns its address, "v7smb://3"
        std::string registerFile(const Server &server, const std::string &share, const std::string &path);

        // registers the protocol with this mpv instance (after mpv_initialize). false: libmpv refused it.
        bool install(mpv_handle *handle);

        // the id in "v7smb://3"; -1 when it is not such an address
        int idOf(const std::string &address);

        bool isAddress(const std::string &address);
    }
}

#endif // PS4IPTV_SMB_MPV_BRIDGE_H

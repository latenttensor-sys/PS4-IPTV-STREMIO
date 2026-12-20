// SPDX-License-Identifier: GPL-3.0-only
// NATIVE5: what V7 knows about a film's Dolby Vision. mpv 0.34.1 says nothing about it; V7's demux.c
// (scripts/mpv-ps4/demux-native5.patch) reads the profile field of the RPU (HEVC NAL unit type 62) in the video's
// first packets. Nothing is decoded or reshaped: Dolby Vision's own processing is not part of V7 (licensing and
// patents). Profiles 7 and 8 carry a base layer every player can show (HDR10, HLG or SDR, signalled as such), which is
// what V7 shows; profile 5 carries none (its picture is in Dolby's own IPTPQc2 signal), so its colours come out wrong
// on the PS4 (greenish / purple) and V7 says so instead of pretending.
#ifndef PS4IPTV_PLAYER_DOVI_H
#define PS4IPTV_PLAYER_DOVI_H

namespace dovi {

    enum : int { UNKNOWN = -1, NONE = 0, PROFILE_5 = 1, BASE_LAYER = 2, UNREADABLE = 3 };

    // for the log and the technical information (English, technical)
    inline const char *summary(int state) {
        switch (state) {
            case PROFILE_5:
                return "profile 5 (no base layer V7 can show: colours wrong)";
            case BASE_LAYER:
                return "profile 7 / 8, its base layer shown";
            case UNREADABLE:
                return "an RPU V7 does not read (its base layer shown)";
            case NONE:
                return "none";
            default:
                return "not known";
        }
    }
}

#endif

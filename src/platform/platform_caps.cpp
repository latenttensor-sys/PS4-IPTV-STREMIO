// NEXT2 §10: see platform_caps.h

#include "platform_caps.h"

namespace platformcaps {

    namespace {
        std::string why(const Console &c) {
            if (c.pro) {
                return "PS4 Pro: never tested on a Pro (its decoder and GPU differ), software only";
            }
            if (c.firmware == "unknown" || c.firmware.empty()) {
                return "the system software version is not known, software only";
            }
            return "system software " + c.firmware + ": only " + TESTED_FIRMWARE + " was tested, software only";
        }
    }

    const char *stateName(State s) {
        switch (s) {
            case State::Available: return "available";
            case State::NotTested: return "not tested here";
            case State::NotVerified: return "not verified";
        }
        return "?";
    }

    std::vector<Capability> of(const Console &c) {
        const bool tested = !c.pro && c.firmware == TESTED_FIRMWARE;
        std::vector<Capability> out;
        out.push_back({"hw-h264", tested ? State::Available : State::NotTested,
                       tested ? "H.264 up to 1920x1088 in hardware (Videodec2); HEVC and 4K in software"
                              : "hardware decoding off: " + why(c)});
        out.push_back({"gpu", tested ? State::Available : State::NotTested,
                       tested ? "GPU drawing and picture processing"
                              : "GPU drawing and processing off: " + why(c)
                                        + " (unless this console passed its own check, Settings > Video; see the "
                                          "'graphics processor' line)"});
        out.push_back({"audio-multichannel", State::NotVerified,
                       "5.1 / 7.1 is mixed to stereo PCM; multichannel PCM output never verified on any model"});
        out.push_back({"audio-passthrough", State::NotVerified,
                       "Dolby Digital / DTS bitstream passthrough never verified on any model (decoded to stereo)"});
        return out;
    }

    std::string summary(const Console &c) {
        std::string s;
        for (const Capability &k: of(c)) {
            s += (s.empty() ? "" : "; ") + std::string(k.id) + " " + stateName(k.state) + " (" + k.detail + ")";
        }
        return s;
    }

}

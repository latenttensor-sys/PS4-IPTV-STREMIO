// NEXT2 §10: what this console gets, from its model and system software, in one place: the log at start, the
// diagnostics report (Settings > Diagnostics) and the Validation report. Pure (host-tested): it says what the app's own
// gates decide, it does not probe anything itself.
//
// The gates it mirrors (each in its own file, unchanged):
//   - hardware H.264 decoding (player/hwdec/validated/platform.c): base PS4 with system software 13.02 only
//   - GPU drawing / picture processing (player/gpu/device_ps4.cpp): base PS4 with 13.02 by default; 1.0.1: any other
//     console only after it passed its own check (player/gpu/gpu_gate.h; the decision is reported on its own line)
//   - audio output: stereo PCM everywhere; multichannel PCM and bitstream passthrough are NOT verified on any model
// Everything else (software decoding, networking, the interface) does not depend on the model or the firmware.
//
// Community report (user-reported, NOT verified by the project): "V7 runs on a PS4 Slim with system software 12.52, HD /
// Full HD works, 4K lags". It matches these gates: on 12.52 both gates refuse, decoding is software only, and software
// 4K is beyond the base PS4's CPU (docs/v7-next2/RESEARCH-HWDEC.md).

#ifndef PS4IPTV_PLATFORM_PLATFORM_CAPS_H
#define PS4IPTV_PLATFORM_PLATFORM_CAPS_H

#include <string>
#include <vector>

namespace platformcaps {

    constexpr const char *TESTED_FIRMWARE = "13.02";   // the only system software the gated paths were tested on

    enum class State {
        Available,     // the gate opens: the tested model and system software
        NotTested,     // the gate stays closed here: this model or system software was never tested
        NotVerified,   // nowhere verified (any model): never offered as working
    };

    struct Capability {
        const char *id;        // "hw-h264", "gpu", "audio-multichannel", "audio-passthrough" (report key, not shown)
        State state;
        std::string detail;    // English, for logs and reports (diagnostic text, not translated)
    };

    struct Console {
        std::string firmware;  // "13.02"; "unknown" when the kernel does not tell
        bool pro = false;
    };

    std::vector<Capability> of(const Console &c);

    // "hw-h264 available (...); gpu not tested here (...); ..." on one line
    std::string summary(const Console &c);

    const char *stateName(State s);

}

#endif

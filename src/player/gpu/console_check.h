// 1.0.1: this console's own check of the graphics processor (gpu_gate.h). NATIVE6: started by the app itself.
//
// It is the checks every playback already makes, run once on purpose and with nothing shown: the painter is opened
// with its motion search, the warm-up's made-up 1920x1080 scene in motion (warm_up.h) is searched and drawn until the
// drawing's first CHECKS pictures and the motion search's first MOTION_CHECKS pairs were made by both processors and
// found byte for byte equal, then Picture Restoration's first RESTORE_CHECKS pictures the same way (its strongest
// setting), and the painter is closed again. Any wrong pixel, refused command or work that did not end in time is
// the painter's own Broken state (painter.h); an unfinished check is a failure too. It proves that this console's
// graphics processor computes what the tested one computes, with the same programs; it cannot prove that the console
// never freezes, which is why the app keeps a marker while it runs (app.cpp).
//
// Host-tested with the simulated graphics processor (tests/v7-hotfix-101/test_console_check.cpp).

#ifndef PS4IPTV_PLAYER_GPU_CONSOLE_CHECK_H
#define PS4IPTV_PLAYER_GPU_CONSOLE_CHECK_H

#include <cstdint>
#include <string>

#include "../enhance/pipeline.h"
#include "gpu_gate.h"

namespace gpu {

    class Painter;

    namespace consolecheck {

        struct Outcome {
            bool passed = false;
            gpugate::Problem problem = gpugate::Problem::None;
            std::string detail;           // English (the painter's reason), empty when passed
            uint64_t drawn = 0, searched = 0, restored = 0;   // compared with the processor's, all equal
            bool slow = false;            // correct, but the drawing or the search was Slow meanwhile
            int ms = 0;
            // NATIVE6: with the drawing passed, a part that failed on its own (`partDetail` says how): that part runs
            // on the processor, the drawing stays on the graphics processor
            bool motionFailed = false, restorationFailed = false;
            std::string partDetail;
        };

        constexpr int MAX_PAIRS = 24;        // the warm-up's limit: the checks need 8
        constexpr int RESTORE_PICTURES = 8;  // RESTORE_CHECKS (6) and two more

        // What is checked. The app always checks both; the PC tests' simulated graphics processors each run only some
        // of the programs (NG6's: drawing and restoration, NG9's: drawing and motion search).
        struct Parts {
            bool motion = true, restoration = true;
        };

        // Opens the painter (it must be closed: no playback), checks, closes it. `stop`: the app is ending.
        Outcome run(Painter &painter, const enhance::Stop &stop, int width = 1920, int height = 1080,
                    Parts parts = Parts());

        // the record of an outcome for this console and build
        gpugate::Record record(const Outcome &o, const std::string &build, const gpugate::Console &c);

        std::string describe(const Outcome &o);   // one line for the log
    }
}

#endif

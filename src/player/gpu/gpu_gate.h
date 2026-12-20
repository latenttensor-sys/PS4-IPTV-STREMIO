// 1.0.1: whether the graphics processor may be used on this console, and why not.
//
// 1.0.0 opened it (player/gpu/device_ps4.cpp) only on a base PS4 with system software 13.02, the one console it was
// tested on; everywhere else Motion Smoothing above 720p, Picture Restoration and the GPU colour conversion were off,
// and the viewer only saw "above 720p this needs the graphics processor". 1.0.1 keeps that rule as the default and
// adds one way to open it elsewhere: this console's own check (gpu/console_check.h), started by the viewer in the
// settings. It draws made-up pictures and compares every one with the processor's, as each playback's first pictures
// are compared anyway. A passed check is kept in a record for exactly this build, system software and model; a check
// that failed, or during which the app ended (a marker left behind), keeps the graphics processor off and can be
// run again on purpose. Nothing is ever opened on another console's or another build's record.
//
// NATIVE6 (owner's rule of 2026-12-19: no technical choices for the viewer): the check is no longer started from the
// settings. The app starts it by itself (Decision::autoCheck) once per start at most, while nothing plays, on a console
// that has no result for this build, system software and model. An earlier check during which the app ended is run
// once more (a close from the system menu does not count: App), at most AUTO_ATTEMPTS in all; a failed check is not
// repeated in this build. The three parts are judged on their own (Record::motion / restoration): a console whose
// drawing passed keeps it even when its motion search or restoration failed (those then run on the processor).
//
// Pure (host-tested, tests/host/test_gpu_gate.cpp). The texts here are English diagnostics for logs and reports;
// the screens say the same in the viewer's language (Why).

#ifndef PS4IPTV_PLAYER_GPU_GPU_GATE_H
#define PS4IPTV_PLAYER_GPU_GPU_GATE_H

#include <cstdint>
#include <string>

namespace gpugate {

    constexpr const char *TESTED_FIRMWARE = "13.02";   // the developer's base PS4: every console report
    constexpr int AUTO_ATTEMPTS = 2;   // NATIVE6: automatic checks of one build, system software and model that ended the app

    // NATIVE6: how one part of the check ended
    enum class PartResult { Ok, Failed };

    struct Console {
        std::string firmware;   // "12.50"; "unknown" (or empty) when the kernel did not tell
        bool pro = false;
    };

    enum class Result { Passed, Failed, Ended };

    // what went wrong, as the screens say it (the record keeps the painter's own words in `detail`)
    enum class Problem { None, Start, Memory, Wrong, Hang, Refused, Incomplete, Ended, Other };

    // gpu_check.txt in the app's data folder: one check of this console
    struct Record {
        std::string build;      // Settings' build identity (a new build voids it)
        std::string firmware;
        bool pro = false;
        Result result = Result::Failed;
        Problem problem = Problem::None;
        std::string detail;     // English, one line, at most DETAIL_MAX bytes
        uint64_t drawn = 0, searched = 0, restored = 0;   // compared with the processor's
        int ms = 0;
        // NATIVE6: a passed check's motion search and restoration, each on its own (a failure of either leaves the
        // drawing open; `detail` then says what failed). Not written when Ok (older records read as Ok)
        PartResult motion = PartResult::Ok, restoration = PartResult::Ok;
        int attempts = 1;   // NATIVE6: Ended: the how-manyth check that ended the app (1..AUTO_ATTEMPTS)

        static constexpr size_t DETAIL_MAX = 200;
        static constexpr size_t FILE_MAX = 4096;

        bool valid() const { return !build.empty() && !firmware.empty(); }

        std::string text() const;

        // anything malformed, unknown or too large: an empty (invalid) record
        static Record parse(const std::string &text);
    };

    enum class Basis {
        Tested,       // base PS4 on 13.02: as in 1.0.0
        OwnCheck,     // a passed check of exactly this console, system software and build
        Checking,     // the check runs now
        Closed,
    };

    enum class Why {
        None,
        Firmware,         // not tested on this system software
        Pro,              // not tested on a PS4 Pro
        UnknownFirmware,  // the version could not be read: no record can be keyed to it
        CheckFailed,      // this console's check failed (Record::problem says how)
        CheckEnded,       // the app ended while the check ran (the marker was found at the next start)
    };

    struct Decision {
        bool open = false;
        Basis basis = Basis::Closed;
        Why why = Why::None;
        Problem problem = Problem::None;   // CheckFailed / CheckEnded
        std::string detail;                // the record's detail (CheckFailed)
        bool canCheck = false;             // a check may run (engineering: Validation's forced check)
        // NATIVE6: the app starts this console's check by itself (no result yet, or an ended one below AUTO_ATTEMPTS)
        bool autoCheck = false;
        // NATIVE6: the parts that may use the graphics processor (both false when closed)
        bool motion = false, restoration = false;
    };

    bool tested(const Console &c);

    // The marker the app writes before the check starts: the record that stays when the app ends while it runs
    // (a crash, a freeze and the power button). Not valid for an unreadable version.
    Record endedRecord(const Console &c, const std::string &build, int attempts = 1);

    // NATIVE6: the attempt number of a new check: one more than an ended record of this console and build, else 1
    int nextAttempt(const Record &r, const Console &c, const std::string &build);

    // At the next start: a marker that belongs to this console and build becomes its record (true); any other marker
    // means nothing (false; the app removes it either way)
    bool adoptMarker(const std::string &markerText, const Console &c, const std::string &build, Record &out);

    // a record that belongs to this console and build (another one is ignored, never used)
    bool matches(const Record &r, const Console &c, const std::string &build);

    Decision decide(const Console &c, const Record &r, const std::string &build, bool checking);

    // one line for the log and the diagnostics report
    std::string describe(const Console &c, const Decision &d);

    // the painter's reason (painter.cpp / painter_restore.cpp / painter_motion.cpp) as a Problem
    Problem classify(const std::string &reason);

    const char *problemName(Problem p);

    // 1.1.1: what the driver is opened for.
    //  - Output: the app's own picture (V7_NATIVE, native/screen.cpp). Every console needs it to show anything at all,
    //    so it is never closed by this rule (1.1.0 closed it, before the app had even decided, on every console but a
    //    base PS4 on 13.02: the app ended at its start, issue #5). A driver that cannot be opened ends the start as
    //    any other output failure does (startup report, system notification).
    //  - Processing: Motion Smoothing, Picture Restoration, GPU colour, the console check: this rule.
    enum class Use { Output, Processing };

    // The rule player/gpu/device_ps4.cpp applies when the driver is opened for Processing. Until the app sets one it
    // is 1.0.0's (tested() only); afterwards the app's decision. Thread-safe.
    void setPermission(bool open, const std::string &whyNot);

    // false: `whyNot` says why (English); `c` is used only while the app has set nothing. Output: always true.
    bool permitted(const Console &c, Use use, std::string &whyNot);
    bool permitted(const Console &c, std::string &whyNot);   // Processing

    void resetPermissionForTests();
}

#endif

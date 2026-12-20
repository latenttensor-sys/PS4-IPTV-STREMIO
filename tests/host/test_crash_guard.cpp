// NG16-FIX1: the crash guards judge evidence (app/crash_guard.h)
#include "check.h"

#include <cerrno>
#include <csignal>
#include <cstring>

#include <unistd.h>

#include "app/crash_guard.h"
#include "platform/termination.h"
#include "storage/settings_store.h"

using namespace crashguard;

namespace {
    std::string rec(uint32_t kind, uint32_t value) {
        uint32_t r[5] = {0x56375832u, kind, value, 0, 0};
        return std::string(reinterpret_cast<const char *>(r), sizeof(r));
    }
    const Bits HW{exitflow::HardwareSession, exitflow::HardwareSteady, exitflow::HardwareStopped};
    Trace silent(uint32_t context) {
        return readTrace(rec(1, 0) + rec(8, context));
    }
}

TEST(crashguard_reads_how_a_run_ended) {
    CHECK(readTrace(rec(1, 0)).end == End::Silent);
    CHECK(!readTrace(rec(1, 0)).labelled);
    Trace t = readTrace(rec(1, 0) + rec(8, 3) + rec(8, 15) + rec(16, 5));
    CHECK(t.end == End::Silent && t.labelled && t.context == 15);
    // the app's own exit (SaveProgress, DestroyScreens ... SystemExit), a close signal, atexit
    CHECK(readTrace(rec(1, 0) + rec(8, 15) + rec(2, 2) + rec(3, 2)).end == End::Exited);
    CHECK(readTrace(rec(1, 0) + rec(2, 11)).end == End::Exited);
    CHECK(readTrace(rec(1, 0) + rec(4, 15)).end == End::Exited);
    CHECK(readTrace(rec(1, 0) + rec(6, 0)).end == End::Exited);
    // mpv's own stages are not an exit
    CHECK(readTrace(rec(1, 0) + rec(2, 4) + rec(3, 4)).end == End::Silent);
    // faults win, also during the exit
    CHECK(readTrace(rec(1, 0) + rec(5, 11)).end == End::Crashed);
    CHECK(readTrace(rec(1, 0) + rec(2, 2) + rec(11, 7)).end == End::Crashed);
    CHECK(readTrace(rec(1, 0) + rec(10, 1)).end == End::Crashed);
    CHECK(readTrace(rec(1, 0) + rec(15, 120)).end == End::Crashed);
    // a torn last record is ignored, text records are skipped
    CHECK(readTrace(rec(1, 0) + rec(8, 9) + std::string(7, 'x')).context == 9);
}

TEST(crashguard_finds_the_previous_run_of_this_build) {
    const std::string names[] = {"V7-Player-B2-lifecycle-run000003.bin", "V7-Player-B2-lifecycle-run000004.bin",
                                 "V7-Player-B1-lifecycle-run000009.bin", "V7-Player-B2-lifecycle-run000001.bin",
                                 "V7-Player-B2-lifecycle-run00000x.bin", "log.txt"};
    CHECK_EQ(previousTrace("B2", 4, names, 6), std::string("V7-Player-B2-lifecycle-run000003.bin"));
    CHECK_EQ(previousTrace("B2", 2, names, 6), std::string("V7-Player-B2-lifecycle-run000001.bin"));
    CHECK(previousTrace("B2", 1, names, 6).empty());   // the first run of this build
    CHECK(previousTrace("B3", 7, names, 6).empty());
}

TEST(crashguard_marker_text_tells_the_work) {
    const char *before = "V7 HW3 diagnostic log start, before any native call";
    CHECK(workOf("V7 HW3 diagnostic log start, before any native call", before, "HW3 active") == Work::Before);
    CHECK(workOf("V7 HW3 native module initialization; see append-only hwdec log", before, "HW3 active") == Work::SetUp);
    CHECK(workOf("AllocateComputeQueue", before, "HW3 active") == Work::SetUp);
    CHECK(workOf("HW3 active Decode/Flush/Reset; native synchronous calls cannot be cancelled", before, "HW3 active")
          == Work::Session);
}

TEST(crashguard_another_build_or_a_close_never_counts) {
    // NG16's start after NG15's run: the marker belongs to NG15 (no earlier trace of this build)
    Feature f;
    CHECK(beginStart(f));
    Judgement j = judge(f, Trace(), Work::SetUp, HW);
    CHECK(j.verdict == Verdict::Ignored && f.points == 0);
    // the previous run was closing (its own exit), or the decoder had already stopped itself (handled in that run)
    j = judge(f, readTrace(rec(1, 0) + rec(8, 15) + rec(2, 2)), Work::Session, HW);
    CHECK(j.verdict == Verdict::Ignored);
    j = judge(f, silent(exitflow::HardwareStopped | exitflow::HardwareSetting), Work::Session, HW);
    CHECK(j.verdict == Verdict::Ignored);
    j = judge(f, silent(exitflow::HardwareStopped), Work::Session, HW);
    CHECK(j.verdict == Verdict::Ignored && f == Feature());
    // a marker of the decoder's log start: nothing native ran
    j = judge(f, silent(0), Work::Before, HW);
    CHECK(j.verdict == Verdict::Ignored);
}

TEST(crashguard_closing_while_watching_keeps_hardware_decoding) {
    // the user closes V7 from the system menu during steady hardware playback: no record, a steady session label
    Feature f;
    const Trace closed = silent(exitflow::HardwareSession | exitflow::HardwareSteady);
    for (int i = 0; i < QUIET_ENDS - 1; i++) {
        CHECK(beginStart(f));
        Judgement j = judge(f, closed, Work::Session, HW);
        CHECK(j.verdict == Verdict::Counted && f.points == 0);
    }
    // a normal end of a session in between clears it: it never adds up
    CHECK(succeeded(f));
    CHECK(f == Feature());
    for (int i = 0; i < 10; i++) {
        CHECK(beginStart(f));
        CHECK(judge(f, closed, Work::Session, HW).verdict == Verdict::Counted);
        succeeded(f);
    }
    CHECK(f == Feature());
    CHECK(!succeeded(f));   // nothing to clear: no save
}

TEST(crashguard_real_failures_pause_then_retry_then_stop_for_the_build) {
    Feature f;
    const Trace crashed = readTrace(rec(1, 0) + rec(8, exitflow::HardwareSession) + rec(5, 11));
    // 1st proven crash: paused for this start and the next
    CHECK(beginStart(f));
    Judgement j = judge(f, crashed, Work::Session, HW);
    CHECK(j.verdict == Verdict::Paused && j.points == 2 && f.pauses == 1);
    CHECK(!beginStart(f));   // the next start: still paused (the feature did not run: no marker)
    CHECK(beginStart(f));    // tried again
    // 2nd: set-up ended silently (a crash while creating the decoder)
    j = judge(f, silent(exitflow::HardwareSetting), Work::SetUp, HW);
    CHECK(j.verdict == Verdict::Paused && f.pauses == 2);
    CHECK(!beginStart(f));
    CHECK(beginStart(f));
    // 3rd: off for the rest of this build, told as such
    j = judge(f, crashed, Work::Session, HW);
    CHECK(j.verdict == Verdict::OffForBuild && f.off);
    for (int i = 0; i < 5; i++) {
        CHECK(!beginStart(f));
    }
}

TEST(crashguard_early_session_ends_and_quiet_ends_are_bounded) {
    // two silent ends early in a session (no steady label) in a row: paused
    Feature f;
    const Trace early = silent(exitflow::HardwareSession);
    CHECK(judge(f, early, Work::Session, HW).verdict == Verdict::Counted && f.points == 1);
    CHECK(judge(f, early, Work::Session, HW).verdict == Verdict::Paused);
    // a session that ended silently within the label's quarter second: also counted (no positive evidence)
    Feature g;
    CHECK(judge(g, silent(exitflow::HardwareSetting), Work::Session, HW).verdict == Verdict::Counted);
    // three quiet ends in a row without one good session: a failure that crashes later in playback is bounded too
    Feature q;
    const Trace steady = silent(exitflow::HardwareSession | exitflow::HardwareSteady);
    CHECK(judge(q, steady, Work::Session, HW).verdict == Verdict::Counted);
    CHECK(judge(q, steady, Work::Session, HW).verdict == Verdict::Counted);
    CHECK(judge(q, steady, Work::Session, HW).verdict == Verdict::Paused);
}

TEST(crashguard_state_is_kept_per_build) {
    SettingsStore store("");
    store.setBuild("B1");
    store.get().guardBuild = "B1";
    store.get().hwGuard.points = 1;
    store.get().hwGuard.pauses = 2;
    store.get().hwGuard.pausedStarts = 1;
    store.get().gpuGuard.off = true;
    store.get().fxGuard.quiet = 2;
    const std::string text = store.serialize();
    SettingsStore same("");
    same.setBuild("B1");
    std::string error;
    CHECK(same.deserialize(text, &error));
    CHECK(same.get().hwGuard == store.get().hwGuard && same.get().gpuGuard.off && same.get().fxGuard.quiet == 2);
    // another build starts clean: nothing an earlier build decided holds a feature off
    SettingsStore next("");
    next.setBuild("B2");
    CHECK(next.deserialize(text, &error));
    CHECK(next.get().hwGuard == Feature() && next.get().gpuGuard == Feature() && next.get().fxGuard == Feature());
    CHECK(next.get().hwDecode && next.get().gpuDrawing && next.get().hwDecodeExtended);
    // damaged numbers are clamped (NATIVE6: hardware decoding's holds are longer: HW_HOLD_MAX)
    store.get().hwGuard.pausedStarts = 99;
    store.get().hwGuard.pauses = -4;
    store.get().gpuGuard.pausedStarts = 99;
    CHECK(same.deserialize(store.serialize(), &error) && same.get().hwGuard.pausedStarts == HW_HOLD_MAX - 1
          && same.get().hwGuard.pauses == 0 && same.get().gpuGuard.pausedStarts == PAUSED_STARTS);
}

TEST(crashguard_system_menu_close_counts_nothing_ng17fix3) {
    // Reproduced (NG17-FIX2 and earlier): two closes from the PS menu early in hardware sessions (no signal reaches
    // V7, so the trace only ends) paused hardware decoding with the "stopped unexpectedly" notice.
    Feature old;
    const Trace early = silent(exitflow::HardwareSetting | exitflow::NativeModules | exitflow::HardwareSession);
    CHECK(beginStart(old));
    CHECK(judge(old, early, Work::Session, HW).verdict == Verdict::Counted);
    CHECK(beginStart(old));
    CHECK(judge(old, early, Work::Session, HW).verdict == Verdict::Paused);
    // Corrected: the same ends with the system's interface over V7 (exitflow::SystemUi) count nothing, any number of
    // times, for every feature and every kind of work (set-up included)
    static_assert(SYSTEM_UI == exitflow::SystemUi, "one label");
    Feature f;
    const Trace menu = silent(exitflow::HardwareSetting | exitflow::NativeModules | exitflow::HardwareSession
                              | exitflow::SystemUi);
    for (int i = 0; i < 10; i++) {
        CHECK(beginStart(f));
        CHECK(judge(f, menu, Work::Session, HW).verdict == Verdict::Ignored);
        CHECK(judge(f, menu, Work::SetUp, HW).verdict == Verdict::Ignored);
    }
    CHECK(f == Feature());
    // a recorded fault still counts with the label (a crash while the menu was open is still a crash)
    const Trace fault = readTrace(rec(1, 0) + rec(8, exitflow::HardwareSession | exitflow::SystemUi) + rec(5, 11));
    CHECK(fault.end == End::Crashed);
    CHECK(judge(f, fault, Work::Session, HW).points == 2);
    // and without the label a silent end is judged exactly as before
    Feature g;
    CHECK(judge(g, early, Work::Session, HW).points == 1);
}

namespace {
    // NATIVE6: a fault record with its thread's role and stage (platform/termination.cpp's 20 bytes)
    std::string fault(uint32_t signal, exitflow::Role role, exitflow::Stage stage) {
        uint32_t r[5] = {0x56375832u, 5, signal, (uint32_t) role, (uint32_t) stage};
        return std::string(reinterpret_cast<const char *>(r), sizeof(r));
    }
}

TEST(crashguard_hardware_three_failures_then_software_native6) {
    // NATIVE6 (owner 2026-12-19): no "Retry hardware decoding" setting. The 1st and 2nd failure in a row leave hardware
    // decoding on at the next start; the 3rd turns to software for a few starts; then one chance again. Never off.
    const Trace crashed = readTrace(rec(1, 0) + rec(8, exitflow::HardwareSession)
                                    + fault(11, exitflow::Role::CodecWorker, exitflow::Stage::NativeDecode));
    CHECK(crashed.faulted && crashed.faultSignal == 11 && crashed.faultRole == (uint32_t) exitflow::Role::CodecWorker);
    const Trace setUp = silent(exitflow::HardwareSetting);
    const Trace early = silent(exitflow::HardwareSetting | exitflow::NativeModules | exitflow::HardwareSession);
    Feature f;
    CHECK(beginStart(f));
    Judgement j = judgeHardware(f, crashed, Work::Session, HW);   // 1st
    CHECK(j.verdict == Verdict::Counted && f.points == 1 && j.reason.find("1 of 3") != std::string::npos);
    CHECK(beginStart(f));   // still on at the next start
    j = judgeHardware(f, setUp, Work::SetUp, HW);   // 2nd
    CHECK(j.verdict == Verdict::Counted && f.points == 2);
    CHECK(beginStart(f));
    j = judgeHardware(f, early, Work::Session, HW);   // 3rd: software for 3 starts (this one included)
    CHECK(j.verdict == Verdict::Paused && f.pauses == 1 && f.pausedStarts == HW_HOLD_FIRST - 1 && !f.off);
    for (int i = 0; i < HW_HOLD_FIRST - 1; i++) {
        CHECK(!beginStart(f));   // the next starts in software (no marker: nothing judged)
    }
    CHECK(beginStart(f));   // then tried again, with one chance
    CHECK(f.points == HW_STRIKES - 1);
    j = judgeHardware(f, crashed, Work::Session, HW);
    CHECK(j.verdict == Verdict::Paused && f.pauses == 2 && f.pausedStarts == 2 * HW_HOLD_FIRST - 1);   // 6 starts
    for (int i = 0; i < 2 * HW_HOLD_FIRST - 1; i++) {
        CHECK(!beginStart(f));
    }
    CHECK(beginStart(f));
    // the holds grow to HW_HOLD_MAX and stop there; never off for the build (no lock-out)
    for (int k = 0; k < 6; k++) {
        j = judgeHardware(f, crashed, Work::Session, HW);
        CHECK(j.verdict == Verdict::Paused && !f.off);
        CHECK(f.pausedStarts + 1 <= HW_HOLD_MAX);
        while (!beginStart(f)) {
        }
    }
    CHECK(hardwareHold(1) == 3 && hardwareHold(2) == 6 && hardwareHold(3) == 12 && hardwareHold(9) == HW_HOLD_MAX);
    // a steady session that closed normally clears everything: three failures again before software
    CHECK(hardwareSucceeded(f, HW_STEADY_PICTURES));
    CHECK(f.points == 0 && f.pauses == 0 && f.quiet == 0);
    CHECK(judgeHardware(f, crashed, Work::Session, HW).verdict == Verdict::Counted);
    CHECK(judgeHardware(f, crashed, Work::Session, HW).verdict == Verdict::Counted);
    CHECK(judgeHardware(f, crashed, Work::Session, HW).verdict == Verdict::Paused && f.pausedStarts == HW_HOLD_FIRST - 1);
    // a short normal session (a viewer who went back at once) clears only the quiet ends, not the failures
    Feature s;
    judgeHardware(s, crashed, Work::Session, HW);
    CHECK(!hardwareSucceeded(s, 50) && s.points == 1);
    CHECK(hardwareSucceeded(s, 300) && s.points == 0);
    CHECK(!hardwareSucceeded(s, 300));   // nothing to clear: no save
}

TEST(crashguard_hardware_never_blames_what_was_not_its_work_native6) {
    // a close, the system menu, another build, a handled fault: nothing
    Feature f;
    CHECK(judgeHardware(f, readTrace(rec(1, 0) + rec(8, exitflow::HardwareSession) + rec(6, 0)), Work::Session, HW).verdict
          == Verdict::Ignored);
    CHECK(judgeHardware(f, silent(exitflow::HardwareSession | exitflow::SystemUi), Work::Session, HW).verdict
          == Verdict::Ignored);
    CHECK(judgeHardware(f, Trace(), Work::Session, HW).verdict == Verdict::Ignored);   // another build's marker
    CHECK(judgeHardware(f, silent(exitflow::HardwareSession | exitflow::HardwareStopped), Work::Session, HW).verdict
          == Verdict::Ignored);
    // a broken connection (SIGPIPE, NATIVE5-FIX5's console: the end of a reconnect after a long pause): the network's
    const Trace pipe = readTrace(rec(1, 0) + rec(8, exitflow::HardwareSession)
                                 + fault(13, exitflow::Role::ClientWorker, exitflow::Stage::Running));
    Judgement j = judgeHardware(f, pipe, Work::Session, HW);
    CHECK(j.verdict == Verdict::Ignored && j.reason.find("SIGPIPE") != std::string::npos);
    // the general rule (graphics processor, processing) ignores it as well now
    Feature g;
    CHECK(judge(g, pipe, Work::Session, {exitflow::GpuDrawing, exitflow::GpuSteady, 0}).verdict == Verdict::Ignored);
    // a fault of the main or a network thread outside the decoder's stages, during a session: not the decoder's
    const Trace mainFault = readTrace(rec(1, 0) + rec(8, exitflow::HardwareSession)
                                      + fault(11, exitflow::Role::Main, exitflow::Stage::Running));
    j = judgeHardware(f, mainFault, Work::Session, HW);
    CHECK(j.verdict == Verdict::Ignored && j.reason.find("outside the decoder") != std::string::npos);
    // ... but the same fault while the decoder was set up counts (the marker proves the set-up ran)
    CHECK(judgeHardware(f, mainFault, Work::SetUp, HW).verdict == Verdict::Counted && f.points == 1);
    // a fault of the codec thread, of a thread without a role, or in a native stage: the decoder's
    Feature h;
    CHECK(judgeHardware(h, readTrace(rec(1, 0) + rec(8, exitflow::HardwareSession)
                                     + fault(11, exitflow::Role::Other, exitflow::Stage::Running)),
                        Work::Session, HW).verdict == Verdict::Counted);
    CHECK(judgeHardware(h, readTrace(rec(1, 0) + rec(8, exitflow::HardwareSession)
                                     + fault(11, exitflow::Role::Main, exitflow::Stage::NativeCopy)),
                        Work::Session, HW).verdict == Verdict::Counted && h.points == 2);
    // quiet ends in steady use (most likely the system menu) count only the third in a row as a failure
    Feature q;
    const Trace steady = silent(exitflow::HardwareSession | exitflow::HardwareSteady);
    CHECK(judgeHardware(q, steady, Work::Session, HW).verdict == Verdict::Counted && q.points == 0);
    CHECK(judgeHardware(q, steady, Work::Session, HW).verdict == Verdict::Counted && q.points == 0);
    CHECK(judgeHardware(q, steady, Work::Session, HW).verdict == Verdict::Counted && q.points == 1);
    // an abort() is recorded before its signal: the first record tells where
    const Trace aborted = readTrace(rec(1, 0) + rec(8, exitflow::HardwareSession) + rec(11, 0)
                                    + fault(6, exitflow::Role::Main, exitflow::Stage::Running));
    CHECK(aborted.faulted && aborted.faultSignal == 0);
}

TEST(crashguard_hardware_state_in_the_settings_native6) {
    // kept in the same build (longer holds than the other guards), never carried into another; an older file's
    // "retry" and "off" are not read for hardware decoding
    SettingsStore store("");
    store.setBuild("B1");
    store.get().guardBuild = "B1";
    Feature &f = store.get().hwGuard;
    f.points = 2;
    f.pauses = 3;
    f.pausedStarts = 11;
    const std::string text = store.serialize();
    CHECK(text.find("\"retry\"") == std::string::npos);
    SettingsStore same("");
    same.setBuild("B1");
    std::string error;
    CHECK(same.deserialize(text, &error));
    CHECK(same.get().hwGuard.points == 2 && same.get().hwGuard.pauses == 3 && same.get().hwGuard.pausedStarts == 11);
    std::string old = text;
    const size_t at = old.find("\"hwDecode\": {");
    CHECK(at != std::string::npos || old.find("\"hwDecode\":{") != std::string::npos);
    SettingsStore older("");
    older.setBuild("B1");
    const std::string withOff = "{\"version\":2,\"guardBuild\":\"B1\",\"guards\":{\"hwDecode\":{\"points\":0,\"quiet\":0,"
                                "\"pausedStarts\":0,\"pauses\":3,\"off\":true,\"retry\":true},\"gpuDrawing\":{\"off\":true}}}";
    CHECK(older.deserialize(withOff, &error));
    CHECK(!older.get().hwGuard.off && older.get().gpuGuard.off);
    SettingsStore next("");
    next.setBuild("B2");
    CHECK(next.deserialize(text, &error) && next.get().hwGuard == Feature());
}

TEST(lifecycle_ignores_broken_connections_native5fix6) {
    // NATIVE5-FIX6: SIGPIPE ended the app (NATIVE5-FIX5's console: a reconnect after a long pause). The handlers'
    // set-up leaves it ignored: a write to a closed connection returns EPIPE instead.
    exitflow::initialize("/nonexistent-dir-for-v7-test", "TEST");
    struct sigaction now{};
    CHECK(sigaction(SIGPIPE, nullptr, &now) == 0 && now.sa_handler == SIG_IGN);
    int fds[2] = {-1, -1};
    CHECK(pipe(fds) == 0);
    close(fds[0]);
    errno = 0;
    const char byte = 1;
    CHECK(write(fds[1], &byte, 1) == -1 && errno == EPIPE);   // without the ignore, this signal would end the test
    close(fds[1]);
    // the rest of the tests run with the defaults again (Ctrl+C ends them; faults as before)
    struct sigaction plain{};
    sigemptyset(&plain.sa_mask);
    plain.sa_handler = SIG_DFL;
    for (int sig: {SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGILL, SIGTRAP, SIGABRT, SIGFPE, SIGBUS, SIGSEGV, SIGSYS, SIGPIPE}) {
        sigaction(sig, &plain, nullptr);
    }
}

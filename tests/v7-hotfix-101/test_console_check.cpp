// 1.0.1: PC test of src/player/gpu/console_check.* with NG6's simulated graphics processor (tests/v7-ng6/test_painter.cpp,
// included whole: its Simulated device runs the real packets and the drawing and restoration programs and can refuse,
// hang, err or have no driver; the motion search is checked with NG9's in test_console_check_motion.cpp). It shows that the check passes only when every compared picture, pair and restoration was equal, that
// every failure is reported with what went wrong, and that the painter is left closed. It proves nothing about any
// PS4's graphics processor.

#define main ng6_test_painter_main
#include "../v7-ng6/test_painter.cpp"
#undef main

#include "../../src/player/gpu/console_check.h"
#include "../../src/player/gpu/gpu_gate.h"

namespace {
    using gpu::consolecheck::Outcome;
    using gpugate::Problem;

    Outcome check(Simulated &d, int w = W, int h = H) {
        gpu::Painter p(d);
        enhance::Stop stop{false};
        gpu::consolecheck::Parts parts;
        parts.motion = false;   // NG6's simulated graphics processor has no motion search programs
        const Outcome o = gpu::consolecheck::run(p, stop, w, h, parts);
        REQUIRE(p.stats().state == PainterState::Closed || p.stats().state == PainterState::Broken);
        REQUIRE(!p.usable());   // left closed in every case
        return o;
    }

    void passes(int w, int h) {
        Simulated d;
        const Outcome o = check(d, w, h);
        if (!o.passed) printf("unexpected: %s\n", gpu::consolecheck::describe(o).c_str());
        REQUIRE(o.passed && o.problem == Problem::None && o.detail.empty());
        REQUIRE(o.drawn >= (uint64_t) gpu::Painter::CHECKS && o.searched == 0);
        REQUIRE(o.restored >= (uint64_t) gpu::Painter::RESTORE_CHECKS);
        REQUIRE(d.inUse() == 0 && d.firstProblem().empty());   // every block given back
        const gpugate::Record r = gpu::consolecheck::record(o, "R101-test-premium", {"12.50", false});
        REQUIRE(r.result == gpugate::Result::Passed && r.problem == Problem::None);
        const gpugate::Record back = gpugate::Record::parse(r.text());
        REQUIRE(back.valid() && back.result == gpugate::Result::Passed && back.drawn == o.drawn
                && back.searched == o.searched && back.restored == o.restored);
        const gpugate::Decision dec = gpugate::decide({"12.50", false}, back, "R101-test-premium", false);
        REQUIRE(dec.open && dec.basis == gpugate::Basis::OwnCheck);
    }

    void fails(Simulated &d, Problem want, const char *what) {
        const Outcome o = check(d);
        // NATIVE6: the drawing's failure fails the check; restoration's alone leaves the drawing open
        const bool whole = !o.passed && o.problem == want && !o.detail.empty();
        const bool restorationOnly = o.passed && o.restorationFailed && gpugate::classify(o.partDetail) == want;
        if (!whole && !restorationOnly) {
            printf("%s: %s (wanted %s)\n", what, gpu::consolecheck::describe(o).c_str(), gpugate::problemName(want));
        }
        REQUIRE(whole || restorationOnly);
        const gpugate::Record r = gpu::consolecheck::record(o, "R101-test-premium", {"12.52", false});
        const gpugate::Record back = gpugate::Record::parse(r.text());
        const gpugate::Decision dec = gpugate::decide({"12.52", false}, back, "R101-test-premium", false);
        if (whole) {
            REQUIRE(back.valid() && back.result == gpugate::Result::Failed && back.problem == want);
            REQUIRE(!dec.open && dec.why == gpugate::Why::CheckFailed && dec.canCheck && dec.problem == want
                    && !dec.autoCheck);
        } else {
            REQUIRE(back.valid() && back.result == gpugate::Result::Passed
                    && back.restoration == gpugate::PartResult::Failed);
            REQUIRE(dec.open && dec.motion && !dec.restoration);
        }
    }
}

int main() {
    passes(W, H);
    passes(1920, 1080);   // the size the console check uses
    {   // no driver (the console refused to load it)
        Simulated d;
        d.noDriver = true;
        fails(d, Problem::Start, "no driver");
        REQUIRE(d.submissions == 0);
    }
    for (int at: {1, 7, 40}) {   // a refused command: at the start, while drawing, while searching or restoring
        Simulated d;
        d.refuseAt = at;
        fails(d, Problem::Refused, "refused");
    }
    for (int at: {1, 9, 60}) {   // work that never ends: the painter's own time limit
        Simulated d;
        d.hangAt = at;
        fails(d, Problem::Hang, "hang");
    }
    for (int at: {1, 3, 30}) {   // one wrong result while compared
        Simulated d;
        d.wrongAt = at;
        fails(d, Problem::Wrong, "wrong");
    }
    {   // a wrong restoration only (the drawing and the search pass): restoration's lists come last; one of its
        // compared pictures' colour lists lies among the last ones (8 pictures, up to 4 lists each)
        int total = 0;
        {
            Simulated d;
            REQUIRE(check(d).passed);
            total = d.submissions;
        }
        int wrong = 0, drawing = 0, passed = 0, other = 0;   // the simulator errs in drawing lists too (wrongAt)
        for (int at = total - 32; at <= total; at++) {
            Simulated d;
            d.wrongKernel = &gpurestore::restoreChroma;
            d.wrongAt = at;
            const Outcome o = check(d);
            // NATIVE6: a wrong restoration alone: the check passes with restoration on the processor
            if (o.passed && o.restorationFailed && o.partDetail.find("restoration") != std::string::npos) wrong++;
            else if (o.passed) passed++;
            else if (o.problem == Problem::Wrong && o.detail.find("restoration") != std::string::npos) wrong++;
            else if (o.problem == Problem::Wrong && o.detail.find("drawing: a wrong pixel") == 0) drawing++;
            else {
                other++;
                printf("wrong restoration at list %d: %s\n", at, gpu::consolecheck::describe(o).c_str());
            }
        }
        printf("wrong restoration: %d of 33 runs found it, %d a wrong drawing list, %d passed (a list without the "
               "program, or a picture not compared)\n", wrong, drawing, passed);
        REQUIRE(wrong > 0 && other == 0);
    }
    {   // no memory for the painter
        Simulated d;
        d.directBytes = 1 << 20;
        fails(d, Problem::Memory, "memory");
    }
    {   // stopped (the app ends): never a pass
        Simulated d;
        gpu::Painter p(d);
        enhance::Stop stop{true};
        gpu::consolecheck::Parts parts;
        parts.motion = false;
        const Outcome o = gpu::consolecheck::run(p, stop, W, H, parts);
        REQUIRE(!o.passed && o.problem == Problem::Incomplete && !p.usable() && d.inUse() == 0);
    }
    printf("%s: %ld checks, %ld failures\n", failures ? "FAIL" : "PASS", (long) checks, (long) failures);
    return failures ? 1 : 0;
}

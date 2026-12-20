// 1.0.1: PC test of src/player/gpu/console_check.* with NG9's simulated graphics processor (tests/v7-ng9/
// test_motion_engine.cpp, included whole: it runs the real packets with the motion search and drawing programs and
// can refuse, hang, give a wrong vector or a wrong pixel, or have no driver). Restoration is checked with NG6's in
// test_console_check.cpp. It proves nothing about any PS4's graphics processor.

#define main ng9_test_motion_engine_main
#include "../v7-ng9/test_motion_engine.cpp"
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
        parts.restoration = false;   // NG9's simulated graphics processor has no restoration programs
        const Outcome o = gpu::consolecheck::run(p, stop, w, h, parts);
        REQUIRE(!p.usable() && !p.checking());   // left closed in every case
        return o;
    }

    int wholeFailures = 0;   // NATIVE6

    void fails(Simulated &d, Problem want, const char *what, const char *part) {
        const Outcome o = check(d);
        // NATIVE6: the drawing's failure fails the check; the motion search's alone leaves the drawing open
        const bool whole = !o.passed && o.problem == want && o.detail.find(part) != std::string::npos;
        const bool motionOnly = o.passed && o.motionFailed && !o.restorationFailed
                                && gpugate::classify(o.partDetail) == want && o.partDetail.find(part) != std::string::npos;
        if (!whole && !motionOnly) {
            printf("%s: %s (wanted %s)\n", what, gpu::consolecheck::describe(o).c_str(), gpugate::problemName(want));
        }
        REQUIRE(whole || motionOnly);
        const gpugate::Decision dec = gpugate::decide(
                {"12.50", false}, gpugate::Record::parse(gpu::consolecheck::record(o, "B", {"12.50", false}).text()), "B",
                false);
        if (whole) {
            REQUIRE(!dec.open && dec.why == gpugate::Why::CheckFailed && dec.canCheck && !dec.autoCheck);
        } else {
            wholeFailures--;
            REQUIRE(dec.open && !dec.motion && dec.restoration && !dec.autoCheck);
        }
        wholeFailures++;
    }
}

int main() {
    for (const int size: {0, 1}) {
        Simulated d;
        const Outcome o = size ? check(d, 1920, 1080) : check(d);
        printf("pass %s: %s\n", size ? "1920x1080" : "320x184", gpu::consolecheck::describe(o).c_str());
        REQUIRE(o.passed && o.problem == Problem::None);
        REQUIRE(o.drawn >= (uint64_t) gpu::Painter::CHECKS && o.searched >= (uint64_t) gpu::Painter::MOTION_CHECKS);
        REQUIRE(o.restored == 0 && d.inUse() == 0 && d.firstProblem().empty());
    }
    {
        Simulated d;
        d.noDriver = true;
        fails(d, Problem::Start, "no driver", "no driver");
    }
    for (int at: {1, 4, 30}) {
        Simulated d;
        d.refuseAt = at;
        fails(d, Problem::Refused, "refused", "refused");
    }
    for (int at: {1, 6, 40}) {
        Simulated d;
        d.hangAt = at;
        fails(d, Problem::Hang, "hang", "did not end");
    }
    wholeFailures = 0;
    for (int at: {1, 3, 8}) {   // a wrong vector of the search (its own checks): NATIVE6: the search alone is off
        Simulated d;
        d.wrongMotionAt = at;
        fails(d, Problem::Wrong, "wrong vector", "wrong");
    }
    printf("wrong vector: %d of 3 failed the whole check (the rest: the motion search alone on the processor)\n",
           wholeFailures);
    for (int at: {1, 10, 24}) {   // a wrong pixel of the drawing
        Simulated d;
        d.wrongAt = at;
        fails(d, Problem::Wrong, "wrong pixel", "wrong");
    }
    printf("%s: %ld checks, %ld failures\n", failures ? "FAIL" : "PASS", (long) checks, (long) failures);
    return failures ? 1 : 0;
}

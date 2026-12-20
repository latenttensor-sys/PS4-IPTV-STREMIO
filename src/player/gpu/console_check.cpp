// 1.0.1: see console_check.h

#include "console_check.h"

#include <memory>
#include <new>

#include "../../platform/clock.h"
#include "../../platform/log.h"
#include "../enhance/image.h"
#include "../enhance/motion.h"
#include "../enhance/restoration.h"
#include "painter.h"
#include "warm_up.h"

namespace gpu::consolecheck {

    namespace {
        // the warm-up's pairs and phases (warm_up.cpp): each pair of the three pictures, both ways
        constexpr int PAIRS[6][2] = {{0, 1}, {1, 2}, {0, 2}, {1, 0}, {2, 1}, {2, 0}};
        constexpr double PHASES[] = {0.25, 0.5, 0.75};

        void fail(Outcome &o, gpugate::Problem fallback, const std::string &reason) {
            o.passed = false;
            const gpugate::Problem p = gpugate::classify(reason);
            o.problem = p == gpugate::Problem::None || p == gpugate::Problem::Other ? fallback : p;
            o.detail = reason.substr(0, gpugate::Record::DETAIL_MAX);
        }
    }

    Outcome run(Painter &painter, const enhance::Stop &stop, int width, int height, Parts parts) {
        const double started = clockx::monotonic();
        Outcome o;
        auto took = [&] { return (int) ((clockx::monotonic() - started) * 1000); };
        painter.setMotionSearch(parts.motion);
        std::string error;
        if (!painter.open(error)) {
            fail(o, gpugate::Problem::Start, error.empty() ? "the graphics processor could not be opened" : error);
            o.ms = took();
            return o;
        }
        bool memory = true;
        {
            enhance::Buffer pictures[warmup::SCENE_PICTURES];
            enhance::Pyramid small[warmup::SCENE_PICTURES];
            enhance::Buffer out;
            std::unique_ptr<enhance::PairMotion> motion;
            try {
                motion.reset(new enhance::PairMotion());
                memory = warmup::scene(width, height, pictures, small) && motion->resize(width, height)
                         && out.resize(width, height);
            } catch (const std::bad_alloc &) {
                memory = false;
            }
            // the drawing and the motion search: until both have compared their first pictures and pairs
            for (int n = 0; memory && n < MAX_PAIRS && painter.checking() && !stop.load(); n++) {
                const int a = PAIRS[n % 6][0], b = PAIRS[n % 6][1];
                enhance::Effort effort = enhance::effortOf(enhance::Quality::High);   // playback's fixed quality
                effort.broadcast = (n & 1) != 0;   // live and sports pictures as well
                const bool scene = motion->analyse(pictures[a].image(), small[a], pictures[b].image(), small[b], effort,
                                                   &stop, painter.motion());
                for (double phase: PHASES) {
                    if (!scene || stop.load()) {
                        break;
                    }
                    motion->render(pictures[a].image(), pictures[b].image(), phase, out.image(), &stop, &painter);
                }
            }
            // Picture Restoration at its strongest (both of its stages), on the same pictures
            restoration::Levels most;
            most.smooth = 3;
            most.block = 2;
            const restoration::Strength strongest = restoration::strengthOf(most, width, height);
            for (int n = 0; parts.restoration && memory && n < RESTORE_PICTURES && !stop.load() && painter.usable(); n++) {
                enhance::RestoreJob job;
                job.from = pictures[n % warmup::SCENE_PICTURES].image();
                job.out = out.image();
                job.strength = strongest;
                if (!painter.restore(job, &stop)) {
                    break;
                }
            }
        }
        const PainterStats d = painter.stats();
        const MotionStats m = painter.motionStats();
        const RestoreStats r = painter.restoreStats();
        o.drawn = d.compared;
        o.searched = m.compared;
        o.restored = r.compared;
        o.slow = d.state == PainterState::Slow || m.state == MotionState::Slow;
        o.passed = true;
        auto part = [&](bool &failed, const std::string &why) {   // NATIVE6: that part alone
            failed = true;
            if (o.partDetail.empty()) {
                o.partDetail = why.substr(0, gpugate::Record::DETAIL_MAX);
            }
        };
        if (d.state == PainterState::Broken) {
            fail(o, gpugate::Problem::Other, "drawing: " + d.reason);
        } else if (!memory) {
            fail(o, gpugate::Problem::Memory, "no memory for the test pictures");
        } else if (stop.load()) {
            fail(o, gpugate::Problem::Incomplete, "stopped: the app is ending");
        } else if (d.state == PainterState::Checking) {
            fail(o, gpugate::Problem::Incomplete,
                 diag::format("not finished: drawing %llu of %d compared", (unsigned long long) d.compared,
                              Painter::CHECKS));
        } else {
            // NATIVE6: the drawing passed; the motion search and restoration each on its own
            if (parts.motion && m.state == MotionState::Broken) {
                part(o.motionFailed, "motion search: " + m.reason);
            } else if (parts.motion && m.state == MotionState::Off) {
                part(o.motionFailed, "the motion search did not open: " + m.reason);
            } else if (parts.motion && m.state == MotionState::Checking) {
                part(o.motionFailed, diag::format("motion search not finished: %llu of %d compared",
                                                  (unsigned long long) m.compared, Painter::MOTION_CHECKS));
            }
            if (parts.restoration && r.state == RestoreState::Broken) {
                part(o.restorationFailed, "restoration: " + r.reason);
            } else if (parts.restoration && r.state != RestoreState::Working) {
                part(o.restorationFailed, diag::format("restoration not finished: %llu of %d compared",
                                                       (unsigned long long) r.compared, Painter::RESTORE_CHECKS));
            }
        }
        if (!painter.close() && o.passed) {
            fail(o, gpugate::Problem::Hang, "earlier work did not end: its memory is kept");
        }
        o.ms = took();
        return o;
    }

    gpugate::Record record(const Outcome &o, const std::string &build, const gpugate::Console &c) {
        gpugate::Record r;
        r.build = build;
        r.firmware = c.firmware;
        r.pro = c.pro;
        r.result = o.passed ? gpugate::Result::Passed : gpugate::Result::Failed;
        r.problem = o.passed ? gpugate::Problem::None
                             : o.problem == gpugate::Problem::None ? gpugate::Problem::Other : o.problem;
        r.detail = o.passed ? (!o.partDetail.empty() ? o.partDetail : o.slow ? "passed; slow meanwhile" : "") : o.detail;
        r.motion = o.passed && o.motionFailed ? gpugate::PartResult::Failed : gpugate::PartResult::Ok;
        r.restoration = o.passed && o.restorationFailed ? gpugate::PartResult::Failed : gpugate::PartResult::Ok;
        r.drawn = o.drawn;
        r.searched = o.searched;
        r.restored = o.restored;
        r.ms = o.ms;
        return r;
    }

    std::string describe(const Outcome &o) {
        return diag::format("%s in %d ms: drawing %llu, motion search %llu, restoration %llu compared equal%s%s%s%s%s",
                            o.passed ? "passed" : "FAILED", o.ms, (unsigned long long) o.drawn,
                            (unsigned long long) o.searched, (unsigned long long) o.restored,
                            o.slow ? "; slow meanwhile" : "", o.passed ? "" : "; ",
                            o.passed ? "" : (std::string(gpugate::problemName(o.problem)) + ": " + o.detail).c_str(),
                            o.passed && !o.partDetail.empty() ? "; on the processor instead: " : "",
                            o.passed ? o.partDetail.c_str() : "");
    }
}

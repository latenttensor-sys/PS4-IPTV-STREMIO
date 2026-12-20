// PC test: src/player/gpu/paint.cl compiled as C++ draws the same bytes as the processor's code, for the pictures and
// vectors that PairMotion really produces and for random ones. The buffers have exactly the size the GPU gets, so ASan
// finds every access outside of them. This says nothing about the PS4's GPU itself.

#include "host_cl.h"

#include "select_emulate.h"   // NATIVE5

#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "../../src/player/enhance/motion.h"

using namespace enhance;

static long checks = 0, failures = 0;
#define REQUIRE(x) do { checks++; if (!(x)) { failures++; if (failures < 20) \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

static std::mt19937 rng(11);

struct Frame {
    Image image;
    std::vector<uint8_t> bytes;

    Frame(int w, int h) : bytes((size_t) (w * h + 2 * (w / 2) * ((h + 1) / 2))) {
        uint8_t *at = bytes.data();
        for (int i = 0; i < 3; i++) {
            Plane &p = image.p[i];
            p.width = p.stride = i ? w / 2 : w;
            p.height = i ? (h + 1) / 2 : h;
            p.data = at;
            at += p.stride * p.height;
        }
    }
};

static long long elsewhere[4] = {};   // trust 0, between, overlap, stationary: what the cases covered
static long long modesSeen[5] = {};   // NATIVE5 (FINE5): blocks of each mode, held graphics
static long long selectedJobs = 0, selectChecks = 0;   // NATIVE5: pictures chosen by select.cl, compared

// NATIVE5: the choice as the graphics processor makes it (select_emulate.h), counted
static void choose(const PaintJob &job, std::vector<uint32_t> &blocks) {
    hostsel::emulate(job, blocks);
    for (size_t i = 0; i < blocks.size(); i++) REQUIRE(blocks[i] != 0xa5a5a5a5u);   // every block word written
    selectedJobs++;
}

// the picture exactly as the GPU would draw it, into its own buffers
static void draw(const PaintJob &job, Frame &result) {
    std::vector<uint32_t> blocks((size_t) (job.cols * job.rows) * 2);
    if (job.select) {
        choose(job, blocks);
        for (size_t i = 0; i < blocks.size() / 2; i++) {
            modesSeen[(blocks[2 * i + 1] >> 8) & 3]++;
            modesSeen[4] += (blocks[2 * i + 1] >> 8 & 4) != 0;
        }
    }
    for (size_t i = 0; i < blocks.size() / 2 && !job.select; i++) {
        const Vector v = job.vectors[i];
        blocks[2 * i] = ((uint32_t) (uint16_t) v.x) | (uint32_t) (uint16_t) v.y << 16;
        blocks[2 * i + 1] = job.trust[i] | (job.modes ? (uint32_t) job.modes[i] << 8 : job.stationary[i] ? 256u : 0u);
        elsewhere[0] += job.trust[i] == 0;
        elsewhere[1] += job.trust[i] > 0 && job.trust[i] < 16;
        elsewhere[3] += job.broadcast && !job.modes && job.stationary[i];
        if (job.modes) {
            modesSeen[job.modes[i] & 3]++;
            modesSeen[4] += (job.modes[i] & 4) != 0;
        }
        if (i % (size_t) job.cols != 0) {
            const Vector o = job.vectors[i - 1];
            elsewhere[2] += std::abs(v.x - o.x) > 2 || std::abs(v.y - o.y) > 2;
        }
    }
    for (int plane = 0; plane < 3; plane++) {
        const Plane &a = job.from.p[plane], &b = job.to.p[plane], &o = result.image.p[plane];
        const uint32_t pitch = (uint32_t) (o.width + 15) & ~15u;
        std::vector<uint8_t> from((size_t) pitch * (size_t) a.height), to(from.size());
        std::vector<uint32_t> out(from.size() / 4, 0xa5a5a5a5u);
        for (int y = 0; y < o.height; y++) {
            memcpy(&from[(size_t) y * pitch], a.row(y), (size_t) o.width);
            memcpy(&to[(size_t) y * pitch], b.row(y), (size_t) o.width);
        }
        const uint32_t words = (uint32_t) o.width / 4;
        const uint32_t flags = (job.nearIsFrom ? 1u : 0u) | (job.overlap ? 2u : 0u) | (job.broadcast ? 4u : 0u)
                               | (job.modes || job.select ? 8u : 0u);
        for (int part = 0; part < 4; part++) {   // in slices, like the player
            const uint32_t first = (uint32_t) (o.height * part / 4), end = (uint32_t) (o.height * (part + 1) / 4);
            // NATIVE5-FIX1: as the painter sends it (FINE5 brightness: rows in pairs from an even one)
            const uint32_t groupsY = (flags & 8u) != 0 && plane == 0 ? (end - (first & ~1u) + 1) / 2 : end - first;
            hostcl::dispatch((words + 63) / 64, groupsY, [&] {
                // NATIVE5-FIX5: FINE5 (NATIVE5's drawing) is its own program, paint5; NATIVE4's stays paint
                ((flags & 8u) != 0 ? hostcl::paint5 : hostcl::paint)(
                        from.data(), to.data(), blocks.data(), out.data(), pitch, (uint32_t) o.width, (uint32_t) o.height,
                        words, (uint32_t) job.cols, (uint32_t) job.rows, plane != 0, job.phase, job.farWeight,
                        job.toWeight, flags, first);
            });
        }
        for (int y = 0; y < o.height; y++) {
            memcpy(o.row(y), reinterpret_cast<uint8_t *>(out.data()) + (size_t) y * pitch, (size_t) o.width);
            for (uint32_t w = words; w < pitch / 4; w++) {
                REQUIRE(out[(size_t) y * pitch / 4 + w] == 0xa5a5a5a5u);   // nothing beyond a row
            }
        }
    }
}

struct Simulated : PictureMaker {
    Frame *result = nullptr;
    bool use = false;
    bool selecting = false;   // NATIVE5: it makes the choice too; not used: compared (as the painter while it checks)
    int calls = 0, compares = 0;   // (not `checks`: REQUIRE counts that)

    bool selects() const override { return selecting; }

    Made paint(const PaintJob &job, const Stop *, int &token) override {
        calls++;
        draw(job, *result);
        if (use) {
            for (int i = 0; i < 3; i++) {
                for (int y = 0; y < job.out.p[i].height; y++) {
                    memcpy(job.out.p[i].row(y), result->image.p[i].row(y), (size_t) job.out.p[i].width);
                }
            }
        }
        token = 7;
        return use ? Made::Yes : job.select ? Made::Check : Made::No;
    }

    void checked(const PaintJob &job, int token, bool complete) override {
        compares++;
        REQUIRE(token == 7 && complete && job.select);
        bool equal = true;
        for (int i = 0; i < 3; i++) {
            for (int y = 0; y < job.out.p[i].height; y++) {
                equal = equal && memcmp(job.out.p[i].row(y), result->image.p[i].row(y), (size_t) job.out.p[i].width) == 0;
            }
        }
        REQUIRE(equal);
        REQUIRE(job.select->uncertain == job.select->expected);
        selectChecks++;
    }
};

// a textured background that moves, objects that move differently, a still corner, noise, and an area without a match
static void scene(Frame &f, int t, int kind) {
    const int w = f.image.p[0].width, h = f.image.p[0].height;
    for (int plane = 0; plane < 3; plane++) {
        const Plane &p = f.image.p[plane];
        const int s = plane ? 2 : 1;
        for (int y = 0; y < p.height; y++) {
            for (int x = 0; x < p.width; x++) {
                const double X = x * s - t * (kind == 1 ? 7.5 : 3.0), Y = y * s - t * (kind == 2 ? 4.5 : 1.0);
                double v = 120 + 50 * std::sin(X * 0.21 + plane) * std::cos(Y * 0.17) + 30 * std::sin((X + 2 * Y) * 0.05);
                const double ox = x * s - (w * 0.4 + t * 13.0), oy = y * s - (h * 0.5 - t * 6.0);
                if (ox * ox + oy * oy < 900) {
                    v = 200 + 40 * std::sin(ox * 0.6) * std::sin(oy * 0.5);
                }
                if (x * s < 96 && y * s < 48) {
                    v = ((x * s / 6 + y * s / 5) & 1) ? 235 : 20;   // a scoreboard
                }
                if (kind == 3 && x * s > w * 5 / 6) {
                    v = (double) (rng() & 255);                     // no match at all
                }
                p.row(y)[x] = (uint8_t) std::min(255.0, std::max(0.0, v + (double) (rng() % 5)));
            }
        }
    }
}

static bool same(const Frame &a, const Frame &b) { return a.bytes == b.bytes; }

static void realPictures(int w, int h) {
    for (int kind = 0; kind < 4; kind++) {
        Frame a(w, h), b(w, h), cpu(w, h), gpu(w, h), used(w, h);
        scene(a, 0, kind);
        scene(b, 1, kind);
        Pyramid pa, pb;
        REQUIRE(pa.resize(w, h) && pb.resize(w, h));
        pa.build(a.image.p[0]);
        pb.build(b.image.p[0]);
        for (int q = 0; q < QUALITIES; q++) {
            for (bool broadcast: {false, true}) {
                Effort effort = effortOf((Quality) q);
                effort.broadcast = broadcast;
                PairMotion motion;
                REQUIRE(motion.resize(w, h));
                if (!motion.analyse(a.image, pa, b.image, pb, effort)) {
                    REQUIRE(!"every scene must give a pair");
                    continue;
                }
                for (double phase: {0.5, 0.2, 0.4, 0.417, 0.6, 0.834, 0.004, 0.996}) {
                    if (effort.select) {   // NATIVE5: the choice on the "GPU" too, compared, then used
                        Frame alone(w, h);
                        const bool here = motion.render(a.image, b.image, phase, alone.image);
                        Simulated maker;
                        maker.result = &gpu;
                        maker.selecting = true;
                        const bool ok = motion.render(a.image, b.image, phase, cpu.image, nullptr, &maker);
                        // no call: nothing is made at this moment (render() ends before the choice)
                        REQUIRE(ok == here && maker.calls == maker.compares && maker.calls <= 1 && !motion.madeElsewhere());
                        if (!(ok == here && maker.calls == maker.compares && maker.calls <= 1) && failures < 4) {
                            printf("  phase %.3f: here %d ok %d calls %d checks %d elsewhere %d\n", phase, here, ok,
                                   maker.calls, maker.compares, motion.madeElsewhere());
                        }
                        REQUIRE(!ok || same(cpu, alone));
                        if (maker.calls == 1) {
                            maker.use = true;
                            maker.calls = 0;
                            const bool used2 = motion.render(a.image, b.image, phase, used.image, nullptr, &maker);
                            REQUIRE(used2 == here && maker.calls == 1 && maker.compares == 1);
                            REQUIRE(!used2 || (motion.madeElsewhere() && same(alone, used)));
                        }
                    }
                    Simulated maker;
                    maker.result = &gpu;
                    // refused: the processor draws the picture, with the same job
                    const bool ok = motion.render(a.image, b.image, phase, cpu.image, nullptr, &maker);
                    REQUIRE(!motion.madeElsewhere());
                    REQUIRE(maker.calls == (ok ? 1 : 0));
                    if (!ok) {
                        continue;
                    }
                    REQUIRE(same(cpu, gpu));
                    maker.use = true;
                    REQUIRE(motion.render(a.image, b.image, phase, used.image, nullptr, &maker));
                    REQUIRE(motion.madeElsewhere() && same(cpu, used));
                    REQUIRE(motion.render(a.image, b.image, phase, used.image) && !motion.madeElsewhere());
                }
            }
        }
    }
}

int main() {
    realPictures(320, 180);
    realPictures(448, 272);
    realPictures(360, 202);   // blocks that reach over the edges, colour planes with an odd number of rows
    printf("covered blocks: %lld without trust, %lld partly, %lld at edges, %lld still\n", elsewhere[0], elsewhere[1],
           elsewhere[2], elsewhere[3]);
    for (long long n: elsewhere) {
        REQUIRE(n > 0);
    }
    printf("NATIVE5 blocks: %lld both, %lld from, %lld to, %lld sides, %lld held\n", modesSeen[0], modesSeen[1],
           modesSeen[2], modesSeen[3], modesSeen[4]);
    REQUIRE(modesSeen[0] > 0 && modesSeen[1] > 0 && modesSeen[2] > 0 && modesSeen[4] > 0);
    printf("NATIVE5 choice: %lld pictures chosen as select.cl does, %lld compared like the painter\n", selectedJobs,
           selectChecks);
    REQUIRE(selectedJobs > 0 && selectChecks > 0);
    printf("%s paint: %ld checks, %ld failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}

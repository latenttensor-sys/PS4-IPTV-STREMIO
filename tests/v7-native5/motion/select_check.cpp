// NATIVE5: the graphics processor's choice (select.cl as C++, tests/gpu-lab/select_emulate.h) must be exactly
// Selection::choose()'s on real pictures: every block's vector, trust and mode, and the count of uncertain blocks.
// select_check <clip.yuv> <width> <height> <pairs> [step] [broadcast]: consecutive pairs (step source pictures apart), 9 moments
// each (the 24 -> 60 and 50 -> 60 ones, and 1/256 from either end).
#include <cstdio>
#include <cstdlib>
#include <vector>
#define private public   // the processor's choice after the comparison (Selection::vectors() etc. are public; the
                         // PairMotion member is not)
#include "player/enhance/motion.h"
#undef private
#include "../../gpu-lab/select_emulate.h"
using namespace enhance;

static bool readFrame(FILE *f, const Image &im) {
    for (int i = 0; i < 3; i++)
        for (int y = 0; y < im.p[i].height; y++)
            if (fread(im.p[i].row(y), 1, (size_t) im.p[i].width, f) != (size_t) im.p[i].width) return false;
    return true;
}

struct Maker : PictureMaker {
    std::vector<uint32_t> blocks;
    long uncertain = -1, expected = -1;
    int calls = 0;
    bool selects() const override { return true; }
    Made paint(const PaintJob &job, const Stop *, int &token) override {
        calls++;
        if (!job.select) return Made::No;
        hostsel::emulate(job, blocks);
        uncertain = job.select->uncertain;
        token = 1;
        return Made::Check;   // the processor chooses and draws as well
    }
    void checked(const PaintJob &job, int, bool) override { expected = job.select->expected; }
};

int main(int argc, char **argv) {
    if (argc < 5) return 2;
    const int w = atoi(argv[2]), h = atoi(argv[3]), pairs = atoi(argv[4]), step = argc > 5 ? atoi(argv[5]) : 1;
    Effort effort = effortOf(Quality::High);
    effort.broadcast = argc > 6 && atoi(argv[6]) != 0;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    Buffer A, B, O;
    Pyramid pa, pb;
    if (!A.resize(w, h) || !B.resize(w, h) || !O.resize(w, h) || !pa.resize(w, h) || !pb.resize(w, h)) return 2;
    PairMotion motion;
    if (!motion.resize(w, h) || !readFrame(f, B.image())) return 2;
    long pictures = 0, wrong = 0;
    for (int n = 0; n < pairs; n++) {
        std::swap(A, B);
        bool ok = true;
        for (int s = 0; s < step && ok; s++) ok = readFrame(f, B.image());
        if (!ok) break;
        pa.build(A.image().p[0]);
        pb.build(B.image().p[0]);
        if (!motion.analyse(A.image(), pa, B.image(), pb, effort)) continue;   // a cut
        for (int p256: {51, 102, 154, 205, 102 + 1, 128, 1, 255, 213}) {
            Maker maker;
            const bool made = motion.render(A.image(), B.image(), p256 / 256.0, O.image(), nullptr, &maker);
            (void) made;
            if (maker.calls == 0) continue;
            pictures++;
            const Selection &sel = motion.selection;
            const size_t N = (size_t) (sel.columns() * sel.rows());
            long bad = maker.uncertain != maker.expected;
            for (size_t k = 0; k < N; k++) {
                const Vector v = sel.vectors()[k];
                const uint32_t word = (uint32_t) (uint16_t) v.x | (uint32_t) (uint16_t) v.y << 16;
                const uint32_t info = (uint32_t) sel.trust()[k] | (uint32_t) sel.modes()[k] << 8;
                if (maker.blocks[2 * k] != word || maker.blocks[2 * k + 1] != info) {
                    if (wrong + bad < 5)
                        printf("pair %d p %d block %zu: GPU %08x %03x, processor %08x %03x\n", n, p256, k,
                               maker.blocks[2 * k], maker.blocks[2 * k + 1], word, info);
                    bad++;
                }
            }
            wrong += bad;
        }
    }
    printf("%s %s: %ld pictures, %ld differences\n", wrong ? "FAIL" : "ok", argv[1], pictures, wrong);
    return wrong != 0;
}

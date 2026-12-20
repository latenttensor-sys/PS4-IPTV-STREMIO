// NATIVE5: paint5Rows (tiles, SIMD) must draw exactly what paint5RowsReference (one pixel at a time) defines.
// paint_check <clip.yuv> <width> <height> [rounds]: random vectors, modes and trust over real pictures.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "player/enhance/motion.h"
using namespace enhance;
static bool readFrame(FILE *f, const Image &im) {
    for (int i = 0; i < 3; i++) for (int y = 0; y < im.p[i].height; y++) if (fread(im.p[i].row(y), 1, (size_t) im.p[i].width, f) != (size_t) im.p[i].width) return false;
    return true;
}
int main(int argc, char **argv) {
    if (argc < 4) return 2;
    const int w = atoi(argv[2]), h = atoi(argv[3]), rounds = argc > 4 ? atoi(argv[4]) : 40;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    Buffer A, B, O1, O2;
    if (!A.resize(w, h) || !B.resize(w, h) || !O1.resize(w, h) || !O2.resize(w, h)) return 2;
    if (!readFrame(f, A.image()) || !readFrame(f, B.image()) || !readFrame(f, B.image())) return 2;
    const int fc = (w + 15) / 16 * 2, fr = (h + 15) / 16 * 2;
    std::mt19937 rng(7);
    long bad = 0;
    for (int round = 0; round < rounds; round++) {
        std::vector<Vector> v((size_t) (fc * fr));
        std::vector<uint8_t> m(v.size()), t(v.size());
        const int style = round % 4;   // 0 smooth field, 1 random, 2 extreme, 3 mostly uniform
        Vector base; base.x = (int16_t) (rng() % 81 - 40); base.y = (int16_t) (rng() % 41 - 20);
        for (size_t i = 0; i < v.size(); i++) {
            Vector q = base;
            if (style == 1 || (style == 0 && rng() % 5 == 0)) { q.x = (int16_t) (rng() % 201 - 100); q.y = (int16_t) (rng() % 101 - 50); }
            if (style == 2) { q.x = (int16_t) (rng() % 1601 - 800); q.y = (int16_t) (rng() % 801 - 400); }
            if (style == 3 && rng() % 20 == 0) q.x += 3;
            v[i] = q;
            m[i] = (uint8_t) (rng() % 10 < 7 ? 0 : rng() % 3) | (rng() % 8 == 0 ? MODE_HOLD : 0);
            t[i] = (uint8_t) (style == 3 ? 16 : rng() % 3 == 0 ? rng() % 17 : 16);
        }
        const int p = 1 + (int) (rng() % 255);
        const bool nearA = p <= 128;
        const int farW = nearA ? (p * 16 + 128) / 256 : ((256 - p) * 16 + 128) / 256, toW = (p * 16 + 128) / 256;
        for (int bc = 0; bc < 2; bc++) {
            PaintJob job{A.image(), B.image(), O1.image(), v.data(), t.data(), nullptr, fc, fr, p, std::min(8, farW), toW, nearA, true, bc != 0, true, nullptr};
            job.modes = m.data();
            PaintJob ref = job;
            PaintJob j2{A.image(), B.image(), O2.image(), v.data(), t.data(), nullptr, fc, fr, p, std::min(8, farW), toW, nearA, true, bc != 0, true, nullptr};
            j2.modes = m.data();
            const int split = (int) (rng() % 7) * 16;   // two calls, split at a row of 16
            paint5Rows(job, 0, split); paint5Rows(job, split, h);
            paint5RowsReference(j2, 0, h);
            (void) ref;
            for (int i = 0; i < 3; i++) for (int y = 0; y < O1.image().p[i].height; y++)
                for (int x = 0; x < O1.image().p[i].width; x++)
                    if (O1.image().p[i].row(y)[x] != O2.image().p[i].row(y)[x]) {
                        if (bad < 5) printf("round %d plane %d (%d,%d): %d != %d\n", round, i, x, y, O1.image().p[i].row(y)[x], O2.image().p[i].row(y)[x]);
                        bad++;
                    }
        }
    }
    printf("%s: %ld different bytes in %d rounds\n", bad ? "FAIL" : "ok", bad, rounds);
    return bad != 0;
}

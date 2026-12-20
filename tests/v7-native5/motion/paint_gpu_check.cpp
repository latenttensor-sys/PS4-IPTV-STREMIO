// NATIVE5-FIX1: gpu/paint.cl's FINE5 drawing (as C++, tests/gpu-lab/host_cl.h) must draw exactly what
// paint5RowsReference (one pixel at a time) defines: random vectors (smooth, random, extreme, nearly uniform), modes,
// trust and moments over real pictures, broadcast on and off, every plane, cut into slices at random rows (also odd
// ones, as the 4 x 2 pixel items must handle). paint_gpu_check <clip.yuv> <width> <height> [rounds]
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "player/enhance/motion.h"
#ifndef HOST_CL_FILE
#define HOST_CL_FILE "../../src/player/gpu/paint.cl"
#endif
#include "../../gpu-lab/host_cl.h"
using namespace enhance;
static bool readFrame(FILE *f, const Image &im) {
    for (int i = 0; i < 3; i++) for (int y = 0; y < im.p[i].height; y++) if (fread(im.p[i].row(y), 1, (size_t) im.p[i].width, f) != (size_t) im.p[i].width) return false;
    return true;
}
int main(int argc, char **argv) {
    if (argc < 4) return 2;
    const int w = atoi(argv[2]), h = atoi(argv[3]), rounds = argc > 4 ? atoi(argv[4]) : 24;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    Buffer A, B, O;
    if (!A.resize(w, h) || !B.resize(w, h) || !O.resize(w, h)) return 2;
    if (!readFrame(f, A.image()) || !readFrame(f, B.image()) || !readFrame(f, B.image())) return 2;
    const int fc = (w + 15) / 16 * 2, fr = (h + 15) / 16 * 2;
    std::mt19937 rng(11);
    long bad = 0, bytes = 0;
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
        const int p = round == 0 ? 1 : round == 1 ? 255 : 1 + (int) (rng() % 255);
        const bool nearA = p <= 128;
        const int farW = nearA ? (p * 16 + 128) / 256 : ((256 - p) * 16 + 128) / 256, toW = (p * 16 + 128) / 256;
        for (int bc = 0; bc < 2; bc++) {
            PaintJob ref{A.image(), B.image(), O.image(), v.data(), t.data(), nullptr, fc, fr, p, std::min(8, farW), toW, nearA, true, bc != 0, true, nullptr};
            ref.modes = m.data();
            paint5RowsReference(ref, 0, h);
            std::vector<uint32_t> blocks(v.size() * 2);
            for (size_t i = 0; i < v.size(); i++) {
                blocks[2 * i] = (uint32_t) (uint16_t) v[i].x | (uint32_t) (uint16_t) v[i].y << 16;
                blocks[2 * i + 1] = t[i] | (uint32_t) m[i] << 8;
            }
            const uint32_t flags = (nearA ? 1u : 0u) | 2u | (bc ? 4u : 0u) | 8u;
            for (int plane = 0; plane < 3; plane++) {
                const Plane &a = A.image().p[plane], &b = B.image().p[plane], &o = O.image().p[plane];
                const uint32_t pitch = (uint32_t) (o.width + 15) & ~15u, words = (uint32_t) o.width / 4;
                std::vector<uint32_t> fromW((size_t) pitch * o.height / 4), toW2(fromW.size()), out(fromW.size(), 0xa5a5a5a5u);
                auto *from = reinterpret_cast<uint8_t *>(fromW.data()), *to = reinterpret_cast<uint8_t *>(toW2.data());
                for (int y = 0; y < o.height; y++) {
                    memcpy(from + (size_t) y * pitch, a.row(y), (size_t) o.width);
                    memcpy(to + (size_t) y * pitch, b.row(y), (size_t) o.width);
                }
                // slices: the player's (whole block rows) or random rows
                int cuts[5] = {0, 0, 0, 0, o.height};
                for (int c = 1; c < 4; c++) cuts[c] = round % 2 ? o.height * c / 4 / 8 * 8 : (int) (rng() % (uint32_t) o.height);
                std::sort(cuts, cuts + 5);
                for (int part = 0; part < 4; part++) {
                    const uint32_t first = (uint32_t) cuts[part], end = (uint32_t) cuts[part + 1];
                    if (first >= end) continue;
                    // as the painter sends it (painter.cpp sendSlice): brightness in pairs of rows from an even one;
                    // NATIVE5-FIX5: FINE5 is paint5's program
                    const uint32_t groupsY = plane == 0 ? (end - (first & ~1u) + 1) / 2 : end - first;
                    hostcl::dispatch((words + 63) / 64, groupsY, [&] {
                        hostcl::paint5(from, to, blocks.data(), out.data(), pitch, (uint32_t) o.width, (uint32_t) o.height,
                                      words, (uint32_t) fc, (uint32_t) fr, plane != 0, p, std::min(8, farW), toW, flags, first);
                    });
                }
                for (int y = 0; y < o.height; y++) {
                    const uint8_t *got = reinterpret_cast<const uint8_t *>(out.data()) + (size_t) y * pitch;
                    for (int x = 0; x < o.width; x++, bytes++) {
                        if (got[x] != o.row(y)[x]) {
                            if (bad < 5) printf("round %d broadcast %d plane %d (%d,%d): GPU %d, processor %d\n", round, bc, plane, x, y, got[x], o.row(y)[x]);
                            bad++;
                        }
                    }
                    for (uint32_t x = words; x < pitch / 4; x++) {
                        if (out[(size_t) y * pitch / 4 + x] != 0xa5a5a5a5u) { if (bad < 5) printf("written beyond row %d\n", y); bad++; }
                    }
                }
            }
        }
    }
    printf("%s %s %dx%d: %ld different of %ld bytes in %d rounds\n", bad ? "FAIL" : "ok", argv[1], w, h, bad, bytes, rounds);
    return bad != 0;
}

// SPDX-License-Identifier: GPL-3.0-only
// PC test of the native compositor: src/native/compose.cl compiled as C++ (host_compose.h) against an independent
// floating-point model of the same pipeline, plus exact properties (layouts that must give identical pictures, the
// 2:1 box, passthrough codes, letterbox, UI blending, the card). Planes have exactly their size, so ASan finds every
// read outside them. Says nothing about the PS4's GPU: the native lab compares the GPU with this same code there.
#include "../../src/native/compose_tables.h"
#include "host_compose.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

static int checks = 0, failures = 0;
#define REQUIRE(x) do { checks++; if (!(x)) { failures++; if (failures < 30) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } } while (0)

static std::mt19937 rng(11);

// a 4:2:0 picture held as 10-bit values; written into any of the four layouts
struct Picture {
    int w, h;
    std::vector<uint16_t> y, u, v;
    Picture(int w_, int h_) : w(w_), h(h_), y((size_t) w_ * h_), u((size_t) ((w_ + 1) / 2) * ((h_ + 1) / 2)),
                              v(u.size()) {}
    int cw() const { return (w + 1) / 2; }
    int ch() const { return (h + 1) / 2; }
};

struct Layout {
    uint32_t fmt;
    std::vector<uint8_t> luma, c1, c2;
    uint32_t lumaPitch, chromaPitch;
};

static Layout layout(const Picture &p, bool interleaved, int bits, bool msb) {
    Layout l;
    l.fmt = native::sourceFormat(interleaved, bits, msb);
    const int bytes = bits > 8 ? 2 : 1;
    l.lumaPitch = (uint32_t) ((p.w * bytes + 3 + 60) & ~3);   // padded rows, like a decoder's
    l.chromaPitch = (uint32_t) ((p.cw() * bytes * (interleaved ? 2 : 1) + 3 + 28) & ~3);
    l.luma.assign((size_t) l.lumaPitch * p.h, 0xEE);
    l.c1.assign((size_t) l.chromaPitch * p.ch(), 0xEE);
    if (!interleaved) {
        l.c2.assign((size_t) l.chromaPitch * p.ch(), 0xEE);
    }
    auto put = [&](std::vector<uint8_t> &plane, uint32_t pitch, int x, int y, int step, int comp, uint16_t v10) {
        const size_t at = (size_t) y * pitch + (size_t) (x * step + comp) * bytes;
        if (bytes == 1) {
            plane[at] = (uint8_t) (v10 >> 2);
        } else {
            const uint16_t s = msb ? (uint16_t) (v10 << 6) : v10;
            plane[at] = (uint8_t) s;
            plane[at + 1] = (uint8_t) (s >> 8);
        }
    };
    for (int y = 0; y < p.h; y++) {
        for (int x = 0; x < p.w; x++) {
            put(l.luma, l.lumaPitch, x, y, 1, 0, p.y[(size_t) y * p.w + x]);
        }
    }
    for (int y = 0; y < p.ch(); y++) {
        for (int x = 0; x < p.cw(); x++) {
            const size_t i = (size_t) y * p.cw() + x;
            if (interleaved) {
                put(l.c1, l.chromaPitch, x, y, 2, 0, p.u[i]);
                put(l.c1, l.chromaPitch, x, y, 2, 1, p.v[i]);
            } else {
                put(l.c1, l.chromaPitch, x, y, 1, 0, p.u[i]);
                put(l.c2, l.chromaPitch, x, y, 1, 0, p.v[i]);
            }
        }
    }
    return l;
}

struct Out {
    int w, h, pitch;
    std::vector<uint32_t> words;
    Out(int w_, int h_) : w(w_), h(h_), pitch((w_ + 63) & ~63), words((size_t) pitch * h_, 0x12345678u) {}
};

static void compose(const Layout &l, const Picture &p, const native::Tables &t, Out &o, const native::Placement &pl,
                    uint32_t outFormat, const std::vector<uint32_t> *ui = nullptr) {
    const uint32_t groups = (uint32_t) (o.w + 63) / 64;
    nativecl::dispatchRows(groups, 0, (uint32_t) o.h, [&] {
        nativecl::compose(l.luma.data(), l.c1.data(), l.c2.empty() ? l.c1.data() : l.c2.data(), t.words.data(),
                          ui ? ui->data() : nullptr, o.words.data(), l.fmt, l.lumaPitch, l.chromaPitch,
                          (uint32_t) p.w, (uint32_t) p.h, pl.stepX, pl.stepY, pl.x, pl.y, pl.w, pl.h,
                          (uint32_t) o.pitch, (uint32_t) o.w, outFormat, pl.taps, ui ? (uint32_t) o.pitch : 0u);
    });
}

static void unpack(uint32_t word, uint32_t format, int c[3]) {
    if (format == native::NO_A2RGB10) {
        c[0] = (int) (word >> 20 & 1023), c[1] = (int) (word >> 10 & 1023), c[2] = (int) (word & 1023);
    } else if (format == native::NO_ARGB8) {
        c[0] = (int) (word >> 16 & 255), c[1] = (int) (word >> 8 & 255), c[2] = (int) (word & 255);
    } else {
        c[0] = (int) (word & 255), c[1] = (int) (word >> 8 & 255), c[2] = (int) (word >> 16 & 255);
    }
}

// ---- the independent model (floating point, no tables) ----------------------------------------------------------
static double sampleF(const std::vector<uint16_t> &pl, int w, int h, double x, double y) {
    const int x0 = (int) std::floor(x), y0 = (int) std::floor(y);
    const double fx = x - x0, fy = y - y0;
    auto at = [&](int xx, int yy) {
        xx = xx < 0 ? 0 : xx >= w ? w - 1 : xx;
        yy = yy < 0 ? 0 : yy >= h ? h - 1 : yy;
        return (double) pl[(size_t) yy * w + xx];
    };
    return (at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx) * (1 - fy) + (at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx) * fy;
}

static double cubicF(const std::vector<uint16_t> &pl, int w, int h, double x, double y) {
    const int x0 = (int) std::floor(x), y0 = (int) std::floor(y);
    auto weight = [](double d) {   // Keys, a = -0.5
        d = std::fabs(d);
        return d < 1 ? 1.5 * d * d * d - 2.5 * d * d + 1 : d < 2 ? -0.5 * d * d * d + 2.5 * d * d - 4 * d + 2 : 0.0;
    };
    double sum = 0, low = 1e9, high = -1e9;
    for (int j = -1; j < 3; j++) {
        for (int i = -1; i < 3; i++) {
            const int xx = std::min(std::max(x0 + i, 0), w - 1), yy = std::min(std::max(y0 + j, 0), h - 1);
            const double v = pl[(size_t) yy * w + xx];
            sum += v * weight(x - (x0 + i)) * weight(y - (y0 + j));
            if (i >= 0 && i < 2 && j >= 0 && j < 2) low = std::min(low, v), high = std::max(high, v);
        }
    }
    return std::min(std::max(sum, low), high);
}

static void modelPixel(const Picture &p, const native::Source &s, const native::Display &d, const native::Placement &pl,
                       int ox, int oy, double rgb10[3]) {
    const double stepX = pl.stepX / 65536.0, stepY = pl.stepY / 65536.0;
    const double sx = (ox - (int) pl.x + 0.5) * stepX - 0.5, sy = (oy - (int) pl.y + 0.5) * stepY - 0.5;
    const int n = pl.taps == 2 ? 2 : 1;
    double Y = 0, U = 0, V = 0;
    for (int t = 0; t < n * n; t++) {
        const double px = sx + (n > 1 ? ((t & 1) ? 0.25 : -0.25) * stepX : 0);
        const double py = sy + (n > 1 ? ((t & 2) ? 0.25 : -0.25) * stepY : 0);
        Y += pl.taps == 3 ? cubicF(p.y, p.w, p.h, px, py) : sampleF(p.y, p.w, p.h, px, py);
        U += sampleF(p.u, p.cw(), p.ch(), px / 2, py / 2 - 0.25);
        V += sampleF(p.v, p.cw(), p.ch(), px / 2, py / 2 - 0.25);
    }
    Y /= n * n, U /= n * n, V /= n * n;
    double kr = 0.2126, kb = 0.0722;
    if (s.matrix == native::Matrix::Bt2020) kr = 0.2627, kb = 0.0593;
    if (s.matrix == native::Matrix::Bt601) kr = 0.299, kb = 0.114;
    const double kg = 1 - kr - kb;
    const double yn = s.fullRange ? Y / 1023 : (Y - 64) / 876, cb = s.fullRange ? (U - 512) / 1023 : (U - 512) / 896,
            cr = s.fullRange ? (V - 512) / 1023 : (V - 512) / 896;
    double e[3] = {yn + 2 * (1 - kr) * cr, yn - 2 * kb * (1 - kb) / kg * cb - 2 * kr * (1 - kr) / kg * cr,
                   yn + 2 * (1 - kb) * cb};
    for (double &c: e) c = c < 0 ? 0 : c > 1 ? 1 : c;
    double gm[9];
    const bool gamut = native::gamutMatrix(s, d.pq, gm);   // NATIVE5: any primaries (checked apart: testPrimaries)
    double lw[3];
    native::lumaWeights(s, lw);
    const bool pass = !gamut && ((!d.pq && s.transfer == native::Transfer::Sdr) || (d.pq && s.transfer == native::Transfer::Pq));
    // into BT.709 on an SDR screen: towards grey of the same luminance from 0.95 of the way out, then a channel over 1
    auto squeeze = [](double c[3]) {
        double grey = 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
        const double far = grey > 0 ? std::min((grey - std::min(c[0], std::min(c[1], c[2]))) / grey, 64.0) : 0;
        if (far > 0.95) {
            const double keep = (0.95 + 0.05 * (far - 0.95) / (far - 0.9)) / far;
            for (int i = 0; i < 3; i++) c[i] = grey + keep * (c[i] - grey);
        }
        const double over = std::max(c[0], std::max(c[1], c[2]));
        if (over > 1) {
            const double scale = 0.25 + 0.75 / over;
            for (int i = 0; i < 3; i++) c[i] *= scale;
            grey *= scale;
            const double keep = std::max(1 - grey, 0.0) / (over * scale - grey);
            for (int i = 0; i < 3; i++) c[i] = grey + keep * (c[i] - grey);
        }
    };
    if (pass) {
        for (int i = 0; i < 3; i++) rgb10[i] = e[i] * 1023;
        return;
    }
    double lin[3];
    if (s.transfer != native::Transfer::Sdr) {   // by brightness, hue kept
        const bool hlg = s.transfer == native::Transfer::Hlg;
        for (int i = 0; i < 3; i++) {
            lin[i] = !hlg ? native::pqToNits(e[i]) : 1000 * (e[i] <= 0.5 ? e[i] * e[i] / 3 : (std::exp((e[i] - 0.55991073) / 0.17883277) + 0.28466892) / 12);
        }
        auto luma = [&] { return lw[0] * lin[0] + lw[1] * lin[1] + lw[2] * lin[2]; };
        if (hlg) {
            const double g = std::pow(luma() / 1000, 0.2);
            for (double &c: lin) c *= g;
        }
        if (d.pq) {
            for (int i = 0; i < 3; i++) rgb10[i] = native::nitsToPq(lin[i]) * 1023;
            return;
        }
        const double top = std::max(lin[0], std::max(lin[1], lin[2])), bright = 0.25 * luma() + 0.75 * top;
        const double g = bright > 0 ? native::bt2390(bright, hlg ? 1000 : s.peakNits > 0 ? s.peakNits : 1000, d.sdrPeakNits) / bright : 0;
        double c[3] = {lin[0] * g / d.sdrPeakNits, lin[1] * g / d.sdrPeakNits, lin[2] * g / d.sdrPeakNits};
        if (gamut) {
            const double r = c[0], gg = c[1], b = c[2];
            for (int i = 0; i < 3; i++) c[i] = gm[3 * i] * r + gm[3 * i + 1] * gg + gm[3 * i + 2] * b;
        }
        squeeze(c);
        for (int i = 0; i < 3; i++) rgb10[i] = std::pow(std::min(std::max(c[i], 0.0), 1.0), 1 / 2.2) * 1023;
        return;
    }
    for (int i = 0; i < 3; i++) {
        if (s.transfer == native::Transfer::Pq) {
            lin[i] = native::pqToNits(e[i]);
        } else {
            lin[i] = std::pow(e[i], 2.4) * (d.pq ? d.sdrWhiteNits : d.sdrPeakNits);
        }
    }
    double m[3] = {lin[0], lin[1], lin[2]};
    if (gamut) {
        for (int i = 0; i < 3; i++) m[i] = gm[3 * i] * lin[0] + gm[3 * i + 1] * lin[1] + gm[3 * i + 2] * lin[2];
    }
    const double ref = d.pq ? (s.transfer == native::Transfer::Sdr ? d.sdrWhiteNits : 10000) : d.sdrPeakNits;
    if (gamut && !d.pq) {   // NATIVE5: squeezed, not cut (relative to the SDR peak: LUT1 is clamped to it first)
        double c[3];
        for (int i = 0; i < 3; i++) c[i] = std::min(std::max(lin[i] / ref, 0.0), 1.0);
        for (int i = 0; i < 3; i++) m[i] = (gm[3 * i] * c[0] + gm[3 * i + 1] * c[1] + gm[3 * i + 2] * c[2]);
        squeeze(m);
        for (int i = 0; i < 3; i++) rgb10[i] = std::pow(std::min(std::max(m[i], 0.0), 1.0), 1 / 2.2) * 1023;
        return;
    }
    for (int i = 0; i < 3; i++) {
        double rel = m[i] / ref;
        rel = rel < 0 ? 0 : rel > 1 ? 1 : rel;
        rgb10[i] = (d.pq ? native::nitsToPq(rel * ref) : std::pow(rel, 1 / 2.2)) * 1023;
    }
}

static Picture natural(int w, int h, bool limited) {
    // smooth gradients plus mild noise: bilinear models agree; sharp edges would magnify rounding differences
    Picture p(w, h);
    std::uniform_int_distribution<int> noise(-6, 6);
    const int lo = limited ? 64 : 0, hi = limited ? 940 : 1023;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const int v = lo + (int) ((hi - lo) * (0.5 + 0.45 * std::sin(x * 0.013 + y * 0.007) * std::cos(y * 0.011)));
            p.y[(size_t) y * w + x] = (uint16_t) std::max(lo, std::min(hi, v + noise(rng)));
        }
    }
    for (int y = 0; y < p.ch(); y++) {
        for (int x = 0; x < p.cw(); x++) {
            p.u[(size_t) y * p.cw() + x] = (uint16_t) (512 + 300 * std::sin(x * 0.02 + y * 0.01));
            p.v[(size_t) y * p.cw() + x] = (uint16_t) (512 + 300 * std::cos(x * 0.017 - y * 0.013));
        }
    }
    return p;
}

static void testModel() {
    struct Case { int sw, sh, ow, oh; native::Source s; native::Display d; uint32_t out; int tol; };
    native::Source sdr, pq;
    pq.matrix = native::Matrix::Bt2020;
    pq.transfer = native::Transfer::Pq;
    pq.bt2020 = true;
    pq.peakNits = 1000;
    native::Source hlg = pq, pq4000 = pq;
    hlg.transfer = native::Transfer::Hlg;
    pq4000.peakNits = 4000;
    native::Display sdr8, sdr10, hdr;
    sdr10.eightBit = false;
    hdr.pq = true;
    auto given = [](native::Source s, std::initializer_list<double> xy) {
        std::copy(xy.begin(), xy.end(), s.primaries);
        return s;
    };
    const native::Source p3 = given(sdr, {0.680, 0.320, 0.265, 0.690, 0.150, 0.060, 0.3127, 0.3290});
    const native::Source dci = given(sdr, {0.680, 0.320, 0.265, 0.690, 0.150, 0.060, 0.314, 0.351});
    const native::Source ntsc = given(sdr, {0.670, 0.330, 0.210, 0.710, 0.140, 0.080, 0.310, 0.316});
    native::Source sdr2020 = sdr;
    sdr2020.bt2020 = true;
    sdr2020.matrix = native::Matrix::Bt2020;
    const native::Source pqP3 = given(pq, {0.680, 0.320, 0.265, 0.690, 0.150, 0.060, 0.3127, 0.3290});
    const Case cases[] = {
        {320, 180, 160, 90, sdr, sdr8, native::NO_ARGB8, 2},       // 2:1 SDR 8-bit (dither: +-1 code of 8 bits)
        {320, 180, 160, 90, sdr, sdr10, native::NO_A2RGB10, 3},    // 2:1 SDR 10-bit
        {200, 120, 144, 96, pq, hdr, native::NO_A2RGB10, 3},       // PQ passthrough, letterboxed, non-integer
        {256, 136, 120, 64, pq, sdr10, native::NO_A2RGB10, 6},     // PQ -> SDR (4096 -> 1920 like: taps 2)
        {160, 90, 160, 90, sdr, hdr, native::NO_A2RGB10, 6},       // SDR on an HDR display
        {100, 60, 300, 180, sdr, sdr10, native::NO_A2RGB10, 3},    // upscale (bicubic)
        {160, 90, 160, 90, pq4000, sdr10, native::NO_A2RGB10, 6},
        {160, 90, 160, 90, hlg, sdr10, native::NO_A2RGB10, 6},
        {160, 90, 160, 90, hlg, hdr, native::NO_A2RGB10, 6},
        // NATIVE5: primaries as given
        {160, 90, 160, 90, p3, sdr10, native::NO_A2RGB10, 6},      // Display P3 SDR on SDR: squeezed into BT.709
        {160, 90, 160, 90, p3, hdr, native::NO_A2RGB10, 6},        // ... on an HDR display (within BT.2020)
        {160, 90, 160, 90, dci, sdr10, native::NO_A2RGB10, 6},     // DCI-P3 (its own white, adapted)
        {160, 90, 160, 90, sdr2020, sdr10, native::NO_A2RGB10, 6}, // BT.2020 SDR on SDR: squeezed (NATIVE4: cut)
        {160, 90, 160, 90, pqP3, sdr10, native::NO_A2RGB10, 6},    // PQ in P3 primaries, tone mapped
        {160, 90, 160, 90, ntsc, sdr10, native::NO_A2RGB10, 6},    // BT.470M
    };
    int worst = 0, index = 0;
    for (const Case &c: cases) {
        int caseWorst = 0;
        const bool limited = !c.s.fullRange;
        Picture p = natural(c.sw, c.sh, limited);
        native::Tables t = native::buildTables(c.s, c.d);
        native::Placement pl = native::place(c.sw, c.sh, 1.0, c.ow, c.oh);
        for (int variant = 0; variant < 4; variant++) {
            const bool inter = variant & 1, wide = variant & 2;
            Layout l = layout(p, inter, wide ? 10 : 8, inter && wide);
            Picture q = p;
            if (!wide) {   // 8-bit layouts hold the top 8 bits only: the model sees the same values
                for (auto *plane: {&q.y, &q.u, &q.v}) for (auto &v: *plane) v = (uint16_t) (v & ~3);
            }
            Out o(c.ow, c.oh);
            compose(l, p, t, o, pl, c.out);
            for (int y = 0; y < c.oh; y++) {
                for (int x = 0; x < c.ow; x++) {
                    int got[3];
                    unpack(o.words[(size_t) y * o.pitch + x], c.out, got);
                    const bool inside = x >= (int) pl.x && x < (int) (pl.x + pl.w) && y >= (int) pl.y && y < (int) (pl.y + pl.h);
                    double want[3] = {0, 0, 0};
                    if (inside) modelPixel(q, c.s, c.d, pl, x, y, want);
                    for (int k = 0; k < 3; k++) {
                        const double w = c.out == native::NO_A2RGB10 ? want[k] : want[k] / 4;
                        const int diff = (int) std::lround(std::fabs(got[k] - w));
                        // gamma 2.2 is steep at black: there a code difference is checked as a light difference
                        const double scale = c.out == native::NO_A2RGB10 ? 1023.0 : 255.0;
                        const double lg = std::pow(got[k] / scale, 2.2), lw = std::pow(std::max(w, 0.0) / scale, 2.2);
                        const bool nearBlack = !c.d.pq && w < 0.15 * scale && std::fabs(lg - lw) < 0.0025;
                        if (!nearBlack) {
                            if (diff > c.tol && getenv("V7_DEBUG")) {
                                printf("case %d variant %d pixel %d,%d ch %d got %d want %.2f (model %.1f %.1f %.1f)\n",
                                       index, variant, x, y, k, got[k], w, want[0], want[1], want[2]);
                            }
                            worst = std::max(worst, diff);
                            caseWorst = std::max(caseWorst, diff);
                            REQUIRE(diff <= c.tol);
                        }
                    }
                }
            }
        }
        printf("model case %d: worst difference %d code(s) (allowed %d)\n", index++, caseWorst, c.tol);
    }
    printf("model: worst difference %d code(s)\n", worst);
}

static void testLayoutsIdentical() {
    // the same 10-bit picture as yuv420p10 and P010 gives the same pixels; the same 8-bit one as I420 and NV12
    Picture p = natural(198, 110, true);
    native::Source s;
    native::Display d;
    d.eightBit = false;
    native::Tables t = native::buildTables(s, d);
    native::Placement pl = native::place(198, 110, 1.0, 130, 72);
    for (int bits: {8, 10}) {
        Layout a = layout(p, false, bits, false), b = layout(p, true, bits, bits > 8);
        Out oa(130, 72), ob(130, 72);
        compose(a, p, t, oa, pl, native::NO_A2RGB10);
        compose(b, p, t, ob, pl, native::NO_A2RGB10);
        REQUIRE(oa.words == ob.words);
    }
}

static void testBox() {
    // exactly 2:1 with taps 1 is the 2x2 box (in the 12-bit domain, before rounding to codes)
    Picture p = natural(64, 32, true);
    native::Placement pl = native::place(64, 32, 1.0, 32, 16);
    REQUIRE(pl.stepX == 131072u && pl.stepY == 131072u && pl.taps == 1);
    Layout l = layout(p, false, 10, false);
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 32; x++) {
            nativecl::uint got = nativecl::bilinear(l.luma.data(), l.lumaPitch, 64, 32,
                                                    x * 131072 + 65536 - 32768, y * 131072 + 65536 - 32768,
                                                    l.fmt, 1, 0);
            const uint32_t sum = p.y[(size_t) (2 * y) * 64 + 2 * x] + p.y[(size_t) (2 * y) * 64 + 2 * x + 1]
                                 + p.y[(size_t) (2 * y + 1) * 64 + 2 * x] + p.y[(size_t) (2 * y + 1) * 64 + 2 * x + 1];
            REQUIRE(got == sum);   // 4 x the mean of four 10-bit values = their sum, exactly
        }
    }
    REQUIRE(native::place(4096, 2160, 1.0, 1920, 1080).taps == 2);
    REQUIRE(native::place(1920, 1080, 1.0, 1920, 1080).taps == 1);
    const native::Placement dci = native::place(4096, 2160, 1.0, 1920, 1080);
    REQUIRE(dci.w == 1920 && dci.h == 1012 && dci.y == 34);
    const native::Placement sd = native::place(720, 576, 64.0 / 45, 1920, 1080);   // 16:9 anamorphic PAL
    REQUIRE(sd.w == 1920 && sd.h == 1080);
}

static void testPassthroughCodes() {
    // SDR 8-bit limited grey: 16 -> 0, 235 -> 255 (dither cannot move the ends)
    native::Source s;
    native::Display d;
    native::Tables t = native::buildTables(s, d);
    REQUIRE(t.passthrough);
    for (int code: {16, 235}) {
        Picture p(64, 2);
        for (auto &v: p.y) v = (uint16_t) (code << 2);
        for (auto &v: p.u) v = 512;
        for (auto &v: p.v) v = 512;
        Layout l = layout(p, true, 8, false);
        Out o(64, 2);
        compose(l, p, t, o, native::place(64, 2, 1.0, 64, 2), native::NO_ARGB8);
        for (int x = 0; x < 64; x++) {
            int c[3];
            unpack(o.words[x], native::NO_ARGB8, c);
            REQUIRE(c[0] == (code == 16 ? 0 : 255) && c[1] == c[0] && c[2] == c[0]);
            REQUIRE((o.words[x] >> 24) == 0xff);
        }
    }
    // PQ 10-bit grey on a PQ display: limited 64..940 -> 0..1023
    native::Source pq;
    pq.matrix = native::Matrix::Bt2020;
    pq.transfer = native::Transfer::Pq;
    pq.bt2020 = true;
    native::Display hdr;
    hdr.pq = true;
    native::Tables th = native::buildTables(pq, hdr);
    REQUIRE(th.passthrough && (th.words[native::NC_FLAGS] & native::NC_NO_GAMUT));
    for (int code: {64, 502, 940}) {
        Picture p(64, 2);
        for (auto &v: p.y) v = (uint16_t) code;
        for (auto &v: p.u) v = 512;
        for (auto &v: p.v) v = 512;
        Layout l = layout(p, true, 10, true);
        Out o(64, 2);
        compose(l, p, th, o, native::place(64, 2, 1.0, 64, 2), native::NO_A2RGB10);
        int c[3];
        unpack(o.words[5], native::NO_A2RGB10, c);
        const int want = (int) std::lround((code - 64) * 1023.0 / 876);
        REQUIRE(std::abs(c[0] - want) <= 1 && c[0] == c[1] && c[1] == c[2]);
        REQUIRE((o.words[5] >> 30) == 3);
    }
}

static void testLetterboxAndUi() {
    Picture p = natural(64, 16, true);
    native::Source s;
    native::Display d;
    d.eightBit = false;
    native::Tables t = native::buildTables(s, d);
    native::Placement pl = native::place(64, 16, 1.0, 64, 64);   // 4:1 into a square: bars top and bottom
    REQUIRE(pl.h == 16 && pl.y == 24);
    std::vector<uint32_t> ui((size_t) 64 * 64, 0);
    ui[5] = 0xff00ff00u;                 // opaque green in the top bar
    ui[64 * 30 + 7] = 0x80ffffffu;       // half white over the video
    Out o(64, 64), plain(64, 64);
    compose(layout(p, false, 8, false), p, t, o, pl, native::NO_A2RGB10, &ui);
    compose(layout(p, false, 8, false), p, t, plain, pl, native::NO_A2RGB10);
    int c[3];
    unpack(o.words[0], native::NO_A2RGB10, c);
    REQUIRE(c[0] == 0 && c[1] == 0 && c[2] == 0);       // black bar
    unpack(o.words[5], native::NO_A2RGB10, c);
    REQUIRE(c[0] == 0 && c[1] == 1023 && c[2] == 0);    // the UI's green
    int v[3];
    unpack(plain.words[(size_t) 30 * o.pitch + 7], native::NO_A2RGB10, v);
    unpack(o.words[(size_t) 30 * o.pitch + 7], native::NO_A2RGB10, c);
    for (int k = 0; k < 3; k++) {
        const int want = (int) std::lround((1023 * 128 + v[k] * 127) / 255.0);
        REQUIRE(std::abs(c[k] - want) <= 1);
    }
    for (int i = 0; i < 64 * 64; i++) {   // nothing outside the rows' first 64 words was written
        const int x = i % 64, y = i / 64;
        REQUIRE(x < o.w || o.words[(size_t) y * o.pitch + x] == 0x12345678u);
    }
}

static void testCard() {
    for (bool pq: {false, true}) {
        std::vector<uint32_t> codes = native::cardCodes(pq);
        REQUIRE(codes.size() == 41);
        const int w = 160, h = 40;
        Out o(w, h);
        // rounded up, as the lab does: a band / step boundary falls on its first pixel, never one before
        const uint32_t stepMul = ((16u << 16) + w - 1) / w, barMul = ((8u << 16) + w - 1) / w,
                rampMul = ((1023u << 16) + w - 2) / (w - 1), bandMul = ((4u << 16) + h - 1) / h;
        nativecl::dispatchRows((w + 63) / 64, 0, h, [&] {
            nativecl::card(codes.data(), o.words.data(), (uint32_t) o.pitch, w, native::NO_A2RGB10, stepMul, barMul,
                           rampMul, bandMul, w / 8);
        });
        int c[3];
        unpack(o.words[0], native::NO_A2RGB10, c);
        REQUIRE(c[0] == (int) codes[0]);
        unpack(o.words[w - 1], native::NO_A2RGB10, c);
        REQUIRE(c[0] == (int) codes[15]);
        unpack(o.words[(size_t) 2 * w / 4 * 0 + (size_t) (h / 2) * o.pitch + w - 1], native::NO_A2RGB10, c);
        REQUIRE(c[0] >= 1015);   // the ramp's end
        unpack(o.words[(size_t) (h / 4) * o.pitch + w - 1], native::NO_A2RGB10, c);
        REQUIRE(c[0] == 0 && c[2] == 0);   // the black bar
        if (pq) {
            REQUIRE(codes[9] >= 590 && codes[9] <= 596);    // 203 nit = PQ 0.58
            REQUIRE(codes[12] >= 766 && codes[12] <= 772);  // 1000 nit = PQ 0.75
        }
    }
}

// one colour (linear light of the source's primaries, nits) through the compositor's HDR -> SDR path, linear BT.709 out
static void hueOf(const double c[3], double &hue, double &chroma) {   // Oklab
    auto root = [](double v) { return std::cbrt(v); };
    const double l = root(.4122214708 * c[0] + .5363325363 * c[1] + .0514459929 * c[2]),
            m = root(.2119034982 * c[0] + .6806995451 * c[1] + .1073969566 * c[2]),
            s = root(.0883024619 * c[0] + .2817188376 * c[1] + .6299787005 * c[2]);
    const double a = 1.9779984951 * l - 2.4285922050 * m + .4505937099 * s, b = .0259040371 * l + .7827717662 * m - .8086757660 * s;
    hue = std::atan2(b, a) * 180 / M_PI, chroma = std::hypot(a, b);
}

static void testHue() {   // bright colours keep their hue (per channel, an orange fire came out yellow: 58 degrees off)
    native::Source s;
    s.matrix = native::Matrix::Bt2020, s.transfer = native::Transfer::Pq, s.bt2020 = true;
    native::Display d;
    d.eightBit = false;
    static const double colours[][3] = {{1000, 300, 20}, {600, 250, 80}, {500, 20, 400}, {120, 220, 420}, {30, 700, 800},
                                        {10, 800, 10}, {260, 170, 120}, {90, 55, 40}, {400, 60, 20}, {1000, 0, 0}, {950, 800, 500}, {203, 203, 203}, {900, 900, 900}};
    for (double peak: {1000.0, 4000.0}) {
        s.peakNits = peak;
        native::Tables t = native::buildTables(s, d);
        for (auto &c: colours) {
            double e[3];
            for (int i = 0; i < 3; i++) e[i] = native::nitsToPq(c[i]);
            const double y = 0.2627 * e[0] + 0.6780 * e[1] + 0.0593 * e[2];
            Picture p(64, 2);
            for (auto &v: p.y) v = (uint16_t) std::lround(64 + 876 * y);
            for (auto &v: p.u) v = (uint16_t) std::lround(512 + 896 * (e[2] - y) / 1.8814);
            for (auto &v: p.v) v = (uint16_t) std::lround(512 + 896 * (e[0] - y) / 1.4746);
            Out o(64, 2);
            compose(layout(p, false, 10, false), p, t, o, native::place(64, 2, 1.0, 64, 2), native::NO_A2RGB10);
            int got[3];
            unpack(o.words[9], native::NO_A2RGB10, got);
            double out[3], in[3], h0, c0, h1, c1;
            static const double M[9] = {1.660491, -0.587641, -0.072850, -0.124550, 1.132900, -0.008349, -0.018151, -0.100579, 1.118730};
            for (int i = 0; i < 3; i++) {
                out[i] = std::pow(got[i] / 1023.0, 2.2);
                in[i] = (M[3 * i] * c[0] + M[3 * i + 1] * c[1] + M[3 * i + 2] * c[2]) / 203;
            }
            hueOf(in, h0, c0), hueOf(out, h1, c1);
            const double off = std::fabs(std::remainder(h1 - h0, 360.0));
            if (c0 > 0.01) {
                REQUIRE(off < 8 && c1 > std::min(0.4 * c0, 0.14));   // and stay colours: a bright red is no pink
            } else {
                REQUIRE(c1 < 0.004);   // grey stays grey
            }
        }
    }
}

// NATIVE5: the gamut matrices against published ones, whites, and the cases that keep codes as they are
static void testPrimaries() {
    auto given = [](std::initializer_list<double> xy) {
        native::Source s;
        std::copy(xy.begin(), xy.end(), s.primaries);
        return s;
    };
    const native::Source p3 = given({0.680, 0.320, 0.265, 0.690, 0.150, 0.060, 0.3127, 0.3290});
    double m[9];
    // Display P3 -> BT.709 / sRGB and -> BT.2020 (linear, D65), as published (e.g. W3C CSS Color 4's conversions)
    static const double P3_709[9] = {1.2249401, -0.2249404, 0.0, -0.0420569, 1.0420571, 0.0, -0.0196376, -0.0786361, 1.0982735};
    static const double P3_2020[9] = {0.7538330, 0.1985973, 0.0475697, 0.0457438, 0.9417772, 0.0124789, -0.0012103, 0.0176017, 0.9836086};
    REQUIRE(native::gamutMatrix(p3, false, m));
    for (int i = 0; i < 9; i++) REQUIRE(std::fabs(m[i] - P3_709[i]) < 0.002);
    REQUIRE(native::gamutMatrix(p3, true, m));
    for (int i = 0; i < 9; i++) REQUIRE(std::fabs(m[i] - P3_2020[i]) < 0.002);
    // a white of another colour lands on the display's white (DCI-P3, BT.470M: relative colorimetric, Bradford)
    for (const native::Source &s: {given({0.680, 0.320, 0.265, 0.690, 0.150, 0.060, 0.314, 0.351}),
                                   given({0.670, 0.330, 0.210, 0.710, 0.140, 0.080, 0.310, 0.316})}) {
        for (bool pq: {false, true}) {
            REQUIRE(native::gamutMatrix(s, pq, m));
            for (int i = 0; i < 3; i++) REQUIRE(std::fabs(m[3 * i] + m[3 * i + 1] + m[3 * i + 2] - 1) < 1e-6);
        }
    }
    // the luminance weights sum to 1; Display P3's as published (0.2290, 0.6917, 0.0793)
    double w[3];
    native::lumaWeights(p3, w);
    REQUIRE(std::fabs(w[0] + w[1] + w[2] - 1) < 1e-9 && std::fabs(w[0] - 0.2290) < 0.0005 && std::fabs(w[1] - 0.6917) < 0.0005);
    // BT.709, and BT.601's two (as mpv's renderer: not adapted), keep SDR codes as they are; no primaries given: the flag
    native::Display sdr;
    for (const native::Source &s: {native::Source(), given({0.640, 0.330, 0.300, 0.600, 0.150, 0.060, 0.3127, 0.3290}),
                                   given({0.630, 0.340, 0.310, 0.595, 0.155, 0.070, 0.3127, 0.3290}),
                                   given({0.640, 0.330, 0.290, 0.600, 0.150, 0.060, 0.3127, 0.3290})}) {
        REQUIRE(native::buildTables(s, sdr).passthrough && !native::gamutMatrix(s, false, m));
    }
    REQUIRE(!native::buildTables(p3, sdr).passthrough);
    REQUIRE(native::buildTables(p3, sdr).summary.find("Display P3") != std::string::npos);
    native::Source pq2020 = given({0.708, 0.292, 0.170, 0.797, 0.131, 0.046, 0.3127, 0.3290});
    pq2020.transfer = native::Transfer::Pq;
    native::Display hdr;
    hdr.pq = true;
    REQUIRE(native::buildTables(pq2020, hdr).passthrough);
    // NATIVE4's numbers for BT.2020 <-> BT.709, with the flag or the primaries given: identical tables
    native::Source flag;
    flag.bt2020 = true, flag.transfer = native::Transfer::Pq, flag.matrix = native::Matrix::Bt2020, flag.peakNits = 1000;
    native::Source xy = flag;
    std::copy(pq2020.primaries, pq2020.primaries + 8, xy.primaries);
    REQUIRE(native::buildTables(flag, sdr).words == native::buildTables(xy, sdr).words);
}

static void testColourMaths() {
    REQUIRE(std::fabs(native::pqToNits(native::nitsToPq(203)) - 203) < 0.01);
    REQUIRE(std::fabs(native::nitsToPq(10000) - 1) < 1e-9);
    REQUIRE(std::fabs(native::bt2390(4000, 1000, 203) - 203) < 0.5);   // above the source peak: the target's
    REQUIRE(std::fabs(native::bt2390(10, 1000, 203) - 10) < 1e-6);       // dark: unchanged
    double last = 0;
    for (double n = 0; n <= 1000; n += 5) {   // monotonic
        const double v = native::bt2390(n, 1000, 203);
        REQUIRE(v + 1e-9 >= last && v <= 203.01);
        last = v;
    }
}

int main() {
    testColourMaths();
    testPrimaries();
    testHue();
    testPassthroughCodes();
    testLayoutsIdentical();
    testBox();
    testLetterboxAndUi();
    testCard();
    testModel();
    printf("%s: %d checks, %d failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}

// SPDX-License-Identifier: GPL-3.0-only
// The numbers: ITU-R BT.601 / BT.709 / BT.2020 (matrices, primaries), SMPTE ST 2084 (PQ), ITU-R BT.2100 (HLG),
// ITU-R BT.2390 (the EETF used to tone map), ITU-R BT.2408 (203 nit reference white).
#include "compose_tables.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace native {

    namespace {

        constexpr double M1 = 2610.0 / 16384, M2 = 2523.0 / 4096 * 128, C1 = 3424.0 / 4096, C2 = 2413.0 / 4096 * 32,
                C3 = 2392.0 / 4096 * 32;

        // linear BT.2020 <-> BT.709 (D65), from the primaries
        constexpr double TO_709[9] = {1.660491, -0.587641, -0.072850, -0.124550, 1.132900, -0.008349,
                                      -0.018151, -0.100579, 1.118730};
        constexpr double TO_2020[9] = {0.627404, 0.329283, 0.043313, 0.069097, 0.919540, 0.011362,
                                       0.016391, 0.088013, 0.895595};

        uint32_t q(double v, double scale) { return (uint32_t) (int32_t) std::lround(v * scale); }

        // NATIVE5: primaries (x, y: red, green, blue, white), as mpv's table (video/csputils.c)
        constexpr double P709[8] = {0.640, 0.330, 0.300, 0.600, 0.150, 0.060, 0.3127, 0.3290};
        constexpr double P2020[8] = {0.708, 0.292, 0.170, 0.797, 0.131, 0.046, 0.3127, 0.3290};
        struct Named { const char *name; double xy[8]; };
        constexpr Named NAMED[] = {
                {"BT.709", {0.640, 0.330, 0.300, 0.600, 0.150, 0.060, 0.3127, 0.3290}},
                {"BT.2020", {0.708, 0.292, 0.170, 0.797, 0.131, 0.046, 0.3127, 0.3290}},
                {"Display P3", {0.680, 0.320, 0.265, 0.690, 0.150, 0.060, 0.3127, 0.3290}},
                {"DCI-P3", {0.680, 0.320, 0.265, 0.690, 0.150, 0.060, 0.314, 0.351}},
                {"BT.601 525", {0.630, 0.340, 0.310, 0.595, 0.155, 0.070, 0.3127, 0.3290}},
                {"BT.601 625", {0.640, 0.330, 0.290, 0.600, 0.150, 0.060, 0.3127, 0.3290}},
                {"BT.470M", {0.670, 0.330, 0.210, 0.710, 0.140, 0.080, 0.310, 0.316}},
        };

        bool same(const double *a, const double *b) {
            for (int i = 0; i < 8; i++) {
                if (std::fabs(a[i] - b[i]) > 0.0005) {
                    return false;
                }
            }
            return true;
        }

        // the primaries the compositor works with: the given ones, BT.709 / BT.2020 by the flag when none are given;
        // BT.601's as BT.709 (mpv's renderer does not adapt BT.601 either: it is chosen by the picture's size)
        const double *effective(const Source &s) {
            bool given = false;
            for (double v: s.primaries) {
                given = given || v != 0;
            }
            if (!given) {
                return s.bt2020 ? P2020 : P709;
            }
            if (same(s.primaries, NAMED[4].xy) || same(s.primaries, NAMED[5].xy) || same(s.primaries, P709)) {
                return P709;
            }
            return same(s.primaries, P2020) ? P2020 : s.primaries;
        }

        void multiply(const double *a, const double *b, double *out) {   // 3x3
            double r[9];
            for (int i = 0; i < 3; i++) {
                for (int j = 0; j < 3; j++) {
                    r[3 * i + j] = a[3 * i] * b[j] + a[3 * i + 1] * b[3 + j] + a[3 * i + 2] * b[6 + j];
                }
            }
            std::copy(r, r + 9, out);
        }

        bool invert(const double *m, double *out) {
            const double a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5], g = m[6], h = m[7], k = m[8];
            const double det = a * (e * k - f * h) - b * (d * k - f * g) + c * (d * h - e * g);
            if (std::fabs(det) < 1e-12) {
                return false;
            }
            const double r[9] = {(e * k - f * h) / det, (c * h - b * k) / det, (b * f - c * e) / det,
                                 (f * g - d * k) / det, (a * k - c * g) / det, (c * d - a * f) / det,
                                 (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det};
            std::copy(r, r + 9, out);
            return true;
        }

        void xyz(double x, double y, double *v) {   // Y = 1
            v[0] = x / y;
            v[1] = 1;
            v[2] = (1 - x - y) / y;
        }

        // linear RGB -> XYZ of a set of primaries (white at Y = 1)
        bool rgbToXyz(const double *p, double *m) {
            double cols[9];
            for (int i = 0; i < 3; i++) {
                double v[3];
                xyz(p[2 * i], p[2 * i + 1], v);
                cols[i] = v[0], cols[3 + i] = v[1], cols[6 + i] = v[2];
            }
            double inv[9], w[3];
            if (!invert(cols, inv)) {
                return false;
            }
            xyz(p[6], p[7], w);
            for (int i = 0; i < 3; i++) {
                const double sc = inv[3 * i] * w[0] + inv[3 * i + 1] * w[1] + inv[3 * i + 2] * w[2];
                for (int r = 0; r < 3; r++) {
                    m[3 * r + i] = cols[3 * r + i] * sc;
                }
            }
            return true;
        }

        // Bradford chromatic adaptation between two whites (XYZ -> XYZ)
        void bradford(const double *from, const double *to, double *m) {
            static const double B[9] = {0.8951, 0.2664, -0.1614, -0.7502, 1.7135, 0.0367, 0.0389, -0.0685, 1.0296};
            double inv[9], ws[3], wd[3], cs[3], cd[3];
            invert(B, inv);
            xyz(from[0], from[1], ws);
            xyz(to[0], to[1], wd);
            for (int i = 0; i < 3; i++) {
                cs[i] = B[3 * i] * ws[0] + B[3 * i + 1] * ws[1] + B[3 * i + 2] * ws[2];
                cd[i] = B[3 * i] * wd[0] + B[3 * i + 1] * wd[1] + B[3 * i + 2] * wd[2];
            }
            const double D[9] = {cd[0] / cs[0], 0, 0, 0, cd[1] / cs[1], 0, 0, 0, cd[2] / cs[2]};
            double t[9];
            multiply(D, B, t);
            multiply(inv, t, m);
        }

        double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

        double hlgInverse(double e) {   // BT.2100 HLG inverse OETF: scene light 0..1
            constexpr double a = 0.17883277, b = 0.28466892, c = 0.55991073;
            return e <= 0.5 ? e * e / 3 : (std::exp((e - c) / a) + b) / 12;
        }

        double sdrDecode(double v) { return std::pow(clamp01(v), 2.4); }      // BT.1886 (black 0)

        double sdrEncode(double l) { return std::pow(clamp01(l), 1 / 2.2); }  // mpv's target after HDR (V7's look)
    }

    double pqToNits(double e) {
        e = clamp01(e);
        const double p = std::pow(e, 1 / M2);
        return 10000 * std::pow(std::max(p - C1, 0.0) / (C2 - C3 * p), 1 / M1);
    }

    double nitsToPq(double nits) {
        const double y = std::pow(std::max(nits, 0.0) / 10000, M1);
        return std::pow((C1 + C2 * y) / (1 + C3 * y), M2);
    }

    double bt2390(double nits, double sourcePeak, double targetPeak) {
        if (sourcePeak <= targetPeak) {
            return std::min(nits, targetPeak);
        }
        const double top = nitsToPq(sourcePeak), maxLum = nitsToPq(targetPeak) / top;
        const double e1 = std::min(nitsToPq(nits) / top, 1.0), ks = 1.5 * maxLum - 0.5;
        double e2 = e1;
        if (e1 > ks) {
            const double t = (e1 - ks) / (1 - ks), t2 = t * t, t3 = t2 * t;
            e2 = (2 * t3 - 3 * t2 + 1) * ks + (t3 - 2 * t2 + t) * (1 - ks) + (-2 * t3 + 3 * t2) * maxLum;
        }
        return pqToNits(e2 * top);
    }

    uint32_t lightIndex(uint32_t lin) {
        if (lin < 512) {
            return lin;
        }
        const uint32_t e = 31u - (uint32_t) __builtin_clz(lin);
        return 512 + (e - 9) * 512 + ((lin >> (e - 9)) & 511);
    }

    double indexLight(uint32_t index) {
        if (index < 512) {
            return index;
        }
        const uint32_t e = 9 + (index - 512) / 512, m = (index - 512) % 512;
        const double step = std::ldexp(1.0, (int) e - 9);
        return (512 + m) * step + (step - 1) / 2;
    }

    uint32_t sourceFormat(bool interleaved, int bits, bool msbAligned) {
        return (interleaved ? NF_INTERLEAVED : 0u) | (bits > 8 ? NF_WIDE : 0u) | (msbAligned ? NF_MSB : 0u);
    }

    bool gamutMatrix(const Source &s, bool pqDisplay, double m[9]) {
        const double *from = effective(s), *to = pqDisplay ? P2020 : P709;
        if (from == to) {
            return false;
        }
        if (from == P2020 || from == P709) {   // NATIVE4's numbers, to the digit
            std::copy(from == P2020 ? TO_709 : TO_2020, (from == P2020 ? TO_709 : TO_2020) + 9, m);
            return true;
        }
        double a[9], b[9], binv[9], adapt[9];
        if (!rgbToXyz(from, a) || !rgbToXyz(to, b) || !invert(b, binv)) {
            return false;
        }
        bradford(from + 6, to + 6, adapt);
        double t[9];
        multiply(adapt, a, t);
        multiply(binv, t, m);
        return true;
    }

    void lumaWeights(const Source &s, double w[3]) {
        const double *p = effective(s);
        double m[9];
        if (p == P709 || p == P2020 || !rgbToXyz(p, m)) {
            w[0] = p == P2020 ? 0.2627 : 0.2126, w[1] = p == P2020 ? 0.6780 : 0.7152, w[2] = p == P2020 ? 0.0593 : 0.0722;
            return;
        }
        w[0] = m[3], w[1] = m[4], w[2] = m[5];
    }

    std::string primariesName(const Source &s) {
        const double *p = effective(s);
        for (const Named &n: NAMED) {
            if (same(p, n.xy)) {
                return n.name;
            }
        }
        char text[96];
        snprintf(text, sizeof(text), "primaries R %.3f,%.3f G %.3f,%.3f B %.3f,%.3f W %.4f,%.4f", p[0], p[1], p[2], p[3],
                 p[4], p[5], p[6], p[7]);
        return text;
    }

    Tables buildTables(const Source &s, const Display &d) {
        Tables t;
        t.words.assign(NC_WORDS, 0);
        uint32_t *w = t.words.data();
        // Y'CbCr (12-bit codes: 10 bits x 4) -> R'G'B' 12-bit codes
        double kr = 0.2126, kb = 0.0722;
        if (s.matrix == Matrix::Bt601) {
            kr = 0.299, kb = 0.114;
        } else if (s.matrix == Matrix::Bt2020) {
            kr = 0.2627, kb = 0.0593;
        }
        const double kg = 1 - kr - kb;
        const double yScale = s.fullRange ? 4095.0 / 4092 : 4095.0 / 3504, cScale = s.fullRange ? 4095.0 / 4092 : 4095.0 / 3584;
        const double m[9] = {yScale, 0, 2 * (1 - kr) * cScale,
                             yScale, -2 * kb * (1 - kb) / kg * cScale, -2 * kr * (1 - kr) / kg * cScale,
                             yScale, 2 * (1 - kb) * cScale, 0};
        for (int i = 0; i < 9; i++) {
            w[NC_YUV + i] = q(m[i], 4096);
        }
        w[NC_YUV + 9] = s.fullRange ? 0 : 256;
        w[NC_YUV + 10] = w[NC_YUV + 11] = 2048;

        const double peak = s.peakNits > 0 ? s.peakNits : 1000;
        const bool hdrSource = s.transfer != Transfer::Sdr;
        char text[256];
        uint32_t flags = 0;
        // NATIVE5: the source's primaries as given (P3, BT.470M, ...: NATIVE4 drew all but BT.2020 as BT.709)
        double gamutM[9];
        const bool gamutNeeded = gamutMatrix(s, d.pq, gamutM);
        // the cases that keep codes as they are: SDR in the display's primaries on SDR, PQ BT.2020 on PQ
        t.passthrough = !gamutNeeded && ((!d.pq && !hdrSource) || (d.pq && s.transfer == Transfer::Pq));
        double lut2Scale = 1;   // what linear 1.0 means in LUT2 (nits, PQ output)
        const double *gamut = nullptr;
        if (t.passthrough) {
            flags |= NC_PASSTHROUGH;
            snprintf(text, sizeof(text), "%s passthrough (codes unchanged)", d.pq ? "PQ BT.2020" : "SDR BT.709");
        } else {
            // LUT1: light (Q24) relative to `ref` (SDR output: 1.0 = the SDR peak; PQ output: 1.0 = lut2Scale nits)
            // HDR on an SDR screen, and HLG: LUT1 is the light as it is (it may be over 1.0), LUT4 the brightness's gain
            const bool tone = hdrSource && (!d.pq || s.transfer == Transfer::Hlg);
            double ref;
            if (d.pq) {
                ref = s.transfer == Transfer::Sdr ? d.sdrWhiteNits : s.transfer == Transfer::Hlg ? 1000 : 10000;
                lut2Scale = ref;
            } else {
                ref = d.sdrPeakNits;
            }
            for (uint32_t i = 0; i < 4096; i++) {
                const double e = i / 4095.0;
                double rel;
                if (s.transfer == Transfer::Pq) {
                    rel = pqToNits(e) / ref;
                } else if (s.transfer == Transfer::Hlg) {
                    rel = 1000 * hlgInverse(e) / ref;   // scene light; the 1000 nit display's OOTF is in LUT4
                } else {
                    rel = sdrDecode(e) * (d.pq ? d.sdrWhiteNits : ref) / ref;
                }
                w[NC_LUT1 + i] = (uint32_t) std::llround((tone ? std::min(rel, 63.0) : clamp01(rel)) * NC_LINEAR_MAX);
            }
            // NATIVE5: on an SDR screen a wider source's colours are squeezed (hue and luminance kept) instead of cut,
            // tone mapped or not (NATIVE4: only HDR)
            if (!d.pq && gamutNeeded) {
                flags |= NC_SQUEEZE;
            }
            double from[3];
            lumaWeights(s, from);
            const double to[3] = {0.2126, 0.7152, 0.0722};
            for (int i = 0; i < 3; i++) {
                w[NC_LUMA + i] = q(from[i], 4096);
                w[NC_LUMA_OUT + i] = q(to[i], 4096);
            }
            if (tone) {
                flags |= (d.pq ? 0u : (uint32_t) (NC_TONE | NC_SQUEEZE)) | (s.transfer == Transfer::Hlg ? (uint32_t) NC_SCENE : 0u);
                const double top = s.transfer == Transfer::Hlg ? 1000 : peak;
                for (uint32_t i = 0; i < NC_WORDS - NC_LUT5; i++) {
                    const double nits = std::max(indexLight(i), 0.5) / NC_LINEAR_MAX * ref;
                    w[NC_LUT4 + i] = (uint32_t) std::lround(std::min(bt2390(nits, top, d.sdrPeakNits) / nits, 1.0) * 1048576);
                    w[NC_LUT5 + i] = (uint32_t) std::lround(std::pow(std::min(nits / 1000, 1.0), 0.2) * 1048576);
                }
            }
            for (uint32_t i = 0; i < 8192; i++) {
                const double rel = std::min(indexLight(i) / NC_LINEAR_MAX, 1.0);
                const double code = d.pq ? nitsToPq(rel * lut2Scale) : sdrEncode(rel);
                w[NC_LUT2 + i] = (uint32_t) std::lround(clamp01(code) * 1023);
            }
            if (gamutNeeded) {
                gamut = gamutM;
            }
            char mapped[96] = "";
            if (!d.pq && hdrSource) {
                snprintf(mapped, sizeof(mapped), " (BT.2390 tone mapped on brightness from %.0f nit, hue kept)",
                         s.transfer == Transfer::Hlg ? 1000.0 : peak);
            }
            snprintf(text, sizeof(text), "%s %s -> %s%s, LUT1 1.0 = %.0f nit%s",
                     s.transfer == Transfer::Pq ? "PQ" : s.transfer == Transfer::Hlg ? "HLG" : "SDR",
                     primariesName(s).c_str(), d.pq ? "PQ BT.2020" : "SDR BT.709 gamma 2.2",
                     gamut ? " (gamut mapped)" : "", d.pq ? lut2Scale : ref,
                     mapped);
        }
        if (gamut) {
            for (int i = 0; i < 9; i++) {
                w[NC_GAMUT + i] = q(gamut[i], 4096);
            }
        } else {
            flags |= NC_NO_GAMUT;
        }
        if (!d.pq && d.eightBit) {
            flags |= NC_DITHER;
        }
        w[NC_FLAGS] = flags;
        // LUT3: the UI's 8-bit sRGB-like codes into the output's 10-bit codes
        for (uint32_t i = 0; i < 256; i++) {
            const double v = i / 255.0;
            w[NC_LUT3 + i] = d.pq ? (uint32_t) std::lround(nitsToPq(std::pow(v, 2.2) * d.sdrWhiteNits) * 1023)
                                  : (uint32_t) std::lround(v * 1023);
        }
        t.summary = text;
        return t;
    }

    std::vector<uint32_t> cardCodes(bool pq) {
        std::vector<uint32_t> c(41, 0);
        static const double steps[16] = {0, 0.1, 1, 5, 10, 25, 50, 100, 150, 203, 300, 500, 1000, 2000, 4000, 10000};
        for (int i = 0; i < 16; i++) {
            c[i] = pq ? (uint32_t) std::lround(nitsToPq(steps[i]) * 1023) : (uint32_t) std::lround(i * 1023.0 / 15);
        }
        // white, yellow, cyan, green, magenta, red, blue, black at 75 % (SDR) / 100 nit (PQ, BT.2020 container)
        static const int bars[8][3] = {{1, 1, 1}, {1, 1, 0}, {0, 1, 1}, {0, 1, 0}, {1, 0, 1}, {1, 0, 0}, {0, 0, 1},
                                       {0, 0, 0}};
        const uint32_t on = pq ? (uint32_t) std::lround(nitsToPq(100) * 1023) : (uint32_t) std::lround(0.75 * 1023);
        for (int i = 0; i < 8; i++) {
            for (int k = 0; k < 3; k++) {
                c[16 + 3 * i + k] = bars[i][k] ? on : 0;
            }
        }
        c[40] = pq ? (uint32_t) std::lround(nitsToPq(5) * 1023) : 64;
        return c;
    }

    Placement place(int srcW, int srcH, double sar, int outW, int outH) {
        Placement p;
        if (srcW <= 0 || srcH <= 0 || outW <= 0 || outH <= 0) {
            return p;
        }
        const double aspect = srcW * (sar > 0 ? sar : 1.0) / srcH;
        int w = outW, h = (int) std::lround(outW / aspect);
        if (h > outH) {
            h = outH;
            w = (int) std::lround(outH * aspect);
        }
        w = std::max(2, std::min(w, outW)) & ~1;
        h = std::max(2, std::min(h, outH)) & ~1;
        p.w = (uint32_t) w;
        p.h = (uint32_t) h;
        p.x = (uint32_t) ((outW - w) / 2);
        p.y = (uint32_t) ((outH - h) / 2);
        p.stepX = (uint32_t) (((uint64_t) srcW << 16) / (uint32_t) w);
        p.stepY = (uint32_t) (((uint64_t) srcH << 16) / (uint32_t) h);
        p.taps = tapsFor(p.stepX, p.stepY);
        return p;
    }

    uint32_t tapsFor(uint32_t stepX, uint32_t stepY) {
        auto heavy = [](uint32_t s) { return s > 98304u && s != 131072u; };
        if (heavy(stepX) || heavy(stepY)) {
            return 2;
        }
        return (stepX < 65536u || stepY < 65536u) && stepX <= 65536u && stepY <= 65536u ? 3 : 1;
    }
}

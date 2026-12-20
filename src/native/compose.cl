// SPDX-License-Identifier: GPL-3.0-only
// V7 native video path (NATIVE cycle): the compositor that writes a decoded picture straight into a VideoOut display
// buffer on the PS4's GPU (AMD GCN, gfx701). One pass a picture, no CPU copy, no Piglet, no texture size limit:
//
//   Y'CbCr 4:2:0 (8-bit planar / NV12, 10-bit planar / P010)
//     -> scaled to the video rectangle: bilinear, or 2x2 supersampled bilinear when the picture shrinks by more than
//        1.5 (4K -> 1080p: an exact 2x2 box at 2:1), or bicubic luma (Catmull-Rom, kept within the four nearest
//        pixels: no halos) when it grows; chroma 4:2:0 left co-sited (MPEG-2 / H.264 / HEVC default)
//     -> R'G'B' (12-bit codes) by the source's matrix and range                         (table header, integer Q12)
//     -> passthrough (SDR on SDR, PQ BT.2020 on PQ): the codes as they are; otherwise
//        LUT1 [4096]: per channel, to linear light Q24
//        HDR on an SDR screen, and HLG: one gain for the three channels (LUT4, by the pixel's brightness), so a bright
//        colour keeps its hue; what then does not fit the screen's colours moves towards grey of the same luminance
//        the gamut matrix (BT.2020 -> BT.709, BT.709 -> BT.2020, or none)             (table header, integer Q12)
//        LUT2 [8192]: to the output code, 10 bits (SDR gamma or PQ), indexed by the light's binary logarithm:
//        512 steps an octave (a step is at most 1/512 of the light, every shadow keeps its precision)
//     -> the UI layer blended on top (A8R8G8B8, straight alpha, its colour through LUT3 [256] into the output's codes)
//     -> A8R8G8B8 / A8B8G8R8 (with a 2x2 ordered dither from 10 to 8 bits) or A2R10G10B10 (PQ or SDR)
//
// Everything is whole-number arithmetic on tables built by the processor (colour_tables.cpp), so the GPU's result is
// either identical to this same file compiled as C++ (tests/native-lab/host_compose.h) or wrong: the lab compares
// whole rows on the console. OpenCL C 1.2 without its standard headers, compiled and checked by
// tests/gpu-lab/build_kernels.py: byte and word loads and stores only, groups of 64 items, one item = one pixel of the
// display buffer, one row of groups per display row.

#if !defined(V7_HOST_CL) && !defined(V7_CL_PROLOGUE)
typedef unsigned char uchar;
typedef unsigned int uint;
typedef unsigned long ulong;

#define KERNEL __kernel __attribute__((reqd_work_group_size(64, 1, 1)))
#define INLINE static inline __attribute__((always_inline))
#define GROUP_X() __builtin_amdgcn_workgroup_id_x()
#define GROUP_Y() __builtin_amdgcn_workgroup_id_y()
#define ITEM() __builtin_amdgcn_workitem_id_x()
#endif

// ---- the table (words; native/compose_layout.h has the same numbers for the processor) ---------------------------
#define NC_YUV 0          // 9 coefficients (Q12, rows R, G, B; columns Y, Cb, Cr) and 3 offsets (12-bit codes)
#define NC_GAMUT 12       // 9 coefficients (Q12)
#define NC_FLAGS 21       // NC_DITHER | NC_NO_GAMUT | NC_PASSTHROUGH
#define NC_LUT1 32
#define NC_LUT2 (NC_LUT1 + 4096)
#define NC_LUT3 (NC_LUT2 + 8192)
#define NC_LUT4 (NC_LUT3 + 256)      // NC_TONE: the gain (Q20) by lightIndex(brightness), light up to 2^30
#define NC_LUT5 (NC_LUT4 + 11264)    // NC_SCENE: the same for HLG's scene light to the light of a 1000 nit display
#define NC_WORDS (NC_LUT5 + 11264)
#define NC_LUMA 22        // 3 coefficients (Q12): the source's luminance
#define NC_LUMA_OUT 25    // 3 coefficients (Q12): the display's
#define NC_DITHER 1u
#define NC_NO_GAMUT 2u
#define NC_PASSTHROUGH 4u
#define NC_TONE 8u        // LUT4 is used
#define NC_SQUEEZE 16u    // colours outside the display's move towards grey instead of being cut
#define NC_SCENE 32u      // LUT5 is used
#define NC_KNEE 3891u     // (Q12) how far towards the edge of the display's colours nothing changes: 0.95
#define NC_LINEAR_MAX 16777215   // Q24 light: 1.0

// source formats
#define NF_INTERLEAVED 1u   // chroma in one plane, Cb Cr Cb Cr ... (NV12, P010)
#define NF_WIDE 2u          // 16-bit samples, little endian
#define NF_MSB 4u           // ... with the 10 bits at the top (P010)

// display formats
#define NO_ARGB8 0u          // word = A R G B (bytes B G R A): SCE A8R8G8B8_SRGB
#define NO_ABGR8 1u          // word = A B G R: SCE A8B8G8R8_SRGB
#define NO_A2RGB10 2u        // A 31-30, R 29-20, G 19-10, B 9-0: SCE A2R10G10B10 (and its BT.2020 PQ variant)

INLINE int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

INLINE uint minu(uint a, uint b) { return a < b ? a : b; }

// one sample as a 10-bit value. step: 1 planar, 2 interleaved; comp: 0 Cb (or the plane's own), 1 Cr
INLINE uint load10(__global const uchar *restrict p, uint pitch, int x, int y, uint fmt, uint step, uint comp) {
    const uint off = (uint) y * pitch + (((uint) x * step + comp) << ((fmt & NF_WIDE) ? 1u : 0u));
    if (fmt & NF_WIDE) {
        const uint w = *(__global const uint *) (p + (off & ~3u));
        const uint v = (off & 2u) ? w >> 16 : w & 0xffffu;
        return (fmt & NF_MSB) ? v >> 6 : v & 1023u;
    }
    return (uint) p[off] << 2;
}

// bilinear at (px, py) in 16.16 source pixels (pixel centres at whole numbers), 12-bit result (10 bits x 4)
INLINE uint bilinear(__global const uchar *restrict p, uint pitch, int w, int h, int px, int py, uint fmt, uint step,
                     uint comp) {
    const int x0 = px >> 16, y0 = py >> 16;
    const uint fx = ((uint) px >> 8) & 255u, fy = ((uint) py >> 8) & 255u;
    const int xa = clampi(x0, 0, w - 1), xb = clampi(x0 + 1, 0, w - 1);
    const int ya = clampi(y0, 0, h - 1), yb = clampi(y0 + 1, 0, h - 1);
    const uint a = load10(p, pitch, xa, ya, fmt, step, comp), b = load10(p, pitch, xb, ya, fmt, step, comp);
    const uint c = load10(p, pitch, xa, yb, fmt, step, comp), d = load10(p, pitch, xb, yb, fmt, step, comp);
    const uint top = a * (256u - fx) + b * fx, bottom = c * (256u - fx) + d * fx;
    return (top * (256u - fy) + bottom * fy + 8192u) >> 14;
}

// bicubic (Catmull-Rom) at (px, py) as bilinear(), kept within the four nearest samples
INLINE void cubicWeights(int t, int w[4]) {   // t: 0 .. 255 of 256; the sum is 4096
    const int t2 = t * t, t3 = t2 * t;
    w[0] = (-t3 + 512 * t2 - 65536 * t + 4096) >> 13;
    w[2] = (-3 * t3 + 1024 * t2 + 65536 * t + 4096) >> 13;
    w[3] = (t3 - 256 * t2 + 4096) >> 13;
    w[1] = 4096 - w[0] - w[2] - w[3];
}

INLINE uint bicubic(__global const uchar *restrict p, uint pitch, int w, int h, int px, int py, uint fmt) {
    const int x0 = px >> 16, y0 = py >> 16;
    int wx[4], wy[4];
    cubicWeights((int) (((uint) px >> 8) & 255u), wx);
    cubicWeights((int) (((uint) py >> 8) & 255u), wy);
    int sum = 0, low = 1023, high = 0;
    for (int j = 0; j < 4; j++) {
        const int y = clampi(y0 + j - 1, 0, h - 1);
        int row = 0;
        for (int i = 0; i < 4; i++) {
            const int v = (int) load10(p, pitch, clampi(x0 + i - 1, 0, w - 1), y, fmt, 1u, 0u);
            row += v * wx[i];
            if ((i == 1 || i == 2) && (j == 1 || j == 2)) {
                low = v < low ? v : low;
                high = v > high ? v : high;
            }
        }
        sum += ((row + 32) >> 6) * wy[j];
    }
    return (uint) clampi((sum + 32768) >> 16, low * 4, high * 4);
}

// a / b in Q12 (b > 0), at most 64
INLINE uint ratio(uint a, uint b) {
    const uint top = a | b, bits = 32u - (uint) __builtin_clz(top | 1u), cut = bits > 20u ? bits - 20u : 0u;
    const uint d = b >> cut;
    return d == 0u ? 262144u : minu(((a >> cut) << 12) / d, 262144u);
}

// LUT2's entry for light (Q24): below 512 the light itself, then 512 entries an octave
INLINE uint lightIndex(uint lin) {
    if (lin < 512u) {
        return lin;
    }
    const uint e = 31u - (uint) __builtin_clz(lin);   // 9 .. 23
    return 512u + (e - 9u) * 512u + ((lin >> (e - 9u)) & 511u);
}

INLINE uint pack(uint r10, uint g10, uint b10, uint outFormat, uint dither) {
    if (outFormat == NO_A2RGB10) {
        return 0xc0000000u | r10 << 20 | g10 << 10 | b10;
    }
    const uint r = minu((r10 + dither) >> 2, 255u), g = minu((g10 + dither) >> 2, 255u),
            b = minu((b10 + dither) >> 2, 255u);
    return outFormat == NO_ARGB8 ? 0xff000000u | r << 16 | g << 8 | b : 0xff000000u | b << 16 | g << 8 | r;
}

INLINE uint maxu(uint a, uint b) { return a > b ? a : b; }

INLINE uint luminance(__global const uint *restrict weights, int r, int g, int b) {
    const long v = ((long) (int) weights[0] * r + (long) (int) weights[1] * g + (long) (int) weights[2] * b + 2048) >> 12;
    return v < 0 ? 0u : (uint) v;
}

INLINE void amplify(uint rgb[3], uint gain) {   // Q20, at most 1
    for (uint i = 0; i < 3u; i++) {
        rgb[i] = (uint) (((ulong) rgb[i] * gain + 524288u) >> 20);
    }
}

// Into the display's primaries. A colour outside them moves towards grey of its luminance until it fits, gently from
// NC_KNEE on (hue and luminance stay, and two different colours outside stay different). A channel over the display's
// brightness: three quarters of the way the whole colour gets darker, the rest it moves towards grey. Only towards grey
// turned a bright red pink; only darker, every bright colour would have one brightness.
INLINE void squeeze(__global const uint *restrict table, uint flags, uint rgb[3]) {
    int c[3];
    for (uint i = 0; i < 3u; i++) {
        c[i] = (int) rgb[i];
        if (!(flags & NC_NO_GAMUT)) {
            c[i] = (int) (((long) (int) table[NC_GAMUT + 3 * i] * (long) rgb[0]
                           + (long) (int) table[NC_GAMUT + 3 * i + 1] * (long) rgb[1]
                           + (long) (int) table[NC_GAMUT + 3 * i + 2] * (long) rgb[2] + 2048) >> 12);
        }
    }
    int grey = (int) luminance(table + NC_LUMA_OUT, c[0], c[1], c[2]);
    const int low = c[0] < c[1] ? (c[0] < c[2] ? c[0] : c[2]) : (c[1] < c[2] ? c[1] : c[2]);
    const uint d = low < grey ? ratio((uint) (grey - low), (uint) grey) : 0u;   // how far it goes, 1 (Q12) being the edge
    if (d > NC_KNEE) {
        const uint x = d - NC_KNEE, room = 4096u - NC_KNEE;
        const uint keep = ((NC_KNEE + room * x / (x + room)) << 16) / d;
        for (uint i = 0; i < 3u; i++) {
            c[i] = grey + (int) (((long) (c[i] - grey) * (long) keep) >> 16);
        }
    }
    int top = c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]);
    if (top > NC_LINEAR_MAX) {
        const uint scale = 16384u + (((1u << 30) / ((uint) top >> 10)) * 3u >> 2);   // Q16: 1/4 + 3/4 of 1 / top
        for (uint i = 0; i < 3u; i++) {
            c[i] = (int) (((long) c[i] * (long) scale) >> 16);
        }
        grey = (int) (((long) grey * (long) scale) >> 16);
        top = (int) (((long) top * (long) scale) >> 16);
        const uint room = grey < NC_LINEAR_MAX ? (uint) (NC_LINEAR_MAX - grey) >> 10 : 0u, span = (uint) (top - grey) >> 10;
        if (top > NC_LINEAR_MAX && span > room) {
            const uint keep = (room << 16) / span;
            for (uint i = 0; i < 3u; i++) {
                c[i] = grey + (int) (((long) (c[i] - grey) * (long) keep) >> 16);
            }
        }
    }
    for (uint i = 0; i < 3u; i++) {
        rgb[i] = (uint) clampi(c[i], 0, NC_LINEAR_MAX);
    }
}

// ---- the compositor -----------------------------------------------------------------------------------------------
// stepX / stepY: source pixels per display pixel, 16.16. dst*: the video's rectangle in the display buffer (outside it:
// black, or the UI). taps: 1 bilinear, 2 the 2x2 supersampled one, 3 bicubic luma. uiPitch: 0 = no UI layer (words).
KERNEL void compose(__global const uchar *restrict luma, __global const uchar *restrict cb,
                    __global const uchar *restrict cr, __global const uint *restrict table,
                    __global const uint *restrict ui, __global uint *restrict out,
                    uint fmt, uint lumaPitch, uint chromaPitch, uint srcW, uint srcH, uint stepX, uint stepY,
                    uint dstX, uint dstY, uint dstW, uint dstH, uint outPitch, uint outW, uint outFormat, uint taps,
                    uint uiPitch) {
    const uint x = GROUP_X() * 64 + ITEM(), y = GROUP_Y();
    if (x >= outW) {
        return;
    }
    const uint flags = table[NC_FLAGS];
    uint r10 = 0, g10 = 0, b10 = 0;
    if (x - dstX < dstW && y - dstY < dstH) {
        const int sx = (int) (x - dstX) * (int) stepX + (int) (stepX >> 1) - 32768;
        const int sy = (int) (y - dstY) * (int) stepY + (int) (stepY >> 1) - 32768;
        const int w = (int) srcW, h = (int) srcH, cw = (int) ((srcW + 1) >> 1), ch = (int) ((srcH + 1) >> 1);
        const uint n = taps == 2u ? 4u : 1u, shift = taps == 2u ? 2u : 0u;
        const int qx = (int) (stepX >> 2), qy = (int) (stepY >> 2);
        uint ys = 0, us = 0, vs = 0;
        for (uint t = 0; t < 4u; t++) {
            if (t < n) {
                const int px = sx + (n > 1 ? ((t & 1u) ? qx : -qx) : 0);
                const int py = sy + (n > 1 ? ((t & 2u) ? qy : -qy) : 0);
                const int cx = px >> 1, cy = (py >> 1) - 16384;
                if (taps != 3u) {
                    ys += bilinear(luma, lumaPitch, w, h, px, py, fmt, 1u, 0u);
                }
                if (fmt & NF_INTERLEAVED) {
                    us += bilinear(cb, chromaPitch, cw, ch, cx, cy, fmt, 2u, 0u);
                    vs += bilinear(cb, chromaPitch, cw, ch, cx, cy, fmt, 2u, 1u);
                } else {
                    us += bilinear(cb, chromaPitch, cw, ch, cx, cy, fmt, 1u, 0u);
                    vs += bilinear(cr, chromaPitch, cw, ch, cx, cy, fmt, 1u, 0u);
                }
            }
        }
        if (taps == 3u) {
            ys = bicubic(luma, lumaPitch, w, h, sx, sy, fmt);
        }
        const uint round = (1u << shift) >> 1;
        const int yy = (int) ((ys + round) >> shift) - (int) table[NC_YUV + 9];
        const int uu = (int) ((us + round) >> shift) - (int) table[NC_YUV + 10];
        const int vv = (int) ((vs + round) >> shift) - (int) table[NC_YUV + 11];
        uint rgb[3];
        for (uint i = 0; i < 3u; i++) {
            const int v = ((int) table[NC_YUV + 3 * i] * yy + (int) table[NC_YUV + 3 * i + 1] * uu
                           + (int) table[NC_YUV + 3 * i + 2] * vv + 2048) >> 12;
            rgb[i] = (uint) clampi(v, 0, 4095);
        }
        if (flags & NC_PASSTHROUGH) {
            r10 = (rgb[0] + 2u) >> 2;
            g10 = (rgb[1] + 2u) >> 2;
            b10 = (rgb[2] + 2u) >> 2;
        } else {
            for (uint i = 0; i < 3u; i++) {
                rgb[i] = table[NC_LUT1 + rgb[i]];
            }
            if (flags & NC_SCENE) {
                amplify(rgb, table[NC_LUT5 + lightIndex(luminance(table + NC_LUMA, (int) rgb[0], (int) rgb[1], (int) rgb[2]))]);
            }
            if (flags & NC_TONE) {
                // the brightness: three quarters the strongest channel, one the luminance (a saturated light stays one)
                const uint top = maxu(rgb[0], maxu(rgb[1], rgb[2]));
                const uint y0 = minu(luminance(table + NC_LUMA, (int) rgb[0], (int) rgb[1], (int) rgb[2]), top);
                amplify(rgb, table[NC_LUT4 + lightIndex(y0 + ((top - y0) >> 2) * 3u)]);
            }
            if (flags & NC_SQUEEZE) {
                squeeze(table, flags, rgb);
            } else if (!(flags & NC_NO_GAMUT)) {
                uint lin[3];
                for (uint i = 0; i < 3u; i++) {
                    const long v = ((long) (int) table[NC_GAMUT + 3 * i] * (long) rgb[0]
                                    + (long) (int) table[NC_GAMUT + 3 * i + 1] * (long) rgb[1]
                                    + (long) (int) table[NC_GAMUT + 3 * i + 2] * (long) rgb[2] + 2048) >> 12;
                    lin[i] = v < 0 ? 0u : v > NC_LINEAR_MAX ? (uint) NC_LINEAR_MAX : (uint) v;
                }
                rgb[0] = lin[0];
                rgb[1] = lin[1];
                rgb[2] = lin[2];
            }
            r10 = table[NC_LUT2 + lightIndex(minu(rgb[0], NC_LINEAR_MAX))];
            g10 = table[NC_LUT2 + lightIndex(minu(rgb[1], NC_LINEAR_MAX))];
            b10 = table[NC_LUT2 + lightIndex(minu(rgb[2], NC_LINEAR_MAX))];
        }
    }
    if (uiPitch != 0) {
        const uint p = ui[y * uiPitch + x], a = p >> 24;
        if (a != 0) {
            const uint ia = 255u - a;
            r10 = ((table[NC_LUT3 + ((p >> 16) & 255u)] * a + r10 * ia + 127u) * 257u) >> 16;
            g10 = ((table[NC_LUT3 + ((p >> 8) & 255u)] * a + g10 * ia + 127u) * 257u) >> 16;
            b10 = ((table[NC_LUT3 + (p & 255u)] * a + b10 * ia + 127u) * 257u) >> 16;
        }
    }
    const uint dither = (flags & NC_DITHER) ? ((0x1320u >> (((y & 1u) * 2u + (x & 1u)) * 4u)) & 3u) : 0u;
    out[y * outPitch + x] = pack(minu(r10, 1023u), minu(g10, 1023u), minu(b10, 1023u), outFormat, dither);
}

// ---- the test card -----------------------------------------------------------------------------------------------
// codes: [0..15] grey steps, [16..39] 8 colour bars (r, g, b), [40] the background; all 10-bit output codes.
// Four bands: 16 grey steps, 8 colour bars, a ramp 0..1023 across the width, the background with a 1-pixel checker
// of codes 0 / 15 in its left eighth. *Mul: 16.16 factors (steps, bars, ramp, bands) the processor computed.
KERNEL void card(__global const uint *restrict codes, __global uint *restrict out, uint outPitch, uint outW,
                 uint outFormat, uint stepMul, uint barMul, uint rampMul, uint bandMul, uint checkerW) {
    const uint x = GROUP_X() * 64 + ITEM(), y = GROUP_Y();
    if (x >= outW) {
        return;
    }
    const uint band = (y * bandMul) >> 16;
    uint r, g, b;
    if (band == 0) {
        r = g = b = codes[minu((x * stepMul) >> 16, 15u)];
    } else if (band == 1) {
        const uint i = minu((x * barMul) >> 16, 7u);
        r = codes[16 + 3 * i];
        g = codes[17 + 3 * i];
        b = codes[18 + 3 * i];
    } else if (band == 2) {
        r = g = b = minu((x * rampMul) >> 16, 1023u);
    } else if (x < checkerW) {
        r = g = b = codes[((x ^ y) & 1u) ? 15 : 0];
    } else {
        r = g = b = codes[40];
    }
    out[y * outPitch + x] = pack(r, g, b, outFormat, 0u);
}

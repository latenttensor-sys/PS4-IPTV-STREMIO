// SPDX-License-Identifier: GPL-3.0-only
// V7 native video path: V7's interface (and mpv's subtitles) drawn on the PS4's GPU without Piglet. The processor turns
// what the app draws into primitives (ui_raster.cpp: rectangles and triangles, in drawing order, each with the pixels
// it may touch) and sorts them into squares of 32 x 32 pixels; this program blends the ones of a square into every
// pixel and writes the interface layer that compose.cl puts over the video: A8R8G8B8, straight alpha.
//
// The rules are OpenGL ES 2's as the app uses them: pixel centres, OpenGL's fill rule, bilinear textures (8-bit
// weights), vertex colour times texel, source-over (SRC_ALPHA, ONE_MINUS_SRC_ALPHA) or replace.
//
// Compiled and checked by tests/gpu-lab/build_kernels.py, and as C++ by the PC tests. One group = 8 x 8 pixels.

#if !defined(V7_HOST_CL) && !defined(V7_CL_PROLOGUE)
typedef unsigned char uchar;
typedef unsigned int uint;
typedef unsigned long ulong;

#define KERNEL __kernel __attribute__((reqd_work_group_size(64, 1, 1)))
#define INLINE static inline __attribute__((always_inline))
#define GROUP_X() __builtin_amdgcn_workgroup_id_x()
#define GROUP_Y() __builtin_amdgcn_workgroup_id_y()
#define ITEM() __builtin_amdgcn_workitem_id_x()
#define RECIPROCAL(v) __builtin_amdgcn_rcpf(v)
#define FLOAT_OF(word) __builtin_astype(word, float)
#define TEXELS(low, high) ((__global const uint *) ((ulong) (high) << 32 | (ulong) (low)))
#endif

// ---- a primitive (words; ui_raster.h has the same numbers for the processor) --------------------------------------
#define UP_FLAGS 0
#define UP_X 1            // the pixels it may touch: first | end << 16
#define UP_Y 2
#define UP_COLOUR 3       // flat colour, R in the low byte (OpenGL's order)
#define UP_EDGE 4         // 3 x (a, b, c): a x + b y + c > 0 inside, x and y = the pixel's centre on the screen
#define UP_SHADE 13       // 4 x (d/dx, d/dy, at the first pixel's centre): r, g, b, a in 0 .. 255
#define UP_UV 25          // 2 x the same: texels
#define UP_TEXTURE 31     // address, low and high word
#define UP_TEXTURE_SIZE 33   // width | height << 16
#define UP_TEXTURE_PITCH 34  // words
#define UP_WORDS 36

#define UF_TRIANGLE 1u       // has edges (else every pixel of its range is covered)
#define UF_TEXTURE 2u
#define UF_NEAREST 4u
#define UF_REPEAT 8u
#define UF_SHADED 16u        // the colour changes inside (UP_SHADE), else UP_COLOUR
#define UF_REPLACE 32u       // no blending: the pixel becomes opaque
#define UF_PREMULTIPLIED 64u // texels are premultiplied B G R A (mpv's subtitles)
#define UF_CLOSED0 256u      // edge 0 includes its own line (the fill rule); << 1, << 2: edges 1 and 2

#define UI_BIN 32

INLINE int wrapped(int v, int size, uint flags) {
    if (flags & UF_REPEAT) {
        return v < 0 ? v + size : v >= size ? v - size : v;
    }
    return v < 0 ? 0 : v >= size ? size - 1 : v;
}

// bins: for every square two words (first, count), where `first` is an index into bins itself; the primitives' numbers
// follow. clear: what is under everything (the app's clear colour), OpenGL's order; 0 = nothing (the video shows).
KERNEL void ui(__constant const uint *restrict prims, __constant const uint *restrict bins,
               __global uint *restrict out, uint outPitch, uint outW, uint outH, uint binsX, uint clear) {
    const uint gx = GROUP_X() * 8, gy = GROUP_Y() * 8;
    const uint x = gx + (ITEM() & 7u), y = gy + (ITEM() >> 3);
    if (x >= outW || y >= outH) {
        return;
    }
    float r = (float) (clear & 255u), g = (float) ((clear >> 8) & 255u), b = (float) ((clear >> 16) & 255u);
    float a = (float) (clear >> 24) * (1.0f / 255.0f);
    r *= a;
    g *= a;
    b *= a;
    const uint bin = (gy / UI_BIN) * binsX + gx / UI_BIN;
    const uint first = bins[2 * bin], count = bins[2 * bin + 1];
    const float px = (float) x + 0.5f, py = (float) y + 0.5f;
    for (uint i = 0; i < count; i++) {
        __constant const uint *p = prims + bins[first + i] * UP_WORDS;
        const uint rangeX = p[UP_X], rangeY = p[UP_Y];
        const uint x0 = rangeX & 0xffffu, x1 = rangeX >> 16, y0 = rangeY & 0xffffu, y1 = rangeY >> 16;
        if (gx >= x1 || gx + 8 <= x0 || gy >= y1 || gy + 8 <= y0) {
            continue;   // the whole group
        }
        const uint flags = p[UP_FLAGS];
        bool inside = x >= x0 && x < x1 && y >= y0 && y < y1;
        if (flags & UF_TRIANGLE) {
            for (uint e = 0; e < 3; e++) {
                const float d = FLOAT_OF(p[UP_EDGE + 3 * e]) * px + FLOAT_OF(p[UP_EDGE + 3 * e + 1]) * py
                                + FLOAT_OF(p[UP_EDGE + 3 * e + 2]);
                inside = inside && (d > 0.0f || (d == 0.0f && (flags & (UF_CLOSED0 << e)) != 0));
            }
        }
        if (!inside) {
            continue;
        }
        const float dx = (float) (int) (x - x0), dy = (float) (int) (y - y0);
        float sr, sg, sb, sa;   // 0 .. 255
        if (flags & UF_SHADED) {
            sr = FLOAT_OF(p[UP_SHADE]) * dx + FLOAT_OF(p[UP_SHADE + 1]) * dy + FLOAT_OF(p[UP_SHADE + 2]);
            sg = FLOAT_OF(p[UP_SHADE + 3]) * dx + FLOAT_OF(p[UP_SHADE + 4]) * dy + FLOAT_OF(p[UP_SHADE + 5]);
            sb = FLOAT_OF(p[UP_SHADE + 6]) * dx + FLOAT_OF(p[UP_SHADE + 7]) * dy + FLOAT_OF(p[UP_SHADE + 8]);
            sa = FLOAT_OF(p[UP_SHADE + 9]) * dx + FLOAT_OF(p[UP_SHADE + 10]) * dy + FLOAT_OF(p[UP_SHADE + 11]);
        } else {
            const uint c = p[UP_COLOUR];
            sr = (float) (c & 255u);
            sg = (float) ((c >> 8) & 255u);
            sb = (float) ((c >> 16) & 255u);
            sa = (float) (c >> 24);
        }
        if (flags & UF_TEXTURE) {
            const int w = (int) (p[UP_TEXTURE_SIZE] & 0xffffu), h = (int) (p[UP_TEXTURE_SIZE] >> 16);
            float u = FLOAT_OF(p[UP_UV]) * dx + FLOAT_OF(p[UP_UV + 1]) * dy + FLOAT_OF(p[UP_UV + 2]);
            float v = FLOAT_OF(p[UP_UV + 3]) * dx + FLOAT_OF(p[UP_UV + 4]) * dy + FLOAT_OF(p[UP_UV + 5]);
            __global const uint *texels = TEXELS(p[UP_TEXTURE], p[UP_TEXTURE + 1]);
            const uint pitch = p[UP_TEXTURE_PITCH];
            float tr, tg, tb, ta;   // 0 .. 1
            if (flags & UF_NEAREST) {
                const int tx = wrapped((int) __builtin_floorf(u), w, flags), ty = wrapped((int) __builtin_floorf(v), h, flags);
                const uint t = texels[(uint) ty * pitch + (uint) tx];
                tr = (float) (t & 255u) * (1.0f / 255.0f);
                tg = (float) ((t >> 8) & 255u) * (1.0f / 255.0f);
                tb = (float) ((t >> 16) & 255u) * (1.0f / 255.0f);
                ta = (float) (t >> 24) * (1.0f / 255.0f);
            } else {
                const int iu = (int) __builtin_floorf(u * 256.0f - 127.5f), iv = (int) __builtin_floorf(v * 256.0f - 127.5f);
                const int xa = wrapped(iu >> 8, w, flags), xb = wrapped((iu >> 8) + 1, w, flags);
                const int ya = wrapped(iv >> 8, h, flags), yb = wrapped((iv >> 8) + 1, h, flags);
                const uint fx = (uint) iu & 255u, fy = (uint) iv & 255u;
                const uint rowA = (uint) ya * pitch, rowB = (uint) yb * pitch;
                const uint t0 = texels[rowA + (uint) xa], t1 = texels[rowA + (uint) xb];
                const uint t2 = texels[rowB + (uint) xa], t3 = texels[rowB + (uint) xb];
                const uint w0 = (256u - fx) * (256u - fy), w1 = fx * (256u - fy), w2 = (256u - fx) * fy, w3 = fx * fy;
                const float scale = 1.0f / (255.0f * 65536.0f);
                tr = (float) ((t0 & 255u) * w0 + (t1 & 255u) * w1 + (t2 & 255u) * w2 + (t3 & 255u) * w3) * scale;
                tg = (float) (((t0 >> 8) & 255u) * w0 + ((t1 >> 8) & 255u) * w1 + ((t2 >> 8) & 255u) * w2
                              + ((t3 >> 8) & 255u) * w3) * scale;
                tb = (float) (((t0 >> 16) & 255u) * w0 + ((t1 >> 16) & 255u) * w1 + ((t2 >> 16) & 255u) * w2
                              + ((t3 >> 16) & 255u) * w3) * scale;
                ta = (float) ((t0 >> 24) * w0 + (t1 >> 24) * w1 + (t2 >> 24) * w2 + (t3 >> 24) * w3) * scale;
            }
            if (flags & UF_PREMULTIPLIED) {   // B G R A, the colour already times its alpha
                const float keep = 1.0f - ta;
                r = tb * 255.0f + r * keep;
                g = tg * 255.0f + g * keep;
                b = tr * 255.0f + b * keep;
                a = ta + a * keep;
                continue;
            }
            sr *= tr;
            sg *= tg;
            sb *= tb;
            sa *= ta;
        }
        if (flags & UF_REPLACE) {
            r = sr;
            g = sg;
            b = sb;
            a = 1.0f;
        } else {
            const float alpha = sa * (1.0f / 255.0f), keep = 1.0f - alpha;
            r = sr * alpha + r * keep;
            g = sg * alpha + g * keep;
            b = sb * alpha + b * keep;
            a = alpha + a * keep;
        }
    }
    uint word = 0;
    const uint alpha = (uint) (a * 255.0f + 0.5f);
    if (alpha != 0) {
        const float back = alpha >= 255u ? 1.0f : RECIPROCAL(a);
        uint wr = (uint) (r * back + 0.5f), wg = (uint) (g * back + 0.5f), wb = (uint) (b * back + 0.5f);
        wr = wr > 255u ? 255u : wr;
        wg = wg > 255u ? 255u : wg;
        wb = wb > 255u ? 255u : wb;
        word = (alpha > 255u ? 255u : alpha) << 24 | wr << 16 | wg << 8 | wb;
    }
    out[y * outPitch + x] = word;
}

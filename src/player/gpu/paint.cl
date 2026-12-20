// SPDX-License-Identifier: GPL-3.0-or-later
// The last step of V7's motion smoothing on the PS4's GPU (AMD GCN, gfx701): draws the picture between two others from
// the block vectors that the processor found. The result is the same, byte for byte, as that of the processor's code
// (Painter in enhance/motion.cpp): tests/v7-ng6/check_paint.sh compiles this file as C++ and compares them.
//
// OpenCL C 1.2 without its standard headers, whole numbers only, compiled and checked by
// tests/gpu-lab/build_kernels.py (no FLAT or DS instructions, no local or scratch memory). One item writes one word:
// four pixels of a row. Work groups: 64 items of a row. NG8: brightness overlaps the four nearest 8x8 blocks with
// confidence; colour takes its own 4x4 block.

#ifndef V7_HOST_CL
typedef unsigned char uchar;
typedef unsigned int uint;

#define KERNEL __kernel __attribute__((reqd_work_group_size(64, 1, 1)))
#define INLINE static inline __attribute__((always_inline))
#define GROUP_X() __builtin_amdgcn_workgroup_id_x()
#define GROUP_Y() __builtin_amdgcn_workgroup_id_y()
#define ITEM() __builtin_amdgcn_workitem_id_x()
#endif

#define NEAR_IS_FROM 1u
#define OVERLAP 2u
#define BROADCAST 4u
#define FINE5 8u          // NATIVE5 (enhance/selection.cpp paint5RowsReference): modes, 1/8 pixel samples, held graphics
#define F5_MODE_FROM 1
#define F5_MODE_TO 2
#define F5_MODE_HOLD 4
#define F5_HOLD_SAME 6
#define MERGE 1
#define CONF_SHIFT 1
#define SAME 12
#define DIFFERENT 28

INLINE int limit(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

INLINE int magnitude(int v) { return v < 0 ? -v : v; }

// a vector is one word: x in the low half, y in the high half (both signed), in half pixels of the full size picture
INLINE int vx(uint v) { return (int) (v << 16) >> 16; }

INLINE int vy(uint v) { return (int) v >> 16; }

INLINE int apart(uint a, uint b) {
    return magnitude(vx(a) - vx(b)) > MERGE || magnitude(vy(a) - vy(b)) > MERGE;
}

// how much of a displacement lies before the output moment
INLINE int part(int v, int share) { return (v * share + 128) >> 8; }

INLINE int texel(__global const uchar *restrict p, uint pitch, int width, int height, int x, int y) {
    return p[(uint) limit(y, 0, height - 1) * pitch + (uint) limit(x, 0, width - 1)];
}

// kernel::between() for one pixel
INLINE int between(int a, int b, int c, int d) {
    const int x = (b + c + 1) >> 1, y = (a + d + 1) >> 1;
    return limit(x + ((x - y + 4) >> 3), 0, 255);
}

INLINE int across(__global const uchar *restrict p, uint pitch, int width, int height, int x, int y, int odd) {
    if (!odd) {
        return texel(p, pitch, width, height, x, y);
    }
    return between(texel(p, pitch, width, height, x - 1, y), texel(p, pitch, width, height, x, y),
                   texel(p, pitch, width, height, x + 1, y), texel(p, pitch, width, height, x + 2, y));
}

// the pixel at a position in half pixels: kernel::fetchSharp() (brightness) or kernel::fetch() (colour)
INLINE int sample(__global const uchar *restrict p, uint pitch, int width, int height, int x2, int y2, uint sharp) {
    const int x = x2 >> 1, y = y2 >> 1, hx = x2 & 1, hy = y2 & 1;
    if (sharp) {
        if (!hy) {
            return across(p, pitch, width, height, x, y, hx);
        }
        return between(across(p, pitch, width, height, x, y - 1, hx), across(p, pitch, width, height, x, y, hx),
                       across(p, pitch, width, height, x, y + 1, hx), across(p, pitch, width, height, x, y + 2, hx));
    }
    const int a = texel(p, pitch, width, height, x, y);
    if (!hx && !hy) {
        return a;
    }
    const int b = texel(p, pitch, width, height, x + hx, y + hy);
    if (!hx || !hy) {
        return (a + b + 1) >> 1;
    }
    return (a + b + texel(p, pitch, width, height, x + 1, y) + texel(p, pitch, width, height, x, y + 1) + 2) >> 2;
}

// near + (far - near) * weight, only as far as the two agree
INLINE int mixed(int near, int far, int farWeight) {
    const int d = far - near;
    const int room = DIFFERENT - magnitude(d);
    const int agree = limit(room, 0, DIFFERENT - SAME);
    return near + ((d * agree * farWeight + 128) >> 8);
}

// a vector's confidence at a pixel from the difference of its two samples
INLINE int weightOf(int difference) {
    const int confidence = 16 - (difference >> CONF_SHIFT);
    return confidence < 1 ? 1 : confidence;
}

// The pixel drawn along one vector: its two samples, and mixed() of them
INLINE int along(__global const uchar *restrict from, __global const uchar *restrict to, uint pitch, int W, int H,
                 int px, int py, uint q, uint shift, int phase, int farWeight, int nearIsFrom, int *difference) {
    // colour moves by half the vector, rounded towards 0 like the processor's division
    const int qx = shift ? vx(q) / 2 : vx(q), qy = shift ? vy(q) / 2 : vy(q);
    const int ax = 2 * px - part(qx, phase), ay = 2 * py - part(qy, phase);
    const int sa = sample(from, pitch, W, H, ax, ay, shift == 0);
    const int sb = sample(to, pitch, W, H, ax + qx, ay + qy, shift == 0);
    *difference = magnitude(sa - sb);
    return nearIsFrom ? mixed(sa, sb, farWeight) : mixed(sb, sa, farWeight);
}

// ---- NATIVE5 -----------------------------------------------------------------------------------------------------

// Catmull-Rom at 1/8 pixels, of 64 (selection.cpp CR): the four taps of phase f, one signed byte each
INLINE uint taps(int f) {
    return f == 0 ? 0x00004000u : f == 1 ? 0x00053efdu : f == 2 ? 0xff0d39fbu : f == 3 ? 0xfe1632fau
           : f == 4 ? 0xfc2424fcu : f == 5 ? 0xfa3216feu : f == 6 ? 0xfb390dffu : 0xfd3e0500u;
}

INLINE int tap(uint taps, int i) { return (int) (taps << (24 - 8 * i)) >> 24; }

// selection.cpp fineSample(): the pixel at a position in 1/8 pixels, clamped to the plane (a tap of 0 adds nothing)
INLINE int fine(__global const uchar *restrict p, uint pitch, int width, int height, int x8, int y8) {
    const int x = x8 >> 3, y = y8 >> 3;
    const uint cx = taps(x8 & 7), cy = taps(y8 & 7);
    const uint x0 = (uint) limit(x - 1, 0, width - 1), x1 = (uint) limit(x, 0, width - 1),
               x2 = (uint) limit(x + 1, 0, width - 1), x3 = (uint) limit(x + 2, 0, width - 1);
    int t = 0;
#pragma unroll 1
    for (int j = 0; j < 4; j++) {
        __global const uchar *row = p + (uint) limit(y + j - 1, 0, height - 1) * pitch;
        t += tap(cy, j) * (tap(cx, 0) * row[x0] + tap(cx, 1) * row[x1] + tap(cx, 2) * row[x2] + tap(cx, 3) * row[x3]);
    }
    return limit((t + 2048) >> 12, 0, 255);
}

// NATIVE5-FIX1: four bytes of a row that start at a word (pitch and the planes' starts are whole words)
#ifdef V7_HOST_CL
INLINE uint word4(const uchar *p) {
    uint v;
    __builtin_memcpy(&v, p, 4);
    return v;
}
#else
INLINE uint word4(__global const uchar *p) { return *(__global const uint *) p; }
#endif

// NATIVE5-FIX1: fine() of 4 x 2 pixels side by side at once (x8 and y8 of the first; the others 8 apart, the same
// fraction): 7 columns of 5 rows are read once. Each column is first summed down (the taps of y), then across (of x):
// the same whole numbers as fine()'s rows then columns. s[0..3]: the first row, s[4..7]: the second.
INLINE void fine8(__global const uchar *restrict p, uint pitch, int width, int height, int x8, int y8, int *s) {
    const int x = x8 >> 3, y = y8 >> 3;
    const uint cx = taps(x8 & 7), cy = taps(y8 & 7);
    const int y0 = tap(cy, 0), y1 = tap(cy, 1), y2 = tap(cy, 2), y3 = tap(cy, 3);
    uint row[5];
    for (int j = 0; j < 5; j++) {
        row[j] = (uint) limit(y + j - 1, 0, height - 1) * pitch;
    }
    int a[7], b[7];
    for (int c = 0; c < 7; c++) {
        const uint col = (uint) limit(x + c - 1, 0, width - 1);
        const int r0 = p[row[0] + col], r1 = p[row[1] + col], r2 = p[row[2] + col], r3 = p[row[3] + col],
                  r4 = p[row[4] + col];
        a[c] = y0 * r0 + y1 * r1 + y2 * r2 + y3 * r3;
        b[c] = y0 * r1 + y1 * r2 + y2 * r3 + y3 * r4;
    }
    const int x0 = tap(cx, 0), x1 = tap(cx, 1), x2 = tap(cx, 2), x3 = tap(cx, 3);
    for (int i = 0; i < 4; i++) {
        s[i] = limit((x0 * a[i] + x1 * a[i + 1] + x2 * a[i + 2] + x3 * a[i + 3] + 2048) >> 12, 0, 255);
        s[4 + i] = limit((x0 * b[i] + x1 * b[i + 1] + x2 * b[i + 2] + x3 * b[i + 3] + 2048) >> 12, 0, 255);
    }
}

// Brightness pixels of NATIVE5's drawing (selection.cpp paint5RowsReference): the four blocks around a pixel overlap
// with confidence; trust fades into the plain picture; held graphics where both pictures agree.
// NATIVE5-FIX1: 4 x 2 pixels at once (columns 4 w .. 4 w + 3 of rows y0 and y0 + 1, y0 even), one word per row (rows
// before firstRow or past the picture are left). These 8 pixels lie between the same four block centres (block columns
// change between pixels 8 n + 3 and 8 n + 4, block rows between rows 8 n + 3 and 8 n + 4) and share their own block,
// so each block word is read once; a vector's samples are fine8()'s. Each pixel's blocks, windows, reuse of the last
// block's values and arithmetic are still its own: NATIVE5's values, pixel by pixel.
INLINE void paint5Item(__global const uchar *restrict from, __global const uchar *restrict to,
                       __global const uint *restrict blocks, __global uint *restrict out, uint pitch, int W, int H,
                       int w, int y0, int firstRow, int blocksX, int blocksY, int phase, int farWeight, int toWeight,
                       uint flags) {
    const int lastCol = blocksX - 1, lastRow = blocksY - 1, px0 = 4 * w;
    const int nearIsFrom = (flags & NEAR_IS_FROM) != 0;
    const int ty = 2 * y0 + 1 - 8, ry0 = ty & 15, tx = 2 * px0 + 1 - 8, rx0 = tx & 15;
    const int north = limit(ty >> 4, 0, lastRow), south = limit((ty >> 4) + 1, 0, lastRow);
    const int west = limit(tx >> 4, 0, lastCol), east = limit((tx >> 4) + 1, 0, lastCol);
    int num[8], sum[8], trust[8];
    for (int e = 0; e < 8; e++) {
        num[e] = sum[e] = trust[e] = 0;
    }
    int pv[8], dv[8];
    uint lastQ = 0, lastT = 0;
#pragma unroll 1
    for (int k = 0; k < 4; k++) {
        const uint at = 2 * (uint) ((k < 2 ? north : south) * blocksX + ((k & 1) ? east : west));
        const uint q = blocks[at], t = blocks[at + 1];
        const int mode = (int) ((t >> 8) & 3u);
        if (k == 0 || q != lastQ || ((t ^ lastT) & 0x300u) != 0) {   // the last block's vector and mode: its values
            const int vx8 = 4 * vx(q), vy8 = 4 * vy(q);
            const int fx = 8 * px0 - ((vx8 * phase + 128) >> 8), fy = 8 * y0 - ((vy8 * phase + 128) >> 8);
            int sa[8], sb[8];
#pragma unroll 1
            for (int side = 0; side < 2; side++) {   // one copy of fine8() in the program
                int got[8];
                fine8(side ? to : from, pitch, W, H, side ? fx + vx8 : fx, side ? fy + vy8 : fy, got);
                for (int e = 0; e < 8; e++) {
                    if (side) {
                        sb[e] = got[e];
                    } else {
                        sa[e] = got[e];
                    }
                }
            }
            for (int e = 0; e < 8; e++) {
                dv[e] = mode != 0 ? 0 : magnitude(sa[e] - sb[e]);
                pv[e] = mode == F5_MODE_FROM ? sa[e] : mode == F5_MODE_TO ? sb[e]
                        : nearIsFrom ? mixed(sa[e], sb[e], farWeight) : mixed(sb[e], sa[e], farWeight);
            }
            lastQ = q;
            lastT = t;
        }
        for (int e = 0; e < 8; e++) {
            const int ry = ry0 + 2 * (e >> 2), rx = rx0 + 2 * (e & 3);
            const int win = ((k < 2) ? 16 - ry : ry) * ((k & 1) ? rx : 16 - rx);
            trust[e] += win * (int) (t & 255u);
            const int wk = win * weightOf(dv[e]);
            num[e] += wk * pv[e];
            sum[e] += wk;
        }
    }
    const uint own = blocks[2 * (uint) (limit(y0 >> 3, 0, lastRow) * blocksX + limit(px0 >> 3, 0, lastCol)) + 1];
    for (int r = 0; r < 2; r++) {
        const int py = y0 + r;
        if (py < firstRow || py >= H) {
            continue;
        }
        const uint wa = word4(from + (uint) py * pitch + 4u * (uint) w), wb = word4(to + (uint) py * pitch + 4u * (uint) w);
        uint word = 0;
        for (int i = 0; i < 4; i++) {
            const int e = 4 * r + i;
            int value = (int) ((uint) (num[e] + sum[e] / 2) / (uint) sum[e]);
            const int t16 = (trust[e] + 128) >> 8;
            const int va = (int) ((wa >> (8 * i)) & 255u), vb = (int) ((wb >> (8 * i)) & 255u);
            if (t16 < 16) {
                const int plain = (flags & BROADCAST) != 0 ? (nearIsFrom ? va : vb) : (va * (16 - toWeight) + vb * toWeight + 8) >> 4;
                value = (value * t16 + plain * (16 - t16) + 8) >> 4;
            }
            if ((own & (F5_MODE_HOLD << 8)) != 0 && magnitude(va - vb) <= F5_HOLD_SAME) {
                value = (va + vb + 1) >> 1;
            }
            word |= (uint) value << (8 * i);
        }
        out[(uint) py * (pitch / 4) + (uint) w] = word;
    }
}

// four colour pixels of NATIVE5's drawing (one word): their own 4x4 block's vector (halved), mode and trust, half
// pixel samples. NATIVE5-FIX1: the four share the block (4 w .. 4 w + 3 lie in one), read once with their plain pixels.
INLINE uint paint5Colour4(__global const uchar *restrict from, __global const uchar *restrict to,
                          __global const uint *restrict blocks, uint pitch, int W, int H, int w, int py, int blocksX,
                          int blocksY, int phase, int farWeight, int toWeight, uint flags) {
    const int nearIsFrom = (flags & NEAR_IS_FROM) != 0;
    const uint at = 2 * (uint) (limit(py >> 2, 0, blocksY - 1) * blocksX + limit(w, 0, blocksX - 1));
    const uint t = blocks[at + 1], q = blocks[at];
    const int trust = (int) (t & 255u), mode = (int) ((t >> 8) & 3u);
    const int qx = vx(q) / 2, qy = vy(q) / 2;
    const uint wa = word4(from + (uint) py * pitch + 4u * (uint) w), wb = word4(to + (uint) py * pitch + 4u * (uint) w);
    uint word = 0;
#pragma unroll 1
    for (int i = 0; i < 4; i++) {
        const int px = 4 * w + i;
        const int va = (int) ((wa >> (8 * i)) & 255u), vb = (int) ((wb >> (8 * i)) & 255u);
        const int plain = (flags & BROADCAST) != 0 ? (nearIsFrom ? va : vb) : (va * (16 - toWeight) + vb * toWeight + 8) >> 4;
        int value = plain;
        if (trust > 0) {
            const int ax = 2 * px - part(qx, phase), ay = 2 * py - part(qy, phase);
            const int sa = sample(from, pitch, W, H, ax, ay, 0), sb = sample(to, pitch, W, H, ax + qx, ay + qy, 0);
            const int pred = mode == F5_MODE_FROM ? sa : mode == F5_MODE_TO ? sb : nearIsFrom ? mixed(sa, sb, farWeight) : mixed(sb, sa, farWeight);
            value = (pred * trust + plain * (16 - trust) + 8) >> 4;
        }
        if ((t & (F5_MODE_HOLD << 8)) != 0 && magnitude(va - vb) <= F5_HOLD_SAME) {
            value = (va + vb + 1) >> 1;
        }
        word |= (uint) value << (8 * i);
    }
    return word;
}

// blocks: two words for each 8x8 block (rows of blocksX): its vector; its trust (0..16) (+ 256 if it stands still:
// broadcast graphics, drawn from it alone; with FINE5: + 256 x its mode, MODE_* of enhance/selection.h). shift: 0 = brightness, 1 = a colour plane. pitch: bytes in a row of every plane; outWords: the words
// to write in one. phase: 1..255 of 256. farWeight, toWeight: of 16. flags: above. firstRow: where the rows of this
// piece of work start.
//
// Brightness (enhance/motion.cpp Painter::tile): the four blocks whose centres surround the pixel, weighted by the
// bilinear window (16 per axis) and by each one's confidence at the pixel, divided exactly; their trust interpolated by
// the window. Vectors within MERGE of the first corner's are that one. Colour (Painter::colourBlock): the pixel's own
// 4x4 block and its trust.
KERNEL void paint(__global const uchar *restrict from, __global const uchar *restrict to,
                  __global const uint *restrict blocks, __global uint *restrict out, uint pitch, uint width,
                  uint height, uint outWords, uint blocksX, uint blocksY, uint shift, int phase, int farWeight,
                  int toWeight, uint flags, uint firstRow) {
    const uint w = GROUP_X() * 64 + ITEM(), y = firstRow + GROUP_Y();
    if (w >= outWords || y >= height) {
        return;
    }
    const int lastCol = (int) blocksX - 1, lastRow = (int) blocksY - 1;
    const int W = (int) width, H = (int) height, py = (int) y;
    const int nearIsFrom = (flags & NEAR_IS_FROM) != 0;
    const int overlap = (flags & OVERLAP) != 0;
    // brightness: the block rows above / below the pixel's centre line, and how far it lies between them (1..15)
    const int ty = 2 * py + 1 - 8, ry = ty & 15;
    const int north = limit(ty >> 4, 0, lastRow), south = limit((ty >> 4) + 1, 0, lastRow);
    const int sw = overlap ? ry : (ry < 8 ? 0 : 16), nw = 16 - sw;
    uint word = 0;
    for (uint i = 0; i < 4; i++) {
        const int px = (int) (4 * w + i);
        const int plainA = texel(from, pitch, W, H, px, py), plainB = texel(to, pitch, W, H, px, py);
        const int plain = (flags & BROADCAST) != 0 ? (nearIsFrom ? plainA : plainB)
                                                   : (plainA * (16 - toWeight) + plainB * toWeight + 8) >> 4;
        int value = plain;
        if (shift != 0) {
            int difference;
            const uint at = 2 * (uint) ((py >> 2) * (int) blocksX + (px >> 2));
            const int trust = (int) (blocks[at + 1] & 255u);
            if (trust != 0) {
                const int pred = along(from, to, pitch, W, H, px, py, blocks[at], shift, phase, farWeight, nearIsFrom,
                                       &difference);
                value = (pred * trust + plain * (16 - trust) + 8) >> 4;
            }
        } else if ((flags & BROADCAST) != 0
                   && (blocks[2 * (uint) (limit(py >> 3, 0, lastRow) * (int) blocksX + limit(px >> 3, 0, lastCol)) + 1]
                       & 256u) != 0) {
            // a stationary block of broadcast graphics: only its own vector, none (Painter::anchored)
            int difference;
            value = along(from, to, pitch, W, H, px, py, 0u, 0, phase, farWeight, nearIsFrom, &difference);
        } else {
            const int tx = 2 * px + 1 - 8, rx = tx & 15;
            const int west = limit(tx >> 4, 0, lastCol), east = limit((tx >> 4) + 1, 0, lastCol);
            const int ew = overlap ? rx : (rx < 8 ? 0 : 16), ww = 16 - ew;
            const uint at[4] = {2 * (uint) (north * (int) blocksX + west), 2 * (uint) (north * (int) blocksX + east),
                                2 * (uint) (south * (int) blocksX + west), 2 * (uint) (south * (int) blocksX + east)};
            const int win[4] = {nw * ww, nw * ew, sw * ww, sw * ew};
            uint v[4];
            int trustSum = 0, spread = 0;
            for (int k = 0; k < 4; k++) {
                v[k] = blocks[at[k]];
                trustSum += win[k] * (int) (blocks[at[k] + 1] & 255u);
                spread |= apart(v[0], v[k]);
            }
            const int trust = (trustSum + 128) >> 8;
            if (trust != 0) {
                // each distinct vector once (merged ones: one; then the division gives its value exactly)
                int d0, d1, d2, d3;
                const int p0 = along(from, to, pitch, W, H, px, py, v[0], 0, phase, farWeight, nearIsFrom, &d0);
                int p1 = p0, p2 = p0, p3 = p0;
                d1 = d2 = d3 = d0;
                if (spread) {
                    if (v[1] != v[0]) {
                        p1 = along(from, to, pitch, W, H, px, py, v[1], 0, phase, farWeight, nearIsFrom, &d1);
                    }
                    if (v[2] == v[1]) {
                        p2 = p1;
                        d2 = d1;
                    } else if (v[2] != v[0]) {
                        p2 = along(from, to, pitch, W, H, px, py, v[2], 0, phase, farWeight, nearIsFrom, &d2);
                    }
                    if (v[3] == v[2]) {
                        p3 = p2;
                        d3 = d2;
                    } else if (v[3] == v[1]) {
                        p3 = p1;
                        d3 = d1;
                    } else if (v[3] != v[0]) {
                        p3 = along(from, to, pitch, W, H, px, py, v[3], 0, phase, farWeight, nearIsFrom, &d3);
                    }
                }
                const int w0 = win[0] * weightOf(d0), w1 = win[1] * weightOf(d1), w2 = win[2] * weightOf(d2),
                          w3 = win[3] * weightOf(d3);
                const int num = w0 * p0 + w1 * p1 + w2 * p2 + w3 * p3, sum = w0 + w1 + w2 + w3;
                value = (int) ((uint) (num + sum / 2) / (uint) sum);
                if (trust < 16) {
                    value = (value * trust + plain * (16 - trust) + 8) >> 4;
                }
            }
        }
        word |= (uint) limit(value, 0, 255) << (8 * i);
    }
    out[y * (pitch >> 2) + w] = word;
}

// NATIVE5's drawing (flags with FINE5; the painter sends it here, paint above never sees FINE5). NATIVE5-FIX5: its own
// program. Inside paint it made that one program need 112 vector registers for every picture (NATIVE4's code alone:
// 48), so the graphics processor kept fewer of NATIVE4's pictures in flight: the NATIVE5-FIX4 console run drew
// NATIVE4's pictures 30 to 60 % slower by the GPU's own clock than NATIVE4 did (play-restore-60 8.11 against 6.09 ms),
// with the motion search and the restoration unchanged, enough to fill the GPU at 1080p with restoration.
// Brightness: 4 x 2 pixels an item, rows in pairs from an even one (NATIVE5-FIX1); colour: one word an item.
KERNEL void paint5(__global const uchar *restrict from, __global const uchar *restrict to,
                   __global const uint *restrict blocks, __global uint *restrict out, uint pitch, uint width,
                   uint height, uint outWords, uint blocksX, uint blocksY, uint shift, int phase, int farWeight,
                   int toWeight, uint flags, uint firstRow) {
    if (shift == 0) {
        const uint w5 = GROUP_X() * 64 + ITEM(), y5 = (firstRow & ~1u) + 2u * GROUP_Y();
        if (w5 < outWords && y5 < height) {
            paint5Item(from, to, blocks, out, pitch, (int) width, (int) height, (int) w5, (int) y5, (int) firstRow,
                       (int) blocksX, (int) blocksY, phase, farWeight, toWeight, flags);
        }
        return;
    }
    const uint w = GROUP_X() * 64 + ITEM(), y = firstRow + GROUP_Y();
    if (w >= outWords || y >= height) {
        return;
    }
    out[y * (pitch / 4) + w] = paint5Colour4(from, to, blocks, pitch, (int) width, (int) height, (int) w, (int) y,
                                             (int) blocksX, (int) blocksY, phase, farWeight, toWeight, flags);
}

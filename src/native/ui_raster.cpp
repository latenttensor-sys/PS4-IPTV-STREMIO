// SPDX-License-Identifier: GPL-3.0-only
#include "ui_raster.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace native {

    namespace {
        uint32_t bits(float v) {
            uint32_t w;
            memcpy(&w, &v, 4);
            return w;
        }

        float real(uint32_t w) {
            float v;
            memcpy(&v, &w, 4);
            return v;
        }

        // (floor() and ceil() are function calls on the console's processor without this; |v| stays far below 2^31)
        int down(double v) {
            const int i = (int) v;
            return i - (i > v ? 1 : 0);
        }

        // GPUs keep vertices on a grid of 1/256 pixel: edges shared by two triangles are then exactly the same
        double snap(float v) { return down(std::min(std::max((double) v, -16384.0), 16384.0) * 256 + 0.5) * (1.0 / 256); }

        // the first pixel whose centre is at or after v
        int firstPixel(double v) { return -down(0.5 - v); }

        // rows: a centre exactly on an upper edge is outside and on a lower one inside (OpenGL's rows start at the
        // bottom, so its "top-left" rule is this one on the screen)
        int firstRow(double v) { return down(v - 0.5) + 1; }

        bool sameColour(const UiVertex &a, const UiVertex &b) { return memcmp(a.rgba, b.rgba, 4) == 0; }

        uint32_t colour(const UiVertex &v) {
            return (uint32_t) v.rgba[0] | (uint32_t) v.rgba[1] << 8 | (uint32_t) v.rgba[2] << 16
                   | (uint32_t) v.rgba[3] << 24;
        }

        bool finite(const UiVertex &v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.u) && std::isfinite(v.v);
        }
    }

    void UiScene::begin(int width, int height) {
        w = width;
        h = height;
        columns = (w + UI_BIN - 1) / UI_BIN;
        rows = (h + UI_BIN - 1) / UI_BIN;
        background = 0;
        primitives.clear();
        generations.clear();
        covers.clear();
        binWords.clear();
    }

    void UiScene::clear(uint32_t rgba) {
        primitives.clear();
        generations.clear();
        covers.clear();
        background = rgba;
    }

    uint32_t *UiScene::add(uint32_t flags, const UiRect &range, const UiTexture *texture, bool cover) {
        const size_t at = primitives.size();
        primitives.resize(at + UP_WORDS, 0);
        uint32_t *p = primitives.data() + at;
        if (texture != nullptr) {
            flags |= UF_TEXTURE | (texture->nearest ? UF_NEAREST : 0u) | (texture->repeat ? UF_REPEAT : 0u);
            const auto address = (uint64_t) (uintptr_t) texture->texels;
            p[UP_TEXTURE] = (uint32_t) address;
            p[UP_TEXTURE + 1] = (uint32_t) (address >> 32);
            p[UP_TEXTURE_SIZE] = (uint32_t) texture->width | (uint32_t) texture->height << 16;
            p[UP_TEXTURE_PITCH] = (uint32_t) texture->pitch;
        }
        p[UP_FLAGS] = flags;
        p[UP_X] = (uint32_t) range.x0 | (uint32_t) range.x1 << 16;
        p[UP_Y] = (uint32_t) range.y0 | (uint32_t) range.y1 << 16;
        generations.push_back(texture != nullptr ? texture->generation : 0);
        covers.push_back(cover ? 1 : 0);
        return p;
    }

    // colour and texture coordinates as planes over the screen, from three corners
    void UiScene::shade(uint32_t *p, const UiVertex &a, const UiVertex &b, const UiVertex &c, const UiTexture *texture) {
        const double ax = snap(a.x), ay = snap(a.y), bx = snap(b.x) - ax, by = snap(b.y) - ay, cx = snap(c.x) - ax,
                cy = snap(c.y) - ay;
        const double area = bx * cy - cx * by;   // never 0 here
        const double originX = (p[UP_X] & 0xffff) + 0.5 - ax, originY = (p[UP_Y] & 0xffff) + 0.5 - ay;
        auto plane = [&](uint32_t *out, double va, double vb, double vc) {
            const double db = vb - va, dc = vc - va;
            const double dx = (db * cy - dc * by) / area, dy = (dc * bx - db * cx) / area;
            out[0] = bits((float) dx);
            out[1] = bits((float) dy);
            out[2] = bits((float) (va + dx * originX + dy * originY));
        };
        if (sameColour(a, b) && sameColour(a, c)) {
            p[UP_COLOUR] = colour(a);
        } else {
            p[UP_FLAGS] |= UF_SHADED;
            for (int i = 0; i < 4; i++) {
                plane(p + UP_SHADE + 3 * i, a.rgba[i], b.rgba[i], c.rgba[i]);
            }
        }
        if (texture != nullptr) {
            plane(p + UP_UV, (double) a.u * texture->width, (double) b.u * texture->width, (double) c.u * texture->width);
            plane(p + UP_UV + 3, (double) a.v * texture->height, (double) b.v * texture->height,
                  (double) c.v * texture->height);
        }
    }

    // two triangles that make one rectangle along the axes, with colours and texture coordinates that continue from one
    // into the other: one primitive without edges (text, pictures, boxes)
    bool UiScene::rectangle(const UiVertex *v, const UiTexture *texture, bool blend, const UiRect &clip) {
        double xs[6], ys[6];
        xs[0] = snap(v[0].x), ys[0] = snap(v[0].y);
        double x0 = xs[0], x1 = x0, y0 = ys[0], y1 = y0;
        for (int i = 1; i < 6; i++) {
            xs[i] = snap(v[i].x), ys[i] = snap(v[i].y);
            x0 = std::min(x0, xs[i]), x1 = std::max(x1, xs[i]), y0 = std::min(y0, ys[i]), y1 = std::max(y1, ys[i]);
        }
        if (x1 <= x0 || y1 <= y0) {
            return false;
        }
        const UiVertex *corner[4] = {nullptr, nullptr, nullptr, nullptr};
        int cornerOf[6];
        for (int i = 0; i < 6; i++) {
            const double x = xs[i], y = ys[i];
            if ((x != x0 && x != x1) || (y != y0 && y != y1)) {
                return false;
            }
            const int at = (x == x1 ? 1 : 0) | (y == y1 ? 2 : 0);
            cornerOf[i] = at;
            if (corner[at] == nullptr) {
                corner[at] = &v[i];
            } else if (!sameColour(*corner[at], v[i]) || (texture != nullptr && (corner[at]->u != v[i].u || corner[at]->v != v[i].v))) {
                return false;
            }
        }
        // each triangle three different corners, together all four, the shared side a diagonal
        int set[2] = {0, 0};
        for (int i = 0; i < 6; i++) {
            set[i / 3] |= 1 << cornerOf[i];
        }
        const int shared = set[0] & set[1];
        if (__builtin_popcount((unsigned) set[0]) != 3 || __builtin_popcount((unsigned) set[1]) != 3 || (set[0] | set[1]) != 15
            || (shared != 0b1001 && shared != 0b0110)) {
            return false;
        }
        // one plane for all four corners
        for (int i = 0; i < 4; i++) {
            if (corner[0]->rgba[i] + corner[3]->rgba[i] != corner[1]->rgba[i] + corner[2]->rgba[i]) {
                return false;
            }
        }
        if (texture != nullptr && (std::fabs(corner[0]->u + corner[3]->u - corner[1]->u - corner[2]->u) > 1e-6f
                                   || std::fabs(corner[0]->v + corner[3]->v - corner[1]->v - corner[2]->v) > 1e-6f)) {
            return false;
        }
        const UiRect r = {std::max(firstPixel(x0), clip.x0), std::max(firstRow(y0), clip.y0),
                          std::min(firstPixel(x1), clip.x1), std::min(firstRow(y1), clip.y1)};
        if (r.x0 >= r.x1 || r.y0 >= r.y1) {
            return true;   // nothing to draw
        }
        const bool solid = !blend || (corner[0]->rgba[3] == 255 && corner[1]->rgba[3] == 255 && corner[2]->rgba[3] == 255
                                      && corner[3]->rgba[3] == 255 && (texture == nullptr || texture->opaque));
        shade(add(blend ? 0u : (uint32_t) UF_REPLACE, r, texture, solid), *corner[0], *corner[1], *corner[2], texture);
        return true;
    }

    void UiScene::triangle(const UiVertex *v, const UiTexture *texture, bool blend, const UiRect &clip) {
        double x[3], y[3];
        for (int i = 0; i < 3; i++) {
            x[i] = snap(v[i].x);
            y[i] = snap(v[i].y);
        }
        const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (area == 0) {
            return;
        }
        const UiRect r = {std::max(firstPixel(std::min({x[0], x[1], x[2]})), clip.x0),
                          std::max(firstRow(std::min({y[0], y[1], y[2]})), clip.y0),
                          std::min(firstPixel(std::max({x[0], x[1], x[2]})) + 1, clip.x1),
                          std::min(firstRow(std::max({y[0], y[1], y[2]})) + 1, clip.y1)};
        if (r.x0 >= r.x1 || r.y0 >= r.y1) {
            return;
        }
        uint32_t flags = UF_TRIANGLE | (blend ? 0u : (uint32_t) UF_REPLACE);
        float edge[9];
        for (int i = 0; i < 3; i++) {
            const int from = area > 0 ? i : (i + 1) % 3, to = area > 0 ? (i + 1) % 3 : i;
            // inside is where a x + b y + c > 0 (y down, corners clockwise on the screen)
            const double a = y[from] - y[to], b = x[to] - x[from], c = x[from] * y[to] - x[to] * y[from];
            edge[3 * i] = (float) a;
            edge[3 * i + 1] = (float) b;
            edge[3 * i + 2] = (float) c;
            if (a > 0 || (a == 0 && b < 0)) {   // a left side, or a lower one (firstRow)
                flags |= UF_CLOSED0 << i;
            }
        }
        uint32_t *p = add(flags, r, texture, false);
        for (int i = 0; i < 9; i++) {
            p[UP_EDGE + i] = bits(edge[i]);
        }
        shade(p, v[0], v[1], v[2], texture);
    }

    void UiScene::triangles(const UiVertex *v, size_t count, const UiTexture *texture, bool blend, const UiRect &clip) {
        if (texture != nullptr && (texture->texels == nullptr || texture->width < 1 || texture->height < 1)) {
            return;   // a texture without memory: not drawn
        }
        const UiRect c = {std::max(clip.x0, 0), std::max(clip.y0, 0), std::min(clip.x1, w), std::min(clip.y1, h)};
        if (c.x0 >= c.x1 || c.y0 >= c.y1) {
            return;
        }
        for (size_t i = 0; i + 3 <= count; i += 3) {
            if (!finite(v[i]) || !finite(v[i + 1]) || !finite(v[i + 2])) {
                continue;
            }
            if (i + 6 <= count && finite(v[i + 3]) && finite(v[i + 4]) && finite(v[i + 5])
                && rectangle(v + i, texture, blend, c)) {
                i += 3;
                continue;
            }
            triangle(v + i, texture, blend, c);
        }
    }

    void UiScene::underlay(const UiTexture &texture, int x, int y) {
        const UiRect r = {std::max(x, 0), std::max(y, 0), std::min(x + texture.width, w), std::min(y + texture.height, h)};
        if (texture.texels == nullptr || r.x0 >= r.x1 || r.y0 >= r.y1) {
            return;
        }
        UiTexture t = texture;
        t.nearest = true;
        uint32_t *p = add(UF_PREMULTIPLIED, r, &t, false);
        p[UP_UV] = bits(1);
        p[UP_UV + 2] = bits((float) (r.x0 - x) + 0.5f);
        p[UP_UV + 4] = bits(1);
        p[UP_UV + 5] = bits((float) (r.y0 - y) + 0.5f);
        // under the rest: to the front of the list
        std::rotate(primitives.begin(), primitives.end() - UP_WORDS, primitives.end());
        std::rotate(generations.begin(), generations.end() - 1, generations.end());
        std::rotate(covers.begin(), covers.end() - 1, covers.end());
    }

    template<typename Visit>
    void UiScene::visitBins(const uint32_t *p, Visit visit) const {
        const int x0 = (int) (p[UP_X] & 0xffff) / UI_BIN, x1 = ((int) (p[UP_X] >> 16) - 1) / UI_BIN;
        const int y0 = (int) (p[UP_Y] & 0xffff) / UI_BIN, y1 = ((int) (p[UP_Y] >> 16) - 1) / UI_BIN;
        const bool edges = (p[UP_FLAGS] & UF_TRIANGLE) != 0 && (x1 > x0 || y1 > y0);
        for (int by = y0; by <= y1; by++) {
            for (int bx = x0; bx <= x1; bx++) {
                bool touched = true;
                for (int e = 0; edges && touched && e < 3; e++) {
                    const float a = real(p[UP_EDGE + 3 * e]), b = real(p[UP_EDGE + 3 * e + 1]), c = real(p[UP_EDGE + 3 * e + 2]);
                    // the square's corner farthest inside (a whole pixel more than its centres: never too strict)
                    const float cx = (float) (a > 0 ? (bx + 1) * UI_BIN : bx * UI_BIN);
                    const float cy = (float) (b > 0 ? (by + 1) * UI_BIN : by * UI_BIN);
                    touched = a * cx + b * cy + c >= 0;
                }
                if (touched) {
                    visit(bx, by);
                }
            }
        }
    }

    void UiScene::finish() {
        const size_t squares = (size_t) columns * (size_t) rows, n = count();
        // what an opaque rectangle covers completely needs nothing that was drawn before it: the first one to draw
        std::vector<uint32_t> firstOf(squares, 0);
        for (size_t i = 0; i < n; i++) {
            if (covers[i] == 0) {
                continue;
            }
            const uint32_t *p = primitives.data() + i * UP_WORDS;
            const int x0 = (int) (p[UP_X] & 0xffff), x1 = (int) (p[UP_X] >> 16), y0 = (int) (p[UP_Y] & 0xffff),
                    y1 = (int) (p[UP_Y] >> 16);
            for (int by = (y0 + UI_BIN - 1) / UI_BIN; by < rows && std::min((by + 1) * UI_BIN, h) <= y1; by++) {
                for (int bx = (x0 + UI_BIN - 1) / UI_BIN; bx < columns && std::min((bx + 1) * UI_BIN, w) <= x1; bx++) {
                    firstOf[(size_t) by * columns + bx] = (uint32_t) i;
                }
            }
        }
        binCounts.assign(squares, 0);
        for (size_t i = 0; i < n; i++) {
            visitBins(primitives.data() + i * UP_WORDS, [&](int bx, int by) {
                const size_t at = (size_t) by * columns + bx;
                binCounts[at] += i >= firstOf[at];
            });
        }
        size_t total = 2 * squares;
        binWords.resize(total);
        for (size_t i = 0; i < squares; i++) {
            binWords[2 * i] = (uint32_t) total;
            binWords[2 * i + 1] = 0;
            total += binCounts[i];
        }
        binWords.resize(total);
        for (size_t i = 0; i < n; i++) {
            visitBins(primitives.data() + i * UP_WORDS, [&](int bx, int by) {
                const size_t at = (size_t) by * columns + bx;
                if (i >= firstOf[at]) {
                    binWords[binWords[2 * at] + binWords[2 * at + 1]++] = (uint32_t) i;
                }
            });
        }
    }

    uint64_t UiScene::hash() const {
        uint64_t v = 1469598103934665603ull ^ background;
        auto mix = [&](const std::vector<uint32_t> &words) {
            for (uint32_t word: words) {
                v = (v ^ word) * 1099511628211ull;
                v ^= v >> 29;
            }
        };
        mix(primitives);
        mix(generations);
        return v;
    }
}

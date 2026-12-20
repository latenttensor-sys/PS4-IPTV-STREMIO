// NG20: what the console's renderer can draw, and what V7 puts into the filter chain so that a picture it cannot draw
// as decoded is still shown with its colours reproduced as closely as the console allows.
//
// The renderer is mpv 0.34.1's OpenGL renderer as PacBrew built it for the PS4: it has no shader compiler, only five
// precompiled shaders, found by the SHA-256 of the GLSL mpv generates (ra_ps4.c). mpv generates other GLSL for other
// colour descriptions; a shader that is not among the five fails, and mpv fills the whole picture with its error blue.
// Measured with tests/v7-ng20/shader_oracle (the console's own ra_gl.c / ra_ps4.c, every shader hashed as on the
// console; it reproduces all five known hashes), the renderer draws:
//   - planar YUV, 8 to 16 bits, any chroma subsampling, any matrix but BT.2020 constant luminance, either range
//     (not RGB, grey, alpha, semi-planar NV12 / P010);
//   - SDR with the primaries BT.709 or BT.601 and the transfer BT.1886 or sRGB: the default shader;
//   - HDR10 (PQ) with primaries other than BT.709, and only when its peak is exactly 10000 / 203 (mpv writes the peak
//     into the GLSL; PacBrew precompiled the BT.2390 tone mapping of a file without HDR metadata). Every HDR10 file
//     WITH metadata (MaxCLL or the mastering display's peak) was the error blue.
// It does not draw HLG, BT.2020 / P3 / BT.470M primaries, linear light or other transfers.
//
// What V7 does for those (input: mpv's video-params, the decoder's picture before the filters):
//   Convert   the picture format: FFmpeg's scale to 8-bit 4:2:0 ahead of everything (NG19's conversion), RGB with
//             BT.709 coefficients and tagged as such (swscale's default is BT.601, which mpv reads as BT.709 in HD);
//   Hdr10     the peak is declared 10000 / 203 (mpv's format filter; no pixel is touched): the console's own HDR10
//             shader decodes PQ, tone-maps with BT.2390 and maps BT.2020 to BT.709. Its tone curve then assumes a
//             10000 nit master: a 1000 nit master is shown darker above ~30 nit (docs: tests/v7-ng20/COLOUR.md);
//   Mapped    NG20-FIX1: V7's v7colour filter converts every pixel as mpv itself would have drawn it (the GLSL mpv
//             generates for the description: linearisation, HLG's OOTF, BT.2390 tone mapping against the signal's
//             real peak, the gamut mapping to BT.709, its output curve) into 8-bit BT.709 SDR, on the console's graphics
//             processor (player/colour/: colour.cl, colour_gpu.h). 4:2:0 pictures up to 1920x1088, width a multiple of
//             8; every description colour_tables.h knows (all inputs given explicitly: untagged pictures keep mpv's
//             reading). HDR10 with metadata included: tone mapped for its real peak, not for 10000 nit.
//             NG20 used FFmpeg's colorspace filter on the processor: ~118 ms a 1080p picture on the console (8 fps),
//             and HLG only read as BT.2020's SDR curve; it is no longer used;
//   Approx    only the description is changed (no pixel): when v7colour cannot convert the picture (no graphics
//             processor, it failed or was too slow for this file, another layout, a description it does not know).
//             The colours are then less saturated or off, but the picture is drawn. HDR10 then keeps Hdr10;
//   Native    nothing.
// NG28 ("fit"): a 4:2:0 picture larger than 1920x1088 (4K) is halved on the graphics processor by v7colour, ahead of
// V7's processing: with its colour mapping (Mapped), or with none ("plain": a picture the renderer draws as it is). The
// console's screen is 1080p at most: the renderer then gets a picture of its size (no 4K upload, no 10 -> 8 bit
// conversion by mpv on the processor), and V7's processing (smoothing, restoration: 1920x1088 at most) can work on it.
// Only where the FFmpeg linked in has the filter's modes and the graphics processor converts (`fit` of plan()); when
// the converter is too slow or fails for the file, the player plans without it (as before NG28).
// NEXT1-FIX1 ("cpu fit"): a deep (more than 8 bits) or undrawable 4:2:0 / 4:2:2 / 4:4:4 picture larger than 1920x1088
// that the graphics processor cannot halve (4096 wide DCI: halved it is 2048 > 1920; or the converter refused the file)
// is scaled on the processor to the largest size within 1920x1088 that keeps its shape, 8-bit 4:2:0, by FFmpeg's scale
// in one pass with the filter graph's threads given (o=[threads=3]: the console's own processor count is not something
// FFmpeg can read there). Before, mpv's own single-threaded conversion made a full-size 8-bit copy and the renderer
// uploaded 4096x2160 (console: 7 of 24 pictures a second). Measured on the PC with the console's mpv 0.34.1 + FFmpeg 5.0
// (tests/next1fix1/fitbench.cpp, the 4096x2160 HDR10 step, one core): 4.3 - 4.8 ms of processor time a picture instead
// of 7.7, and 4.6 times fewer pixels to draw; the colour mapping then runs on the graphics processor at the new size.
//
// No mpv and no time source in here: the host tests drive it.
#ifndef PS4IPTV_PLAYER_COLOUR_PLAN_H
#define PS4IPTV_PLAYER_COLOUR_PLAN_H

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "colour/colour_tables.h"

namespace colourplan {

    // mpv's names (video/csputils.c, 0.34.1)
    struct Params {
        std::string pixfmt;      // "yuv420p", "yuv420p10", "gbrp", ...
        std::string matrix;      // colormatrix: "bt.709", "bt.601", "bt.2020-ncl", "rgb", ...
        std::string levels;      // "limited", "full"
        std::string primaries;   // "bt.709", "bt.2020", "display-p3", ...
        std::string gamma;       // "bt.1886", "srgb", "pq", "hlg", ...
        std::string light;       // "display", "hlg", ...
        double peak = 0;         // sig-peak, relative to 203 nit
        int width = 0, height = 0;
        double fps = 0;          // the picture rate the filters see

        bool known() const { return !pixfmt.empty(); }
    };

    enum class Kind { Native, Convert, Hdr10, Mapped, Approx };

    struct Plan {
        Kind kind = Kind::Native;
        bool gpu = false;            // NG20-FIX1: mapped by v7colour (the graphics processor)
        bool mapLate = false;        // NG20-FIX1: v7colour after V7's processing (a deep picture, which it passes)
        bool fit = false;            // NG28: v7colour halves the picture (larger than 1920x1088), ahead of everything
        bool cpuFit = false;         // NEXT1-FIX1: or FFmpeg's scale makes it fit on the processor (convertFilter)
        int fitWidth = 0, fitHeight = 0;   // NG28: its size then
        bool convert = false;        // the picture format needs converting (ahead of V7's processing)
        std::string convertFilter;   // that conversion (lavfi graph), "" when none
        std::string convertOptions;  // NEXT1-FIX1: the conversion graph's own options (mpv's lavfi o=), "" when none
        std::string mapFilter;       // the colour conversion (lavfi graph), "" when none
        std::string tagFilter;       // mpv's format filter options (description only), "" when none
        bool direct = false;         // V7_NATIVE: the decoder's picture goes to V7's own compositor as it is (directPlan)
        bool reduce = false;         // NATIVE5: brought to 8 bits for V7's processing, its colours untouched (nativePlan)
        std::string summary;         // for the log and the technical information (English, technical)

        bool operator==(const Plan &o) const {
            return kind == o.kind && direct == o.direct && reduce == o.reduce && mapLate == o.mapLate && fit == o.fit && cpuFit == o.cpuFit && convert == o.convert
                   && convertFilter == o.convertFilter && convertOptions == o.convertOptions
                   && mapFilter == o.mapFilter && tagFilter == o.tagFilter;
        }
        bool operator!=(const Plan &o) const { return !(*this == o); }
    };

    // the only HDR peak the console's HDR10 shader was compiled for: 10000 nit / mpv's reference white (203 nit)
    constexpr double PQ_PEAK = 10000.0 / 203.0;
    constexpr const char *PQ_PEAK_TEXT = "49.261086";
    // NG20-FIX1: the pictures v7colour converts (player/colour/colour_gpu.h)
    constexpr int MAP_MAX_WIDTH = 1920, MAP_MAX_HEIGHT = 1088;
    constexpr int WIDE_FIT_MAX_WIDTH = 2048;   // NEXT2 EXPERIMENTAL wide fit (colourgpu::Converter::WIDE_FIT_WIDTH)

    inline bool startsWith(const std::string &s, const char *p) { return s.rfind(p, 0) == 0; }

    // planar YUV without alpha: yuv420p, yuv422p10, yuv444p16, yuv410p, ... (mpv names "yuvj" formats yuv + full range)
    inline bool planarYuv(const std::string &name) {
        // FFmpeg's full-range names (yuvj420p, yuvj422p, yuvj444p) are the same layouts
        const std::string f = startsWith(name, "yuvj") ? "yuv" + name.substr(4) : name;
        if (!startsWith(f, "yuv") || f.size() < 7) {
            return false;
        }
        const std::string sub = f.substr(3, 3);
        if (sub != "420" && sub != "422" && sub != "444" && sub != "410" && sub != "411" && sub != "440") {
            return false;
        }
        if (f[6] != 'p') {
            return false;
        }
        for (size_t i = 7; i < f.size(); i++) {
            if (f[i] < '0' || f[i] > '9') {
                return false;
            }
        }
        return true;
    }

    inline int depthOf(const std::string &name) {
        const std::string f = startsWith(name, "yuvj") ? "yuv" + name.substr(4) : name;
        return planarYuv(f) && f.size() > 7 ? std::atoi(f.c_str() + 7) : 8;
    }

    inline bool sdrPrimaries(const std::string &p) {
        return p == "bt.709" || p == "bt.601-525" || p == "bt.601-625" || p == "auto" || p.empty();
    }
    inline bool sdrGamma(const std::string &g) { return g == "bt.1886" || g == "srgb" || g == "auto" || g.empty(); }
    inline bool displayLight(const std::string &l) { return l == "display" || l == "auto" || l.empty(); }
    inline bool rgbLike(const Params &p) { return p.matrix == "rgb" || p.matrix == "xyz"; }

    // the drawn picture is one the console's shaders cover
    inline bool drawable(const Params &p) {
        if (!planarYuv(p.pixfmt) || rgbLike(p) || p.matrix == "bt.2020-cl" || !displayLight(p.light)) {
            return false;
        }
        if (p.gamma == "pq") {
            return !(p.primaries == "bt.709" || p.primaries == "auto" || p.primaries.empty())
                   && std::fabs(p.peak - PQ_PEAK) < 0.001;
        }
        return sdrPrimaries(p.primaries) && sdrGamma(p.gamma);
    }

    inline std::string hdrName(const std::string &gamma) { return gamma == "pq" ? "HDR10 (PQ)" : "HLG"; }

    // 4:2:0 planar YUV, 8 to 16 bits: what v7colour reads
    inline bool yuv420(const std::string &name) {
        const std::string f = startsWith(name, "yuvj") ? "yuv" + name.substr(4) : name;
        return planarYuv(f) && f.substr(3, 3) == "420";
    }

    // the filter options v7colour gets: the description as mpv reads it ("" when v7colour cannot convert it: why)
    inline std::string gpuMap(const Params &p, std::string &why, int maxWidth = MAP_MAX_WIDTH) {
        colourmap::Source src;
        if (!yuv420(p.pixfmt)) {
            why = "not 4:2:0";
            return "";
        }
        if (p.width <= 0 || p.height <= 0 || p.width % 8 != 0 || p.height % 2 != 0) {
            why = "width not a multiple of 8";
            return "";
        }
        if (p.width > maxWidth || p.height > MAP_MAX_HEIGHT) {
            why = maxWidth > MAP_MAX_WIDTH ? "larger than 2048x1088" : "larger than 1920x1088";
            return "";
        }
        if (!colourmap::describe(p.matrix, p.levels, p.primaries, p.gamma, p.peak, depthOf(p.pixfmt), src, why)) {
            why = "unknown " + why;
            return "";
        }
        auto name = [](const std::string &v, const char *d) { return v.empty() || v == "auto" ? std::string(d) : v; };
        char peak[32];
        snprintf(peak, sizeof(peak), "%.6f", colourmap::hdr(src.trc) ? src.peak : 0.0);
        return "v7colour=matrix=" + name(p.matrix, "bt.709") + ":levels=" + name(p.levels, "limited") + ":primaries="
               + name(p.primaries, "bt.709") + ":gamma=" + name(p.gamma, "bt.1886") + ":peak=" + peak;
    }

    // NG28: the size a picture larger than MAP_MAX_WIDTH x MAP_MAX_HEIGHT is halved to (as colourgpu::Converter::
    // fitSize); false: not larger, or too large even halved
    // NEXT2 EXPERIMENTAL wide: the halved picture may be up to WIDE_FIT_MAX_WIDTH wide (4096 wide DCI -> 2048x1080)
    inline bool fitSize(int w, int h, int &ow, int &oh, bool wide = false) {
        if (w <= MAP_MAX_WIDTH && h <= MAP_MAX_HEIGHT) {
            return false;
        }
        ow = w / 16 * 8;
        oh = h / 4 * 2;
        return ow >= 8 && oh >= 2 && ow <= (wide ? WIDE_FIT_MAX_WIDTH : MAP_MAX_WIDTH) && oh <= MAP_MAX_HEIGHT;
    }

    // NEXT1-FIX1: the size the processor scales a picture larger than MAP_MAX_WIDTH x MAP_MAX_HEIGHT to: the largest
    // within it that keeps the shape, width a multiple of 8 (gpuMap's rule), height even; false: not larger
    inline bool cpuFitSize(int w, int h, int &ow, int &oh) {
        if (w <= 0 || h <= 0 || (w <= MAP_MAX_WIDTH && h <= MAP_MAX_HEIGHT)) {
            return false;
        }
        const double s = std::min((double) MAP_MAX_WIDTH / w, (double) MAP_MAX_HEIGHT / h);
        ow = (int) (w * s) / 8 * 8;
        oh = (int) (h * s) / 2 * 2;
        return ow >= 8 && oh >= 2;
    }

    // NEXT2 §3 (the 2160p24 start freeze, NEXT1FIX1 console 409 ms): the renderer's input is the plan's own. A picture
    // from before the plan is drawable too (mpv's 4K yuv420p): when the plan makes the picture smaller (fit / cpu fit)
    // only its size ends the wait, or the paused start is released early and the filter's reconfiguration (the second
    // VO setup, ~0.4 s) happens while the clock runs
    inline bool composable(const Params &p);

    inline bool planOutput(const Plan &plan, const Params &out) {
        if (plan.direct) {   // NATIVE5: and of the plan's size and depth when it changes them for the processing
            return composable(out) && (!plan.reduce || depthOf(out.pixfmt) == 8)
                   && (!(plan.fit || plan.cpuFit) || (out.width == plan.fitWidth && out.height == plan.fitHeight));
        }
        if (!drawable(out)) {
            return false;
        }
        if ((plan.fit || plan.cpuFit) && plan.fitWidth > 0 && plan.fitHeight > 0) {
            return out.width == plan.fitWidth && out.height == plan.fitHeight;
        }
        return true;
    }

    constexpr int CPU_FIT_THREADS = 3;   // NEXT1-FIX1: beside the decoder's 6 (vd-lavc-threads) on 7 usable cores

    // NG28: v7colour's options for a halved picture ("" when it cannot be: why); plain: no colour mapping
    inline std::string fitMap(const Params &p, bool plain, std::string &why, bool wide = false) {
        int ow = 0, oh = 0;
        if (!yuv420(p.pixfmt)) {
            why = "not 4:2:0";
            return "";
        }
        if (!fitSize(p.width, p.height, ow, oh, wide)) {
            why = "too large even halved";
            return "";
        }
        Params q = p;
        q.width = ow;   // gpuMap's own size checks, for the halved picture
        q.height = oh;
        const std::string map = gpuMap(q, why, wide ? WIDE_FIT_MAX_WIDTH : MAP_MAX_WIDTH);
        return map.empty() ? "" : map + ":fit=1" + (plain ? ":plain=1" : "");
    }

    // gpu: v7colour can convert on this console for this file (NG20-FIX1: colourbridge::usable(), not refused for it);
    // fit (NG28): and halve a picture larger than 1920x1088 (the filter has the modes); cpuFit (NEXT1-FIX1): a deep or
    // undrawable picture larger than 1920x1088 that is not halved there is scaled on the processor (see above)
    // wideFit (NEXT2 EXPERIMENTAL, the Validation's play-4k-dci-gpu only): a 4096 wide picture halved on the graphics
    // processor to 2048 wide instead of the cpu fit (the renderer scales it; V7's processing does not take it)
    inline Plan plan(const Params &in, bool gpu = false, bool fit = false, bool cpuFit = false, bool wideFit = false) {
        Plan out;
        if (!in.known()) {
            out.summary = "unknown";
            return out;
        }
        Params p = in;
        if (!planarYuv(p.pixfmt) || rgbLike(p)) {
            out.convert = true;
            out.kind = Kind::Convert;
            if (rgbLike(p)) {
                out.convertFilter = "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p,"
                                    "setparams=colorspace=bt709:range=tv";
                p.matrix = "bt.709";
                p.levels = "limited";
            } else {
                out.convertFilter = "format=yuv420p";
            }
            p.pixfmt = "yuv420p";
            out.summary = in.pixfmt + " converted to 8-bit 4:2:0";
        }
        int fitW = 0, fitH = 0;
        bool large = gpu && fit && fitSize(p.width, p.height, fitW, fitH, wideFit);
        // NEXT1-FIX1: halved on the graphics processor only when it really can (4:2:0, a description it maps)
        if (large) {
            std::string why;
            large = !fitMap(p, drawable(p), why, wideFit).empty();
        }
        int cpuW = 0, cpuH = 0;
        if (cpuFit && !large && !out.convert && cpuFitSize(p.width, p.height, cpuW, cpuH)
            && (depthOf(p.pixfmt) > 8 || !drawable(p))) {
            char f[160];
            snprintf(f, sizeof(f), "scale=w=%d:h=%d:flags=bilinear,format=yuv420p", cpuW, cpuH);
            out.convert = true;
            out.cpuFit = true;
            out.fitWidth = cpuW;
            out.fitHeight = cpuH;
            out.convertFilter = f;
            out.convertOptions = "threads=" + std::to_string(CPU_FIT_THREADS);
            out.kind = Kind::Convert;
            out.summary = std::to_string(p.width) + "x" + std::to_string(p.height) + " " + p.pixfmt + " scaled to "
                          + std::to_string(cpuW) + "x" + std::to_string(cpuH)
                          + " 8-bit 4:2:0 on the processor (too large for the graphics processor's halving)";
            p.pixfmt = "yuv420p";
            p.width = cpuW;
            p.height = cpuH;
        }
        auto halved = [&out, fitW, fitH]() {
            out.fit = true;
            out.fitWidth = fitW;
            out.fitHeight = fitH;
            out.gpu = true;
            out.mapLate = false;   // ahead of V7's processing: it gets the halved 8-bit picture
            out.summary += (out.summary.empty() ? "" : "; ") + std::to_string(fitW) + "x" + std::to_string(fitH)
                           + (fitW > MAP_MAX_WIDTH ? " (halved on the graphics processor, EXPERIMENTAL wide)"
                                                   : " (halved on the graphics processor)");
        };
        if (drawable(p)) {
            if (!out.convert) {
                out.summary = p.gamma == "pq" ? "HDR10 (PQ) tone mapped to SDR" : "SDR, as decoded";
            } else if (out.cpuFit) {
                out.summary += p.gamma == "pq" ? "; HDR10 (PQ) tone mapped to SDR" : "; SDR";
            }
            std::string fitWhy;
            const std::string map = large ? fitMap(p, true, fitWhy, wideFit) : "";
            if (!map.empty()) {
                out.mapFilter = map;   // the description stays: the renderer draws it as before, only smaller
                halved();
            }
            return out;
        }
        auto add = [&out](const std::string &s) { out.summary += (out.summary.empty() ? "" : "; ") + s; };
        const bool hlg = p.gamma == "hlg";
        if (sdrPrimaries(p.primaries) && sdrGamma(p.gamma) && p.matrix != "bt.2020-cl") {
            // only the light / peak description is off: corrected, no pixel touched
            out.tagFilter = "light=display:sig-peak=1";
            out.kind = std::max(out.kind, Kind::Mapped);
            add("SDR, light description corrected");
            return out;
        }
        std::string why = "no graphics processor";
        std::string map = large ? fitMap(p, false, why, wideFit) : "";
        const bool fitted = !map.empty();
        if (map.empty()) {
            map = gpu ? gpuMap(p, why) : "";
        }
        if (!map.empty()) {
            // NG20-FIX1: every pixel as mpv would have drawn it, then described as what it is: BT.709 SDR
            out.mapFilter = map;
            out.tagFilter = "primaries=bt.709:gamma=bt.1886:light=display:sig-peak=1";
            out.gpu = true;
            out.mapLate = depthOf(p.pixfmt) > 8;
            out.kind = std::max(out.kind, Kind::Mapped);
            char nit[48];
            snprintf(nit, sizeof(nit), "%.0f nit", (p.peak > 1.0001 ? p.peak : p.gamma == "pq" ? PQ_PEAK : 1000 / 203.0)
                                                   * 203.0);
            add(p.gamma == "pq" ? std::string("HDR10 (PQ) tone mapped to SDR as mpv does, for ") + nit + " (graphics processor)"
                : hlg ? std::string("HLG tone mapped to SDR as mpv does, for ") + nit + " (graphics processor)"
                : p.primaries + " / " + p.gamma + " converted to BT.709 as mpv does (graphics processor)");
            if (fitted) {
                halved();
            }
            return out;
        }
        if (p.gamma == "pq") {
            // the console's HDR10 shader: only the peak (and a BT.709 tag, which PQ does not really carry) differ
            std::string tags;
            if (std::fabs(p.peak - PQ_PEAK) >= 0.001) {
                tags = std::string("sig-peak=") + PQ_PEAK_TEXT;
            }
            if (p.primaries == "bt.709" || p.primaries == "auto" || p.primaries.empty()) {
                tags += std::string(tags.empty() ? "" : ":") + "primaries=bt.2020";
            }
            if (p.matrix == "bt.2020-cl") {
                tags += std::string(tags.empty() ? "" : ":") + "colormatrix=bt.2020-ncl";
            }
            if (!displayLight(p.light)) {
                tags += std::string(tags.empty() ? "" : ":") + "light=display";
            }
            out.tagFilter = tags;
            out.kind = std::max(out.kind, Kind::Hdr10);
            char peak[32];
            snprintf(peak, sizeof(peak), "%.0f", p.peak * 203.0);
            const bool metadata = p.peak > 0 && std::fabs(p.peak - PQ_PEAK) >= 0.001;
            add(std::string("HDR10 (PQ) tone mapped to SDR (") + (metadata ? std::string(peak) + " nit" : "no")
                + " metadata, curve for 10000 nit)" + (metadata ? " (not converted: " + why + ")" : ""));
            return out;
        }
        // description only: the picture is drawn, its colours are approximate
        std::string tags;
        auto tag = [&tags](const std::string &s) { tags += (tags.empty() ? "" : ":") + s; };
        if (!sdrPrimaries(p.primaries)) {
            tag("primaries=bt.709");
        }
        if (!sdrGamma(p.gamma)) {
            tag("gamma=bt.1886");
        }
        if (p.matrix == "bt.2020-cl") {
            tag("colormatrix=bt.2020-ncl");
        }
        if (!displayLight(p.light) || hlg || p.peak > 1.0001) {
            tag("light=display");
            tag("sig-peak=1");
        }
        out.tagFilter = tags;
        out.kind = std::max(out.kind, Kind::Approx);
        add(std::string(hlg ? "HLG" : p.primaries + " / " + p.gamma) + " shown as BT.709 SDR, colours approximate"
            + " (not converted: " + why + ")");
        return out;
    }

    // ---- V7_NATIVE (src/native): the compositor on the graphics processor takes the decoder's picture where it is and
    // does in one step what the renderer, the halving and v7colour did: size, colours (HDR10 and HLG tone mapped with
    // BT.2390 for their real peak, or sent on as HDR10), interface. No filter touches the picture.

    // the layouts compose.cl reads
    inline bool composable(const Params &p) {
        return p.pixfmt == "yuv420p" || p.pixfmt == "yuvj420p" || p.pixfmt == "yuv420p10" || p.pixfmt == "nv12"
               || p.pixfmt == "p010";
    }

    // NATIVE5: the native path's one plan, with V7's processing (smoothing, restoration) as without it. The compositor
    // does every colour step for every picture (HDR10 / HLG tone mapped with BT.2390 on brightness, hue kept, for the
    // signal's real peak; gamut; HDR10 output when the screen takes it), so a film looks the same with Premium on or
    // off. NATIVE4 sent a picture the processing needed changed through v7colour's older mpv-like mapping to BT.709
    // SDR instead (a 4K HDR film with Premium on), and left the processing out for 10-bit pictures (1080p HDR, and
    // every HDR picture on an HDR screen).
    // The processing takes 8-bit 4:2:0 pictures of at most 1920x1088. Anything else is only brought there, ahead of
    // it, its signal and description unchanged (PQ stays PQ, BT.2020 stays BT.2020, the HDR metadata stays):
    //   larger, 4:2:0      halved on the graphics processor (v7colour fit + plain: 2x2 means, 10 -> 8 bits with an
    //                      8x8 ordered dither), else scaled to fit on the processor (FFmpeg's scale, as "cpu fit")
    //   deeper, 4:2:0      10 -> 8 bits on the graphics processor (v7colour plain, the same dither), else FFmpeg
    //   other layouts      FFmpeg's format=yuv420p
    // gpuReduce: v7colour works on this console for this file (colourbridge::usable(), not refused, modes there).
    inline Plan nativePlan(const Params &p, bool processing, bool gpuReduce, bool hdrOutput) {
        Plan out;
        out.direct = true;
        if (!p.known()) {
            out.summary = "unknown";
            return out;
        }
        const bool deep = planarYuv(p.pixfmt) ? depthOf(p.pixfmt) > 8 : p.pixfmt == "p010";
        const bool large = p.width > MAP_MAX_WIDTH || p.height > MAP_MAX_HEIGHT;
        std::string what;
        auto add = [&what](const std::string &t) { what += (what.empty() ? "" : "; ") + t; };
        if (rgbLike(p)) {
            out.convert = true;
            out.convertFilter = "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p,setparams=colorspace=bt709:range=tv";
            add(p.pixfmt + " converted to 8-bit 4:2:0");
        } else if (processing && (deep || large || !yuv420(p.pixfmt))) {
            std::string why;
            const std::string fit = large && gpuReduce ? fitMap(p, true, why) : "";
            const std::string reduced = !large && deep && gpuReduce && yuv420(p.pixfmt) ? gpuMap(p, why) : "";
            int cw = 0, ch = 0;
            if (!fit.empty()) {
                fitSize(p.width, p.height, out.fitWidth, out.fitHeight);
                out.fit = out.gpu = true;
                out.mapFilter = fit;
                add(std::to_string(out.fitWidth) + "x" + std::to_string(out.fitHeight)
                    + (deep ? " 8-bit" : "") + " for V7's processing (halved on the graphics processor, colours untouched)");
            } else if (!reduced.empty()) {
                out.gpu = true;
                out.mapFilter = reduced + ":plain=1";
                add("8-bit for V7's processing (graphics processor, colours untouched)");
            } else if (large && cpuFitSize(p.width, p.height, cw, ch)) {
                char f[160];
                snprintf(f, sizeof(f), "scale=w=%d:h=%d:flags=bilinear,format=yuv420p", cw, ch);
                out.convert = out.cpuFit = true;
                out.fitWidth = cw;
                out.fitHeight = ch;
                out.convertFilter = f;
                out.convertOptions = "threads=" + std::to_string(CPU_FIT_THREADS);
                add(std::to_string(cw) + "x" + std::to_string(ch) + " 8-bit for V7's processing (processor, colours untouched)");
            } else {
                out.convert = true;
                out.convertFilter = "format=yuv420p";
                add(p.pixfmt + " to 8-bit 4:2:0 for V7's processing (processor, colours untouched)");
            }
            out.reduce = true;
        } else if (!composable(p)) {
            out.convert = true;
            out.convertFilter = deep ? "format=yuv420p10" : "format=yuv420p";
            add(p.pixfmt + (deep ? " converted to 10-bit 4:2:0" : " converted to 8-bit 4:2:0"));
        }
        out.kind = out.convert ? Kind::Convert : Kind::Native;
        const bool hdr = p.gamma == "pq" || p.gamma == "hlg";
        const bool wide = !hdr && !sdrPrimaries(p.primaries);   // NATIVE5: P3, BT.2020, BT.470M, ... by the compositor
        if (hdr || wide) {
            out.kind = std::max(out.kind, Kind::Mapped);
        }
        char nit[48] = "";
        if (p.gamma == "pq") {
            const bool metadata = p.peak > 0 && std::fabs(p.peak - PQ_PEAK) >= 0.001;
            snprintf(nit, sizeof(nit), metadata ? " for %.0f nit" : " for 1000 nit (no metadata)", p.peak * 203.0);
        }
        add(wide ? "SDR " + p.primaries + (hdrOutput ? " in the HDR10 output's BT.2020" : " mapped to BT.709, hue kept")
                       + " by V7's compositor"
            : !hdr ? std::string("SDR, drawn by V7's compositor")
                 : hdrName(p.gamma) + (hdrOutput ? std::string(" to HDR10 output")
                                                 : std::string(" tone mapped to SDR") + nit + ", hue kept") + " by V7's compositor");
        out.summary = what;
        return out;
    }

    // NATIVE4's (no processing: nativePlan's own result)
    inline Plan directPlan(const Params &p, bool hdrOutput) { return nativePlan(p, false, false, hdrOutput); }

    // what the picture came from, for the technical information: "BT.2020", "HLG", "1000 nit", "" (SDR as decoded)
    inline std::string fromText(const Params &p) {
        if (p.gamma == "pq") {
            char nit[32];
            snprintf(nit, sizeof(nit), "%.0f nit", p.peak * 203.0);
            return p.peak > 0 && std::fabs(p.peak - PQ_PEAK) >= 0.001 ? nit : "";
        }
        if (p.gamma == "hlg") {
            return "HLG";
        }
        const std::string &q = p.primaries;
        std::string prim = q == "bt.2020" ? "BT.2020" : q == "display-p3" ? "Display P3" : q == "dci-p3" ? "DCI-P3"
                         : q == "bt.470m" ? "BT.470M" : sdrPrimaries(q) ? "" : q;
        if (!sdrGamma(p.gamma)) {
            prim += (prim.empty() ? "" : " / ") + p.gamma;
        }
        return prim;
    }

    // The filter chain V7 sets (mpv's vf), in this order:
    //   @v7fmt  the picture format conversion (the plan's, or NG19's 8-bit 4:2:0 for a renderer re-open)
    //   @v7cs   the colour conversion (NG20-FIX1: v7colour, 8-bit 4:2:0 out): ahead of V7's processing for an 8-bit
    //           picture (the processing sees 8-bit 4:2:0 as before, and converts the pictures it makes from converted
    //           ones), after it for a deeper one (which the processing passes untouched, as before: it never
    //           processed HDR); after the deinterlacer when there is one (its chroma would mix an interlaced
    //           picture's fields)
    //   @v7     V7's processing           @v7deint  the deinterlacer (given complete, with its label)
    //   @v7tag  mpv's format filter: the description only, last
    inline std::string chain(const Plan &p, bool convertForRenderer, bool processing, const std::string &deint) {
        std::string c;
        auto add = [&c](const std::string &f) { c += (c.empty() ? "" : ",") + f; };
        if (p.convert && !p.convertOptions.empty()) {
            add("@v7fmt:lavfi=graph=[" + p.convertFilter + "]:o=[" + p.convertOptions + "]");   // NEXT1-FIX1
        } else if (p.convert) {
            add("@v7fmt:lavfi=[" + p.convertFilter + "]");
        } else if (convertForRenderer) {
            add("@v7fmt:lavfi=[format=yuv420p]");
        }
        const std::string map = p.mapFilter.empty() ? "" : "@v7cs:lavfi=[" + p.mapFilter + "]";
        const bool early = deint.empty() && !p.mapLate;
        if (!map.empty() && early) {
            add(map);
        }
        if (processing) {
            add("@v7:lavfi=[v7video]");
        }
        if (!deint.empty()) {
            add(deint);
        }
        if (!map.empty() && !early) {
            add(map);
        }
        if (!p.tagFilter.empty()) {
            add("@v7tag:format=" + p.tagFilter);
        }
        return c;
    }

    // NG20: the last resort when a planned picture still has no shader: everything described as 8-bit BT.709 SDR
    inline Plan safe(const Params &in) {
        Plan out = plan(in);
        if (!out.convert && !planarYuv(in.pixfmt)) {
            out.convert = true;
            out.convertFilter = "format=yuv420p";
        }
        out.mapFilter.clear();
        out.tagFilter = std::string("primaries=bt.709:gamma=bt.1886:light=display:sig-peak=1")
                        + (in.matrix == "bt.2020-cl" ? ":colormatrix=bt.2020-ncl" : "");
        out.kind = Kind::Approx;
        out.summary = "shown as BT.709 SDR (last resort), colours approximate";
        return out;
    }
}

#endif // PS4IPTV_PLAYER_COLOUR_PLAN_H

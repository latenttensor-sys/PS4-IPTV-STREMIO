// SPDX-License-Identifier: GPL-3.0-only
// V7 native video path: the tables compose.cl works with (matrices and look-up tables, all whole numbers), built on the
// processor for one source / display pair. Also the test card's codes. No system calls: the PC tests drive it.
#ifndef V7_NATIVE_COMPOSE_TABLES_H
#define V7_NATIVE_COMPOSE_TABLES_H

#include <cstdint>
#include <string>
#include <vector>

namespace native {

    // the same numbers as compose.cl
    enum : uint32_t {
        NC_YUV = 0, NC_GAMUT = 12, NC_FLAGS = 21, NC_LUT1 = 32, NC_LUT2 = NC_LUT1 + 4096, NC_LUT3 = NC_LUT2 + 8192,
        NC_LUT4 = NC_LUT3 + 256, NC_LUT5 = NC_LUT4 + 11264, NC_WORDS = NC_LUT5 + 11264, NC_LUMA = 22, NC_LUMA_OUT = 25, NC_DITHER = 1, NC_NO_GAMUT = 2,
        NC_PASSTHROUGH = 4, NC_TONE = 8, NC_SQUEEZE = 16, NC_SCENE = 32, NC_LINEAR_MAX = 16777215
    };

    // compose.cl's LUT2 entry for light (Q24) and the light an entry stands for (the middle of its range)
    uint32_t lightIndex(uint32_t lin);
    double indexLight(uint32_t index);
    enum : uint32_t { NF_INTERLEAVED = 1, NF_WIDE = 2, NF_MSB = 4 };
    enum : uint32_t { NO_ARGB8 = 0, NO_ABGR8 = 1, NO_A2RGB10 = 2 };

    // VideoOut pixel formats (shadPS4's model; console-checked by the native lab)
    enum : uint32_t {
        VO_A8R8G8B8_SRGB = 0x80000000u, VO_A8B8G8R8_SRGB = 0x80002200u, VO_A2R10G10B10 = 0x88060000u,
        VO_A2R10G10B10_SRGB = 0x88000000u, VO_A2R10G10B10_BT2020_PQ = 0x88740000u
    };

    enum class Matrix { Bt601, Bt709, Bt2020 };
    enum class Transfer { Sdr, Pq, Hlg };

    struct Source {
        Matrix matrix = Matrix::Bt709;
        bool fullRange = false;
        Transfer transfer = Transfer::Sdr;
        bool bt2020 = false;          // BT.2020 primaries (else BT.709, or `primaries`)
        // NATIVE5: the primaries as chromaticities (x, y: red, green, blue, white); all 0: not given (bt2020 says)
        double primaries[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        double peakNits = 0;          // PQ: MaxCLL or the mastering display's peak; <= 0: 1000
    };

    struct Display {
        bool pq = false;              // a BT.2020 PQ display buffer (HDR output); else SDR BT.709
        bool eightBit = true;         // SDR only: an 8-bit buffer (dithered from 10 bits)
        double sdrWhiteNits = 203;    // HDR output: where SDR white (the UI, SDR video) lands (BT.2408)
        double sdrPeakNits = 203;     // SDR output: the brightness HDR is tone mapped to (SDR white)
    };

    struct Tables {
        std::vector<uint32_t> words;   // NC_WORDS
        std::string summary;           // for the log
        bool passthrough = false;      // codes go through unchanged (no linear light)
    };

    Tables buildTables(const Source &source, const Display &display);

    // the test card (compose.cl card): 16 grey steps, 8 bars, background; 41 codes
    std::vector<uint32_t> cardCodes(bool pq);

    // NATIVE5: the source's primaries' linear RGB to the display's (BT.709 for SDR, BT.2020 for PQ), white adapted
    // (Bradford) when the whites differ (DCI-P3), as mpv's relative colorimetric intent; false: the same primaries
    bool gamutMatrix(const Source &source, bool pqDisplay, double m[9]);
    // and the source's luminance weights (the middle row of its RGB -> XYZ)
    void lumaWeights(const Source &source, double w[3]);
    // the primaries' name for the log: "BT.709", "BT.2020", "Display P3", "DCI-P3", "BT.601 525", ...
    std::string primariesName(const Source &source);

    // colour maths (exposed for the tests)
    double pqToNits(double code01);
    double nitsToPq(double nits);
    double bt2390(double nits, double sourcePeak, double targetPeak);   // tone mapping in the PQ domain

    // the source format word of compose.cl for an FFmpeg-style description
    uint32_t sourceFormat(bool interleaved, int bits, bool msbAligned);

    // 16.16 step and the video rectangle (aspect kept, centred) for a picture shown on a display
    struct Placement {
        uint32_t stepX = 0, stepY = 0, x = 0, y = 0, w = 0, h = 0, taps = 1;
    };

    Placement place(int srcW, int srcH, double sampleAspect, int outW, int outH);

    // compose.cl's `taps` for these steps: 2 supersampled (shrinks by more than 1.5, not exactly 2), 3 bicubic (grows)
    uint32_t tapsFor(uint32_t stepX, uint32_t stepY);
}

#endif

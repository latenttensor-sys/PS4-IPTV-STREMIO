// NEXT4 §5: the true-peak stage at the sound output (src/player/tp_output.h), as SDL's PS4 output would drive it:
// 256-frame buffers of the port's format through process(). Off = the very same buffer; on = below -1 dBTP measured
// by an independent meter (tplimit::truePeak, 16x), quiet sound bit-exact (S16 too), delayed by latency().
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>

#include "check.h"
#include "../../src/player/tp_limiter.h"
#include "../../src/player/tp_output.h"

namespace {
    // fs/4 at 45 degrees: every sample at 0.707 of the amplitude, the true peak at the amplitude
    float sample(size_t f, int c, double amp) {
        return (float) (amp * std::sin(tplimit::PI / 2 * (double) f + tplimit::PI / 4 + c * 0.3));
    }

    double fakeTime = 0;
    double fakeNow() { return fakeTime += 0.0001; }
}

TEST(tp_output_shapes) {
    CHECK(tpout::shapeOf(1, 256, 48000).format == tpout::Format::S16 && tpout::shapeOf(1, 256, 48000).channels == 2);
    CHECK(tpout::shapeOf(4, 256, 48000).format == tpout::Format::Float && tpout::shapeOf(4, 256, 48000).channels == 2);
    CHECK(tpout::shapeOf(7, 512, 48000).channels == 8 && tpout::shapeOf(7, 512, 48000).bytes() == 512u * 8 * 4);
    CHECK(tpout::shapeOf(0x01000004u, 256, 48000).format == tpout::Format::Float);   // attribute bits above the id
    CHECK(!tpout::shapeOf(9, 256, 48000).supported());
}

TEST(tp_output_off_is_the_old_path) {
    tpout::Stage stage;
    stage.open(7, tpout::shapeOf(4, 256, 48000));
    std::vector<float> buf(512, 0.5f);
    CHECK(stage.process(7, buf.data()) == buf.data());          // off by default: the very same buffer
    stage.setEnabled(true);
    CHECK(stage.process(8, buf.data()) == buf.data());          // another port: never touched
    CHECK(stage.process(7, nullptr) == nullptr);                // the drain call
    CHECK(stage.process(7, buf.data()) != buf.data());          // on: the stage's copy
    stage.setEnabled(false);
    CHECK(stage.process(7, buf.data()) == buf.data());          // off again: untouched at once
    CHECK(!stage.stats().active);
}

TEST(tp_output_float_stereo_limits_true_peak) {
    tpout::Stage stage;
    const tpout::Shape shape = tpout::shapeOf(4, 256, 48000);
    stage.open(3, shape);
    stage.setEnabled(true);
    const size_t buffers = 400, frames = buffers * 256;   // 2.1 s
    std::vector<float> in(frames * 2), out(frames * 2);
    for (size_t f = 0; f < frames; f++) {
        for (int c = 0; c < 2; c++) in[f * 2 + c] = sample(f, c, 1.2);   // +1.6 dBTP, samples at 0.85
    }
    for (size_t b = 0; b < buffers; b++) {
        const void *got = stage.process(3, &in[b * 512], fakeNow);
        std::memcpy(&out[b * 512], got, 512 * sizeof(float));
    }
    const double before = tplimit::dB(tplimit::truePeak(in.data(), frames, 2, 64, frames - 64));
    const double after = tplimit::dB(tplimit::truePeak(out.data(), frames, 2, 4800, frames - 64));
    CHECK(before > 1.4);
    CHECK(after <= -0.95);   // -1 dBTP ceiling, measured by the independent 16x meter
    const tpout::Stats s = stage.stats();
    CHECK(s.active && s.buffers == buffers && s.frames == frames && s.reduced > frames / 2);
    CHECK(s.deepestDb < -2 && s.latencyMs > 5 && s.latencyMs < 5.5);
    CHECK(s.share() > 0 && s.worstMs > 0);
    CHECK(tpout::describe(s).find("float stereo 48000 Hz") != std::string::npos);
}

TEST(tp_output_s16_quiet_is_bit_exact_and_delayed) {
    tpout::Stage stage;
    stage.open(5, tpout::shapeOf(1, 256, 48000));
    stage.setEnabled(true);
    const size_t buffers = 40, frames = buffers * 256;
    std::vector<int16_t> in(frames * 2), out(frames * 2);
    uint32_t seed = 7;
    for (auto &v: in) {
        seed = seed * 1664525u + 1013904223u;
        v = (int16_t) ((int32_t) (seed >> 16) % 3000 - 1500);   // about -27 dBFS: far below the ceiling
    }
    for (size_t b = 0; b < buffers; b++) {
        std::memcpy(&out[b * 512], stage.process(5, &in[b * 512]), 512 * sizeof(int16_t));
    }
    tplimit::Settings set;
    const int lag = tplimit::Limiter(set).latency();
    bool exact = true;
    for (size_t f = (size_t) lag; f < frames; f++) {
        for (int c = 0; c < 2; c++) exact = exact && out[f * 2 + c] == in[(f - (size_t) lag) * 2 + c];
    }
    CHECK(exact);
    for (int f = 0; f < lag; f++) CHECK(out[(size_t) f * 2] == 0);   // the delay line starts silent
    CHECK_EQ(stage.stats().reduced, 0ull);
}

// a loud 8-channel float port (the system's 7.1 format) is limited on all channels together
TEST(tp_output_eight_channels) {
    tpout::Stage stage;
    stage.open(9, tpout::shapeOf(7, 256, 48000));
    stage.setEnabled(true);
    const size_t buffers = 200, frames = buffers * 256;
    std::vector<float> in(frames * 8), out(frames * 8);
    for (size_t f = 0; f < frames; f++) {
        for (int c = 0; c < 8; c++) in[f * 8 + c] = sample(f, c, c == 2 ? 1.5 : 0.3);   // the centre loud
    }
    for (size_t b = 0; b < buffers; b++) {
        std::memcpy(&out[b * 256 * 8], stage.process(9, &in[b * 256 * 8]), 256 * 8 * sizeof(float));
    }
    // a full-scale 12 kHz tone off the detector's 4x grid is the worst case of 4x detection (cos(pi/16): up to
    // 0.17 dB read low): the -1 dBTP ceiling is the headroom that keeps the output below 0 dBTP even there
    const double tp = tplimit::dB(tplimit::truePeak(out.data(), frames, 8, 4800, frames - 64));
    std::printf("     8-channel worst-case tone: output %.2f dBTP (ceiling -1.00)\n", tp);
    CHECK(tp <= -0.8);
}

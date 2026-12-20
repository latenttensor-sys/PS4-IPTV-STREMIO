// NEXT3 §8: the audio lab's channel walk (src/platform/audio_walk.h): channel k carries exactly k beeps, nothing
// else sounds on it, the level stays at -20 dBFS, the LFE slot of an 8-channel format gets 60 Hz.
#include <cmath>
#include <cstring>
#include <vector>

#include "check.h"
#include "../../src/platform/audio_walk.h"

namespace {
    // decode the walk of one format into per-channel samples
    std::vector<std::vector<double>> render(unsigned channels, bool isFloat) {
        const audiowalk::Plan plan(channels);
        const size_t total = plan.totalFrames(), block = 256, bytes = isFloat ? 4 : 2;
        std::vector<std::vector<double>> out(channels);
        std::vector<uint8_t> buf(block * channels * bytes);
        for (size_t first = 0; first < total; first += block) {
            plan.fill(isFloat, first, block, buf.data());
            for (size_t i = 0; i < block && first + i < total; i++) {
                for (unsigned c = 0; c < channels; c++) {
                    const uint8_t *p = buf.data() + (i * channels + c) * bytes;
                    double v;
                    if (isFloat) { float f; std::memcpy(&f, p, 4); v = f; }
                    else { int16_t s; std::memcpy(&s, p, 2); v = s / 32767.0; }
                    out[c].push_back(v);
                }
            }
        }
        return out;
    }

    int beeps(const std::vector<double> &x) {   // runs of sound separated by at least 50 ms of silence
        int n = 0;
        size_t quiet = 1u << 30;
        for (double v: x) {
            if (std::fabs(v) > 1e-4) {
                if (quiet > 2400) n++;
                quiet = 0;
            } else {
                quiet++;
            }
        }
        return n;
    }

    int zeroCrossingsHz(const std::vector<double> &x) {   // the tone of the first beep, from its zero crossings
        size_t a = 0;
        while (a < x.size() && std::fabs(x[a]) < 1e-4) a++;
        const size_t n = audiowalk::Plan::frames(audiowalk::BEEP_S);
        int crossings = 0;
        for (size_t i = a + 1; i < a + n && i < x.size(); i++) crossings += (x[i - 1] < 0) != (x[i] < 0);
        return (int) std::lround(crossings / 2.0 / audiowalk::BEEP_S);
    }
}

TEST(audio_walk_channel_k_beeps_k_times_8ch_float_and_s16) {
    for (bool isFloat: {true, false}) {
        const auto ch = render(8, isFloat);
        for (unsigned c = 0; c < 8; c++) CHECK_EQ(beeps(ch[c]), (int) c + 1);
    }
}

TEST(audio_walk_stereo_left_then_right) {
    const auto ch = render(2, true);
    CHECK_EQ(beeps(ch[0]), 1);
    CHECK_EQ(beeps(ch[1]), 2);
    size_t firstL = 0, firstR = 0;
    while (std::fabs(ch[0][firstL]) < 1e-4) firstL++;
    while (std::fabs(ch[1][firstR]) < 1e-4) firstR++;
    CHECK(firstL < firstR);
}

TEST(audio_walk_one_channel_at_a_time_level_and_tones) {
    const auto ch = render(8, true);
    double peak = 0;
    for (size_t i = 0; i < ch[0].size(); i++) {
        int sounding = 0;
        for (unsigned c = 0; c < 8; c++) {
            sounding += std::fabs(ch[c][i]) > 1e-4;
            peak = std::max(peak, std::fabs(ch[c][i]));
        }
        CHECK(sounding <= 1);
        if (sounding > 1) break;
    }
    CHECK(peak <= audiowalk::LEVEL + 1e-6);
    CHECK(peak > audiowalk::LEVEL * 0.9);
    CHECK(std::abs(zeroCrossingsHz(ch[0]) - 440) <= 10);
    CHECK(std::abs(zeroCrossingsHz(ch[3]) - 60) <= 10);    // LFE slot
    const auto st = render(2, true);
    CHECK(std::abs(zeroCrossingsHz(st[1]) - 440) <= 10);   // no LFE in stereo
}

TEST(audio_walk_length_fits_the_watchdog) {
    CHECK(audiowalk::Plan(8).seconds() < 16.0);
    CHECK(audiowalk::Plan(2).seconds() < 3.0);
    CHECK(std::string(audiowalk::presumedName(8, true, 4)) == "back left");
    CHECK(std::string(audiowalk::presumedName(8, false, 4)) == "side left");
}

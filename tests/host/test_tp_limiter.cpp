// NEXT3 §7 EXPERIMENTAL: the true-peak limiter (src/player/tp_limiter.h), measured with an independent reference meter
#include "check.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

#include "../../src/player/tp_limiter.h"

namespace {
    const int RATE = 48000;

    // interleaved stereo: a sine at fs/4 with a 45 degree phase: its samples are 0.707 of its true peak `a`
    std::vector<float> quarterRate(double a, size_t frames, int channels = 2) {
        std::vector<float> x(frames * channels);
        for (size_t n = 0; n < frames; n++) {
            const float v = (float) (a * std::sin(tplimit::PI * (double) n / 2 + tplimit::PI / 4));
            for (int c = 0; c < channels; c++) x[n * channels + c] = v;
        }
        return x;
    }

    // a film-like loud passage: a few tones and noise bursts, true peak about +5 dBFS. fullBand: white noise up to
    // 24 kHz (a worst case); otherwise the noise is low-passed at 18 kHz, as film codecs deliver it (AAC, AC-3, E-AC-3
    // and DTS cut near 16-20 kHz)
    std::vector<float> loudPassage(size_t frames, bool fullBand = false) {
        std::vector<float> x(frames * 2);
        uint32_t seed = 12345;
        for (size_t n = 0; n < frames; n++) {
            seed = seed * 1664525u + 1013904223u;
            const double noise = ((double) (seed >> 8) / (1 << 24) - 0.5) * 2;
            const double t = (double) n / RATE;
            const double burst = (n / (RATE / 4)) % 2 == 1 ? 0.6 * noise : 0.05 * noise;
            const double tones = 0.45 * std::sin(2 * tplimit::PI * 997 * t) + 0.35 * std::sin(2 * tplimit::PI * 11025.3 * t + 1);
            x[n * 2] = (float) (tones + burst);
            x[n * 2 + 1] = (float) (0.8 * tones - burst);
        }
        if (fullBand) return x;
        // a 127-tap Kaiser-windowed low-pass at 18 kHz
        const int H = 63;
        std::vector<double> h(2 * H + 1);
        for (int k = -H; k <= H; k++) {
            const double fc = 18000.0 / RATE;
            const double sinc = k == 0 ? 2 * fc : std::sin(2 * tplimit::PI * fc * k) / (tplimit::PI * k);
            const double u = (double) k / H;
            h[(size_t) (k + H)] = sinc * tplimit::bessel0(8 * std::sqrt(1 - u * u)) / tplimit::bessel0(8);
        }
        std::vector<float> y(x.size(), 0.0f);
        for (size_t n = 0; n < frames; n++) {
            for (int c = 0; c < 2; c++) {
                double acc = 0;
                for (int k = -H; k <= H; k++) {
                    const long long i = (long long) n + k;
                    if (i >= 0 && i < (long long) frames) acc += h[(size_t) (k + H)] * x[(size_t) i * 2 + c];
                }
                y[n * 2 + c] = (float) acc;
            }
        }
        return y;
    }

    // the true peak of interleaved stereo away from both ends (the start's delay line and the hard cut at the end)
    double tpInside(const std::vector<float> &y, int channels, size_t skip) {
        const size_t frames = y.size() / channels;
        return tplimit::dB(tplimit::truePeak(y.data(), frames, channels, skip, frames - skip));
    }

    std::vector<float> run(tplimit::Limiter &l, const std::vector<float> &x) {
        std::vector<float> y(x.size());
        // in uneven blocks, as mpv hands them over
        size_t f = 0, frames = x.size() / l.settings().channels;
        size_t block = 37;
        while (f < frames) {
            const size_t n = std::min(block, frames - f);
            l.process(&x[f * l.settings().channels], &y[f * l.settings().channels], n);
            f += n;
            block = block * 7 % 2048 + 1;
        }
        return y;
    }
}

TEST(tp_limiter_below_the_ceiling_is_the_input_delayed_bit_for_bit) {
    tplimit::Limiter l;
    const std::vector<float> x = quarterRate(0.85, RATE);   // true peak 0.85 < 0.891
    const std::vector<float> y = run(l, x);
    const int lat = l.latency();
    CHECK(lat == (int) std::lround(5.0 * RATE / 1000) + tplimit::TAPS / 2 + 1);
    bool same = true;
    for (size_t i = (size_t) lat * 2; i < y.size(); i++) same &= y[i] == x[i - (size_t) lat * 2];
    CHECK(same);
    for (int i = 0; i < lat * 2; i++) CHECK(y[(size_t) i] == 0.0f);   // the delay line starts silent
    CHECK(l.reducedShare() == 0 && l.deepestDb() == 0);
}

TEST(tp_limiter_catches_peaks_between_the_samples) {
    // sample peaks 0.849 (-1.4 dBFS: a sample-peak limiter at -1 dBFS would do nothing), true peak 1.2 (+1.6 dBTP)
    const std::vector<float> x = quarterRate(1.2, RATE / 2);
    float samplePeak = 0;
    for (float v: x) samplePeak = std::max(samplePeak, std::fabs(v));
    CHECK(samplePeak < 0.86f);
    const double inTp = tpInside(x, 2, 400);
    CHECK(std::fabs(inTp - tplimit::dB(1.2)) < 0.02);   // the reference meter reads it right
    tplimit::Limiter l;
    const std::vector<float> y = run(l, x);
    const double tp = tpInside(y, 2, 400);
    CHECK(tp <= -1.0 + 0.1);   // the ceiling, within 0.1 dB of the reference meter
    CHECK(tp > -1.6);          // and not much below it: no over-reduction
}

TEST(tp_limiter_film_like_passage_keeps_the_ceiling_without_clicks) {
    const std::vector<float> x = loudPassage(RATE * 2);
    const double inTp = tpInside(x, 2, 400);
    CHECK(inTp > 1.0);
    tplimit::Limiter l;
    const std::vector<float> y = run(l, x);
    const double outTp = tpInside(y, 2, 400);
    std::printf("    tp limiter: film-like input %+.2f dBTP -> %+.2f dBTP, deepest %.2f dB, %.1f %% of frames reduced\n",
                inTp, outTp, l.deepestDb(), 100 * l.reducedShare());
    CHECK(outTp <= -1.0 + 0.1);
    CHECK(l.deepestDb() < -1 && l.deepestDb() > -8);
    // a worst case (white noise up to 24 kHz, which 4x detection under-reads by up to about 0.6 dB near 24 kHz): the
    // -1 dBTP ceiling's headroom still keeps it below full scale
    const std::vector<float> wide = loudPassage(RATE * 2, true);
    tplimit::Limiter w;
    const std::vector<float> wy = run(w, wide);
    const double wideTp = tpInside(wy, 2, 400);
    std::printf("    tp limiter: full-band worst case %+.2f dBTP -> %+.2f dBTP\n", tpInside(wide, 2, 400), wideTp);
    CHECK(wideTp < -0.2);
    // the gain moves smoothly: out / in per sample (where the input is not tiny) never jumps by more than 0.05 dB
    const int lat = l.latency();
    double prev = 0, worst = 0;
    for (size_t n = (size_t) lat; n < y.size() / 2; n++) {
        const float in = x[(n - lat) * 2];
        if (std::fabs(in) < 0.05f) continue;
        const double g = tplimit::dB(std::fabs(y[n * 2] / in));
        if (prev != 0) worst = std::max(worst, std::fabs(g - prev));
        prev = g;
    }
    CHECK(worst < 0.05);
}

TEST(tp_limiter_latency_and_linked_channels) {
    // an impulse comes out latency() frames later, unchanged
    tplimit::Settings s;
    s.channels = 6;
    tplimit::Limiter l(s);
    std::vector<float> x((size_t) RATE / 10 * 6, 0.0f);
    x[0] = 0.5f;
    std::vector<float> y = run(l, x);
    CHECK(y[(size_t) l.latency() * 6] == 0.5f);
    // one loud channel lowers all six by the same gain (the image does not move)
    tplimit::Limiter m(s);
    std::vector<float> z = quarterRate(0.5, RATE / 2, 6);
    for (size_t n = 0; n < z.size() / 6; n++) z[n * 6 + 2] *= 3;   // the centre: true peak 1.5
    y = run(m, z);
    bool linked = true;
    for (size_t n = (size_t) m.latency() + 2000; n < y.size() / 6; n++) {
        const size_t i = n - m.latency();
        if (std::fabs(z[i * 6]) < 0.1f) continue;
        const double g0 = y[n * 6] / z[i * 6], g2 = y[n * 6 + 2] / z[i * 6 + 2];
        linked &= std::fabs(g0 - g2) < 1e-5;
    }
    CHECK(linked && m.deepestDb() < -4);
}

TEST(tp_limiter_returns_to_bit_exact_after_the_release) {
    std::vector<float> x = quarterRate(1.4, RATE / 4);          // loud for 0.25 s
    const std::vector<float> quiet = quarterRate(0.5, RATE * 3);   // then 3 s well below the ceiling
    x.insert(x.end(), quiet.begin(), quiet.end());
    tplimit::Limiter l;
    const std::vector<float> y = run(l, x);
    const size_t lat = (size_t) l.latency();
    // the last second: exactly the input again (the gain snapped back to 1, no rounding left over)
    bool exact = true;
    for (size_t n = x.size() / 2 - RATE; n < x.size() / 2; n++) exact &= y[n * 2] == x[(n - lat) * 2];
    CHECK(exact);
    CHECK(l.reducedShare() > 0.05 && l.reducedShare() < 0.6);
}

TEST(tp_limiter_processor_time_on_this_pc) {
    const std::vector<float> x = loudPassage(RATE * 10);
    tplimit::Limiter l;
    std::vector<float> y(x.size());
    const auto t0 = std::chrono::steady_clock::now();
    l.process(x.data(), y.data(), x.size() / 2);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    tp limiter: 10 s of stereo in %.3f s on this PC (%.3f %% of one core; the console: tests/gpu-lab)\n",
                s, 10 * s);
    CHECK(s > 0);
}

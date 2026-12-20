// NEXT3 §7 EXPERIMENTAL (not in the player yet): a true-peak look-ahead limiter, host-testable and header-only.
//
// Why: V7's limiter (FFmpeg 5.0 alimiter, player/audio_fx.cpp) limits sample peaks. A loud downmix keeps peaks
// BETWEEN the samples that a DAC / TV reconstructs: the NEXT2 study measured +2.1 dBTP at V7's output, and alimiter
// also took up to 3.3 dB off where it did not need to (docs/v7-next2/N8-PREMIUM.md §2). This is the study's
// tests/next2-audio/tplimit.c made into a class: more taps, any channel count, a safe ceiling with headroom.
//
//   detection   every sample and the 3 points between it and the next (4x oversampling: a 4-phase polyphase
//               windowed-sinc interpolator, TAPS taps a phase), the largest over all channels (the channels are
//               limited together, so the image does not move)
//   gain        the gain each position needs (ceiling / peak, 1 below the ceiling), held as a minimum over the
//               look-ahead, released exponentially, then averaged over the look-ahead: the gain has reached what a
//               peak needs when the peak leaves, and moves smoothly (no step, no click)
//   delay       look-ahead + the interpolator's half length (5 ms + 9 samples at 48 kHz: 249 frames, 5.19 ms): latency()
//   untouched   below the ceiling the output is the input, delayed, bit for bit (gain exactly 1)
//
// Ceiling: -1 dBTP by default (EBU R128 / ITU-R BS.1770 practice), headroom for the converter after it and for the
// detector reading a little below a reference meter (the study's 12-tap version read about 0.2 dB low).
//
// Not covered (documented, NEXT2 study): mpv puts scaletempo AFTER V7's chain, so playback at a speed other than 1x can
// raise the true peak again. Integration (an FFmpeg filter in the console's build, or mpv's chain) needs the console's
// processor cost first: tests/gpu-lab's audio run measures this class on the console (LIMITER BENCH).

#ifndef PS4IPTV_PLAYER_TP_LIMITER_H
#define PS4IPTV_PLAYER_TP_LIMITER_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace tplimit {

    constexpr int PHASES = 4;    // 4x oversampled detection
#ifndef V7_TPLIMIT_TAPS
#define V7_TPLIMIT_TAPS 24
#endif
    constexpr int TAPS = V7_TPLIMIT_TAPS;   // a phase's taps (96-tap prototype): flat within 0.01 dB to 20 kHz at 48 kHz
    constexpr double PI = 3.14159265358979323846;

    struct Settings {
        double ceiling = 0.891251;   // -1.0 dBTP
        double lookaheadMs = 5;
        double releaseMs = 100;
        int channels = 2;
        int rate = 48000;
    };

    inline double dB(double linear) { return linear > 0 ? 20 * std::log10(linear) : -200; }

    inline double bessel0(double v) {   // I0, for Kaiser windows
        double r = 1, term = 1;
        for (int j = 1; j < 40; j++) {
            term *= (v / 2 / j) * (v / 2 / j);
            r += term;
        }
        return r;
    }

    // the 4-phase interpolator: fir[p][k] for the point p/4 after the centre sample, the centre at k = TAPS/2 - 1
    struct Interpolator {
        float fir[PHASES][TAPS] = {};

        Interpolator() {
            for (int p = 1; p < PHASES; p++) {
                double sum = 0;
                for (int k = 0; k < TAPS; k++) {
                    const double t = (k - TAPS / 2 + 1) - (double) p / PHASES;   // distance in input samples
                    const double x = PI * t;
                    const double sinc = std::fabs(t) < 1e-12 ? 1.0 : std::sin(x) / x;
                    const double u = t / (TAPS / 2.0);
                    const double w = std::fabs(u) <= 1 ? bessel0(5 * std::sqrt(1 - u * u)) / bessel0(5) : 0;   // Kaiser 5
                    fir[p][k] = (float) (sinc * w);
                    sum += fir[p][k];
                }
                for (int k = 0; k < TAPS; k++) fir[p][k] = (float) (fir[p][k] / sum);   // unity gain at DC
            }
        }
    };

    class Limiter {

    public:

        explicit Limiter(const Settings &s = Settings())
                : set(s), ch(std::max(1, s.channels)),
                  look((int) std::lround(std::max(0.0, s.lookaheadMs) * s.rate / 1000.0)),
                  rel(std::exp(-1.0 / (std::max(1.0, s.releaseMs) * s.rate / 1000.0))),
                  hist((size_t) ch * 2 * TAPS, 0.0f), delay((size_t) (look + 1) * ch, 0.0f), held((size_t) look + 1, 1.0f),
                  qpos((size_t) look + 4, 0), qval((size_t) look + 4, 1.0f), sum(look + 1) {}

        // samples (interleaved `channels`) in, the same count out, latency() frames later; in == out is allowed
        void process(const float *in, float *out, size_t frames) {
            const float ceiling = (float) set.ceiling;
            for (size_t f = 0; f < frames; f++, pos++) {
                float peak = 0;
                for (int c = 0; c < ch; c++) {
                    float *r = &hist[(size_t) c * 2 * TAPS];
                    r[hp] = r[hp + TAPS] = in[f * ch + c];
                    const float *h = r + hp + 1;   // the last TAPS inputs, oldest first
                    float m = std::fabs(h[TAPS / 2 - 1]);
                    for (int p = 1; p < PHASES; p++) {
                        float acc = 0;
                        for (int k = 0; k < TAPS; k++) acc += ip.fir[p][k] * h[k];
                        m = std::max(m, std::fabs(acc));
                    }
                    peak = std::max(peak, m);
                }
                hp = (hp + 1) % TAPS;
                const float g = peak > ceiling ? ceiling / peak : 1.0f;
                // the minimum over the last look + 3 positions (a monotonic queue: O(1) a sample on average): two more
                // than the average below, so that the averaged gain covers the peak's own sample and the next one (a
                // peak between two samples is found at the first)
                const int Q = look + 4;
                while (qn > 0 && qval[(size_t) ((qh + qn - 1) % Q)] >= g) qn--;
                qpos[(size_t) ((qh + qn) % Q)] = pos;
                qval[(size_t) ((qh + qn) % Q)] = g;
                qn++;
                while (qpos[(size_t) qh] <= pos - (look + 3)) {
                    qh = (qh + 1) % Q;
                    qn--;
                }
                const double mn = qval[(size_t) qh];
                // release: falls at once, rises back slowly; snaps to exactly 1 when within 1e-7 of it
                release = mn < release ? mn : mn + (release - mn) * rel;
                if (release > 1 - 1e-7) release = 1;
                const int slot = (int) (pos % (look + 1));
                if (held[(size_t) slot] < 1) below--;
                if (release < 1) below++;
                sum += release - held[(size_t) slot];
                held[(size_t) slot] = (float) release;
                if (below == 0) sum = look + 1;   // every held gain is 1: exactly 1 again (no rounding left over)
                const float gain = below == 0 ? 1.0f : (float) (sum / (look + 1));
                minGain = std::min(minGain, (double) gain);
                if (gain < 1) reduced++;
                for (int c = 0; c < ch; c++) {
                    const float centre = hist[(size_t) c * 2 * TAPS + hp + TAPS / 2 - 1];
                    const float old = delay[(size_t) slot * ch + c];
                    delay[(size_t) slot * ch + c] = centre;
                    out[f * ch + c] = old * gain;
                }
            }
        }

        // frames between an input sample and its output
        int latency() const { return TAPS / 2 + look + 1; }   // the interpolator's centre lag + the delay line

        double latencyMs() const { return latency() * 1000.0 / set.rate; }

        // what it did so far: the lowest gain (dB, <= 0) and the share of frames it reduced
        double deepestDb() const { return dB(minGain); }

        double reducedShare() const { return pos > 0 ? (double) reduced / (double) pos : 0; }

        const Settings &settings() const { return set; }

    private:

        Settings set;
        int ch;
        int look;
        double rel;
        Interpolator ip;
        std::vector<float> hist;    // per channel 2 * TAPS: the interpolator's input, written twice (no wrap)
        std::vector<float> delay;   // look + 1 frames
        std::vector<float> held;    // the released gains of the last look + 1 positions
        std::vector<int64_t> qpos;
        std::vector<float> qval;
        int qh = 0, qn = 0, hp = 0;
        int below = 0;              // how many held gains are below 1
        double sum;                 // of held
        double release = 1;
        double minGain = 1;
        int64_t pos = 0, reduced = 0;
    };

    // A reference meter (tests, the lab): the true peak of a signal by 16x oversampling with a long Kaiser-windowed
    // sinc (64 taps a phase, beta 8: flat within 0.01 dB to 20 kHz at 48 kHz), independent of the limiter's own
    // detector. Linear, all channels. The points measured are those from frame `first` up to `last` (exclusive;
    // 0 = the end); every frame of `x` is used around them. Beyond the ends the signal is taken as silent (a hard cut
    // has real overshoot of its own): keep the measured range halfTaps away from them.
    inline double truePeak(const float *x, size_t frames, int channels, size_t first = 0, size_t last = 0,
                           int oversample = 16, int halfTaps = 32) {
        if (last == 0 || last > frames) last = frames;
        auto i0 = [](double v) {
            double r = 1, term = 1;
            for (int j = 1; j < 40; j++) {
                term *= (v / 2 / j) * (v / 2 / j);
                r += term;
            }
            return r;
        };
        const double beta = 8;
        std::vector<std::vector<double>> fir((size_t) oversample, std::vector<double>((size_t) (2 * halfTaps)));
        for (int p = 0; p < oversample; p++) {
            double s = 0;
            for (int k = 0; k < 2 * halfTaps; k++) {
                const double t = (k - halfTaps + 1) - (double) p / oversample;
                const double sinc = std::fabs(t) < 1e-12 ? 1.0 : std::sin(PI * t) / (PI * t);
                const double u = t / halfTaps;
                const double w = std::fabs(u) <= 1 ? i0(beta * std::sqrt(1 - u * u)) / i0(beta) : 0;
                fir[(size_t) p][(size_t) k] = sinc * w;
                s += sinc * w;
            }
            for (double &v: fir[(size_t) p]) v /= s;
        }
        double peak = 0;
        for (int c = 0; c < channels; c++) {
            for (size_t n = first; n < last; n++) {
                peak = std::max(peak, (double) std::fabs(x[n * channels + c]));
                for (int p = 1; p < oversample; p++) {
                    double acc = 0;
                    for (int k = 0; k < 2 * halfTaps; k++) {
                        const long long i = (long long) n + k - halfTaps + 1;
                        if (i >= 0 && i < (long long) frames) acc += fir[(size_t) p][(size_t) k] * x[(size_t) i * channels + c];
                    }
                    peak = std::max(peak, std::fabs(acc));
                }
            }
        }
        return peak;
    }
}

#endif // PS4IPTV_PLAYER_TP_LIMITER_H

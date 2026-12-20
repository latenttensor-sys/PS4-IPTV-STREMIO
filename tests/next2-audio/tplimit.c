/* SPDX-License-Identifier: GPL-3.0-only
 * NEXT2 §9 study (PC only, not in V7): a low-cost TRUE-PEAK look-ahead limiter, to measure against V7's sample-peak
 * limiter (FFmpeg alimiter=limit=0.977:attack=5:release=100:level=0, player/audio_fx.cpp) on the same input.
 *   tplimit [ceiling=0.977] [lookahead_ms=5] [release_ms=100] < f32le stereo 48 kHz > f32le stereo 48 kHz
 * Detection: each sample and the 3 points between it and the next (4x oversampling, a 4-phase polyphase windowed-sinc
 * interpolator, 12 taps a phase: 36 multiply-adds a sample a channel), the largest of both channels. Gain: the needed
 * gain held as a minimum over the look-ahead, then averaged over the look-ahead (so it has reached the needed value when
 * the peak arrives), released exponentially. The audio is delayed by the look-ahead. Prints the CPU time per second of
 * audio on stderr (this PC's; the PS4's Jaguar core is roughly 3-4x slower per clock-for-clock work: an estimate). */
#define _GNU_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { TAPS = 12, PHASES = 4, CH = 2 };
static float fir[PHASES][TAPS];

static void make_fir(void) {
    for (int p = 1; p < PHASES; p++) {
        double sum = 0;
        for (int k = 0; k < TAPS; k++) {
            const double t = (k - TAPS / 2 + 1) - (double) p / PHASES;   /* distance in input samples */
            const double x = M_PI * t;
            const double sinc = fabs(t) < 1e-9 ? 1.0 : sin(x) / x;
            const double w = 0.5 + 0.5 * cos(M_PI * t / (TAPS / 2.0));   /* Hann over the span */
            fir[p][k] = (float) (sinc * w);
            sum += fir[p][k];
        }
        for (int k = 0; k < TAPS; k++) fir[p][k] /= (float) sum;
    }
}

int main(int argc, char **argv) {
    const float ceiling = argc > 1 ? (float) atof(argv[1]) : 0.977f;
    const int L = (int) lround((argc > 2 ? atof(argv[2]) : 5.0) * 48.0);
    const double rel = exp(-1.0 / ((argc > 3 ? atof(argv[3]) : 100.0) * 48.0));
    make_fir();
    /* rings: input history for the interpolator (TAPS), the delayed audio (L), the needed gains (L, for the min and the
     * average) */
    const int N = 4096;
    float *ring = calloc((size_t) 2 * TAPS * CH, sizeof(float)), *delay = calloc((size_t) (L + 1) * CH, sizeof(float));
    float *held = calloc((size_t) L + 1, sizeof(float));
    /* the minimum over the look-ahead: a monotonic queue of (position, gain), O(1) a sample on average */
    long long *qpos = calloc((size_t) L + 2, sizeof(long long));
    float *qval = calloc((size_t) L + 2, sizeof(float));
    int qh = 0, qn = 0, hp = 0;   /* hp: the ring slot the next input goes to (it and hp + TAPS) */
    float in[N * CH], out[N * CH];
    for (int i = 0; i <= L; i++) held[i] = 1.0f;
    double avg = L + 1, release = 1.0;
    long long pos = 0, frames = 0;
    clock_t cpu = 0;
    size_t got;
    while ((got = fread(in, sizeof(float) * CH, N, stdin)) > 0) {
        clock_t t0 = clock();
        for (size_t f = 0; f < got; f++, pos++) {
            float peak = 0;
            for (int c = 0; c < CH; c++) {
                float *r = ring + c * 2 * TAPS;
                r[hp] = r[hp + TAPS] = in[f * CH + c];
                const float *h = r + hp + 1;   /* the last TAPS inputs, oldest first */
                float m = fabsf(h[TAPS / 2 - 1]);   /* the sample itself (TAPS/2 - 1 samples behind) */
                for (int p = 1; p < PHASES; p++) {
                    float acc = 0;
                    for (int k = 0; k < TAPS; k++) acc += fir[p][k] * h[k];
                    m = fmaxf(m, fabsf(acc));
                }
                peak = fmaxf(peak, m);
            }
            hp = (hp + 1) % TAPS;
            const float g = peak > ceiling ? ceiling / peak : 1.0f;
            const int slot = (int) (pos % (L + 1));
            while (qn > 0 && qval[(qh + qn - 1) % (L + 2)] >= g) qn--;
            qpos[(qh + qn) % (L + 2)] = pos;
            qval[(qh + qn) % (L + 2)] = g;
            qn++;
            while (qpos[qh] <= pos - (L + 1)) { qh = (qh + 1) % (L + 2); qn--; }
            const float mn = qval[qh];
            /* release: the held value rises back slowly, falls at once */
            release = mn < release ? mn : mn + (release - mn) * rel;
            avg += release - held[slot];
            held[slot] = (float) release;
            const float gain = (float) (avg / (L + 1));
            /* the audio that matches: the interpolator's centre is TAPS/2 - 1 behind; the look-ahead L more */
            for (int c = 0; c < CH; c++) {
                const float centre = ring[c * 2 * TAPS + hp + TAPS / 2 - 1 + 0];
                const float old = delay[slot * CH + c];
                delay[slot * CH + c] = centre;
                out[f * CH + c] = old * gain;
            }
        }
        cpu += clock() - t0;
        fwrite(out, sizeof(float) * CH, got, stdout);
        frames += (long long) got;
    }
    const double audio_s = frames / 48000.0, cpu_s = (double) cpu / CLOCKS_PER_SEC;
    fprintf(stderr, "tplimit: %.1f s of audio, %.3f s CPU (%.3f%% of one core of this PC), latency %.2f ms\n", audio_s,
            cpu_s, 100.0 * cpu_s / audio_s, (L + TAPS / 2 - 1) / 48.0);
    return 0;
}

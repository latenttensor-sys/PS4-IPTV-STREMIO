// SPDX-License-Identifier: GPL-3.0-only
// NEXT3 §7 (PC only): src/player/tp_limiter.h as tests/next2-audio/tplimit.c's command line, for limiter_study.sh
// (TP_SRC=tests/next3-audio/tplimit_cli.cpp):
//   tplimit_cli [ceiling=0.891251] [lookahead_ms=5] [release_ms=100] < f32le stereo 48 kHz > f32le stereo 48 kHz
// Like tplimit.c the output is delayed by the limiter's latency and has the input's length (wav_audit measures the lag);
// stderr: the same summary line, plus what the class did.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../../src/player/tp_limiter.h"

int main(int argc, char **argv) {
    tplimit::Settings s;
    if (argc > 1) s.ceiling = std::atof(argv[1]);
    if (argc > 2) s.lookaheadMs = std::atof(argv[2]);
    if (argc > 3) s.releaseMs = std::atof(argv[3]);
    tplimit::Limiter l(s);
    const size_t N = 4096;
    std::vector<float> in(N * 2), out(N * 2);
    double cpu = 0;
    long long frames = 0;
    size_t got;
    while ((got = std::fread(in.data(), sizeof(float) * 2, N, stdin)) > 0) {
        const auto t0 = std::chrono::steady_clock::now();
        l.process(in.data(), out.data(), got);
        cpu += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::fwrite(out.data(), sizeof(float) * 2, got, stdout);
        frames += (long long) got;
    }
    const double audio = frames / 48000.0;
    std::fprintf(stderr, "tplimit: %.1f s of audio, %.3f s CPU (%.3f%% of one core of this PC), latency %.2f ms; "
                         "deepest %.2f dB, %.1f %% of frames reduced (NEXT3 class, %d taps a phase, ceiling %.2f dBTP)\n",
                 audio, cpu, 100 * cpu / audio, l.latencyMs(), l.deepestDb(), 100 * l.reducedShare(), tplimit::TAPS,
                 tplimit::dB(s.ceiling));
    return 0;
}

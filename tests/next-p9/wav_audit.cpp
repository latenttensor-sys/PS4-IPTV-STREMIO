// next cycle P9 (§17): measurements on the 32-bit float WAVs the console's mpv writes with V7's audio chains
// (tests/v7-ng21/test_audio_mpv.cpp). Objective numbers only; the listening itself is the console's.
//   wav_audit gr <pre.wav> <post.wav>     the limiter's work: post against the chain without the limiter (same
//                                         timing apart from the limiter's look-ahead, found here): the latency in
//                                         samples, how often and how deep it reduces, how often the reduction jumps
//   wav_audit lag <ref.wav> <x.wav>       x's delay against ref (cross-correlation of the envelopes), in ms
//   wav_audit tones <wav> <from s> <to s> <f1,f2,...>   each tone's level per output channel (Goertzel), dBFS
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {
    struct Wav {
        int channels = 0, rate = 0;
        std::vector<float> s;   // interleaved
        size_t frames() const { return channels ? s.size() / channels : 0; }
    };

    bool load(const char *path, Wav &w) {
        FILE *f = fopen(path, "rb");
        if (!f) return false;
        std::vector<unsigned char> all;
        unsigned char buf[1 << 16];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) all.insert(all.end(), buf, buf + n);
        fclose(f);
        if (all.size() < 44 || memcmp(all.data(), "RIFF", 4) != 0) return false;
        size_t at = 12;
        int format = 0, bits = 0;
        while (at + 8 <= all.size()) {
            uint32_t size;
            memcpy(&size, &all[at + 4], 4);
            if (memcmp(&all[at], "fmt ", 4) == 0) {
                uint16_t v;
                uint32_t r;
                memcpy(&v, &all[at + 8], 2); format = v;
                memcpy(&v, &all[at + 10], 2); w.channels = v;
                memcpy(&r, &all[at + 12], 4); w.rate = (int) r;
                memcpy(&v, &all[at + 22], 2); bits = v;
                if (format == 0xFFFE) { memcpy(&v, &all[at + 32], 2); format = v; }
            } else if (memcmp(&all[at], "data", 4) == 0) {
                size_t data = at + 8, len = all.size() - data;
                if (size != 0 && size != 0xFFFFFFFFu && size < len) len = size;
                if (format != 3 || bits != 32) return false;
                w.s.resize(len / 4);
                memcpy(w.s.data(), &all[data], w.s.size() * 4);
                return w.channels > 0;
            }
            at += 8 + size + (size & 1);
        }
        return false;
    }

    double db(double v) { return v > 1e-12 ? 20 * std::log10(v) : -240; }

    // mono envelope in blocks of `block` frames (RMS over the channels)
    std::vector<double> envelope(const Wav &w, size_t block) {
        std::vector<double> e(w.frames() / block);
        for (size_t b = 0; b < e.size(); b++) {
            double sum = 0;
            for (size_t i = b * block * w.channels; i < (b + 1) * block * w.channels; i++) sum += (double) w.s[i] * w.s[i];
            e[b] = std::sqrt(sum / (block * w.channels));
        }
        return e;
    }

    // the delay of y against x in frames (0 .. maxLag), by sample cross-correlation of the channel sums
    long bestLag(const Wav &x, const Wav &y, long maxLag) {
        const size_t n = std::min(x.frames(), y.frames());
        const size_t len = std::min<size_t>(n > (size_t) maxLag ? n - maxLag : 0, (size_t) x.rate * 6);
        const size_t from = std::min<size_t>(n / 4, n > len + maxLag ? n - len - maxLag : 0);
        auto mono = [](const Wav &w, size_t i) {
            double v = 0;
            for (int c = 0; c < w.channels; c++) v += w.s[i * w.channels + c];
            return v;
        };
        long best = 0;
        double bestC = -1e300;
        for (long lag = -maxLag; lag <= maxLag; lag++) {
            double c = 0;
            for (size_t i = from + maxLag; i < from + maxLag + len; i++) c += mono(x, i) * mono(y, (size_t) ((long) i + lag));
            if (c > bestC) { bestC = c; best = lag; }
        }
        return best;
    }

    double goertzel(const Wav &w, int ch, size_t a, size_t b, double f) {
        const double k = 2 * std::cos(2 * M_PI * f / w.rate);
        double s1 = 0, s2 = 0;
        for (size_t i = a; i < b; i++) {
            const double s0 = w.s[i * w.channels + ch] + k * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = s1 * s1 + s2 * s2 - k * s1 * s2;
        return 2 * std::sqrt(std::max(0.0, power)) / (double) (b - a);   // a sine's amplitude
    }
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: see the source\n"); return 2; }
    const std::string cmd = argv[1];
    if (cmd == "gr" && argc == 4) {
        Wav pre, post;
        if (!load(argv[2], pre) || !load(argv[3], post) || pre.channels != post.channels) { fprintf(stderr, "unreadable\n"); return 1; }
        const long lag = bestLag(pre, post, pre.rate / 50);   // up to 20 ms
        const size_t block = (size_t) pre.rate / 20;          // 50 ms
        Wav shifted = post;
        if (lag > 0) shifted.s.erase(shifted.s.begin(), shifted.s.begin() + lag * post.channels);
        const std::vector<double> a = envelope(pre, block), b = envelope(shifted, block);
        const size_t n = std::min(a.size(), b.size());
        long counted = 0, over05 = 0, over1 = 0, over3 = 0, jumps = 0;
        double worst = 0, prev = 0;
        for (size_t i = 0; i < n; i++) {
            if (a[i] < 0.001) { prev = 0; continue; }   // below -60 dBFS: nothing to limit
            const double gr = db(b[i] / a[i]);
            counted++;
            over05 += gr < -0.5;
            over1 += gr < -1;
            over3 += gr < -3;
            worst = std::min(worst, gr);
            if (i > 0 && std::fabs(gr - prev) > 3) jumps++;   // a 3 dB swing within 50 ms: heard as pumping
            prev = gr;
        }
        printf("lag_ms=%.2f blocks=%ld reduced_0.5db=%.1f%% reduced_1db=%.1f%% reduced_3db=%.1f%% worst_db=%.2f jumps_3db=%ld\n",
               1000.0 * lag / pre.rate, counted, 100.0 * over05 / std::max(1L, counted), 100.0 * over1 / std::max(1L, counted),
               100.0 * over3 / std::max(1L, counted), worst, jumps);
        return 0;
    }
    if (cmd == "lag" && argc == 4) {
        Wav x, y;
        if (!load(argv[2], x) || !load(argv[3], y)) { fprintf(stderr, "unreadable\n"); return 1; }
        printf("lag_ms=%.2f\n", 1000.0 * bestLag(x, y, x.rate / 10) / x.rate);   // up to 100 ms
        return 0;
    }
    if (cmd == "tones" && argc == 6) {
        Wav w;
        if (!load(argv[2], w)) { fprintf(stderr, "unreadable\n"); return 1; }
        const size_t a = (size_t) (atof(argv[3]) * w.rate), b = std::min(w.frames(), (size_t) (atof(argv[4]) * w.rate));
        std::string list = argv[5];
        for (size_t at = 0; at <= list.size();) {
            size_t comma = list.find(',', at);
            if (comma == std::string::npos) comma = list.size();
            const double f = atof(list.substr(at, comma - at).c_str());
            printf("%g", f);
            for (int c = 0; c < w.channels; c++) printf(" ch%d=%.2f", c, db(goertzel(w, c, a, b, f)));
            printf("\n");
            at = comma + 1;
        }
        return 0;
    }
    fprintf(stderr, "unknown command\n");
    return 2;
}

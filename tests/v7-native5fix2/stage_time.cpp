// NATIVE5-FIX2: where the Selection engine's processor time goes (Selection::stageSeconds), on consecutive real 1080p
// pairs with keys as a session gives them (each picture's source built once, then found by the next pair).
//   stage_time <clip.yuv (I420)> <width> <height> <pairs> [threads]
// threads > 1: the bands (SplitWork) on that many threads, as the session's helpers. PC timings only: the console's
// cores are slower; the shares are what this tells.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
#include "player/enhance/motion.h"
#include "player/enhance/presets.h"

using namespace enhance;

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "usage: stage_time <clip.yuv> <width> <height> <pairs> [threads]\n"); return 2; }
    const int w = atoi(argv[2]), h = atoi(argv[3]), pairs = atoi(argv[4]), threads = argc > 5 ? atoi(argv[5]) : 1;
    FILE *f = fopen(argv[1], "rb");
    if (f == nullptr) return 1;
    const size_t one = (size_t) w * h * 3 / 2;
    std::vector<Buffer> pics(pairs + 1);
    std::vector<Pyramid> small(pairs + 1);
    std::vector<uint8_t> raw(one);
    for (int k = 0; k <= pairs; k++) {
        if (fread(raw.data(), 1, one, f) != one) { fprintf(stderr, "short clip\n"); return 1; }
        pics[k].resize(w, h);
        const Image &im = pics[k].image();
        const uint8_t *src = raw.data();
        for (int i = 0; i < 3; i++) {
            const int pw = i ? w / 2 : w, ph = i ? h / 2 : h;
            for (int y = 0; y < ph; y++, src += pw) std::copy(src, src + pw, im.p[i].row(y));
        }
        const_cast<Image &>(im).key = newImageKey();
        small[k].resize(w, h);
        small[k].build(im.p[0]);
    }
    fclose(f);
    PairMotion m;
    m.resize(w, h);
    if (threads > 1) {
        m.setSplit([threads](int n, const std::function<void(int)> &fn) {
            std::vector<std::thread> t;
            for (int i = 1; i < n; i++) t.emplace_back(fn, i);
            fn(0);
            for (auto &x: t) x.join();
        });
    }
    Effort e = effortOf(Quality::High);
    e.select = true;
    double sum[Selection::STAGES] = {}, total = 0;
    int n = 0, shared = 0;
    for (int k = 0; k < pairs; k++) {
        const auto t0 = std::chrono::steady_clock::now();
        const bool scene = m.analyse(pics[k].image(), small[k], pics[k + 1].image(), small[k + 1], e);
        const double all = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (!scene || !m.selected()) continue;
        for (int i = 0; i < Selection::STAGES; i++) sum[i] += m.selector().stageSeconds()[i];
        shared += m.selector().sharedSources();
        total += all;
        n++;
    }
    if (n == 0) { printf("no pair ran Selection\n"); return 1; }
    const char *names[Selection::STAGES] = {"sources", "start", "fields", "consistency", "graphics"};
    double sel = 0;
    for (double s: sum) sel += s;
    printf("%d pairs (%d of %d sources found built), threads %d: analyse %.1f ms a pair, Selection %.1f ms:", n, shared,
           2 * n, threads, 1000 * total / n, 1000 * sel / n);
    for (int i = 0; i < Selection::STAGES; i++) printf(" %s %.1f (%.0f %%)", names[i], 1000 * sum[i] / n, 100 * sum[i] / sel);
    printf("\n");
    return 0;
}

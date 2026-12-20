// SPDX-License-Identifier: GPL-3.0-only
// The PC test of media.cpp's direct-memory frame pool (the console's FFmpeg build, its HEVC decoder with frame
// threads, writing into pool slots through get_buffer2): every picture decoded into the pool equals the picture
// decoded into FFmpeg's own buffers, the pool returns every slot, and the decode bench runs. Built with ASan/UBSan
// against a host FFmpeg 5.0 (the same version as the console's), on the native lab's 4K clips:
//   V7_NATIVE_MEDIA=<folder with the cut clips> V7_NATIVE_BENCH_SECONDS=4 ./test_media_host
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>

#include "stages.h"

namespace platform {
    bool map(bool, size_t bytes, Memory &m, std::string &) {
        bytes = (bytes + (2u << 20) - 1) & ~(size_t) ((2u << 20) - 1);
        m.data = static_cast<uint8_t *>(aligned_alloc(2u << 20, bytes));
        m.bytes = bytes;
        if (m.data) memset(m.data, 0, bytes);   // the console's direct memory is backed when mapped: no page faults
        return m.data != nullptr;
    }
    bool unmap(Memory &m) { free(m.data); m = Memory(); return true; }
    void fence() {}
    int submitDone() { return 0; }
    int labLoadedModule(const char *) { return -1; }
    void *labFind(int, const char *) { return nullptr; }
}

namespace lab {
    double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    bool log(const char *format, ...) {
        va_list a;
        va_start(a, format);
        vprintf(format, a);
        va_end(a);
        printf("\n");
        return true;
    }
    Lab &theLab() { static Lab l; return l; }
    void *Lab::take(size_t bytes) { (void) bytes; return nullptr; }
    void Lab::status(const std::string &, const std::string &, const std::string &) {}
    bool composeGpu(gpu::Gpu &, const ComposeJob &, bool, std::string &e) { e = "no GPU on the PC"; return false; }
    int Input::ask(double) { return -1; }
    bool Display::registerGroup(Group &, uint32_t, uint32_t, int, std::string &e) { e = "no display"; return false; }
    int Display::nextBuffer(const Group &g) const { return g.first; }
    bool Display::submit(int) { return false; }
}

#include "media.cpp"

int main() {
    using namespace lab;
    int failures = 0;
    std::string error;
    if (!ensurePool(error)) { printf("FAIL pool: %s\n", error.c_str()); return 1; }
    for (const Clip &c: clips) {
        Decoder own, pooled;
        if (!own.open(clipPath(c).c_str(), 4, false) || !pooled.open(clipPath(c).c_str(), 4, true)) {
            printf("FAIL %s: %s%s\n", c.name, own.error.c_str(), pooled.error.c_str());
            failures++;
            continue;
        }
        int frames = 0, differ = 0;
        poolFrames = 0, defaultFrames = 0;
        while (frames < 40) {
            const bool a = own.next(), b = pooled.next();
            if (a != b) { printf("FAIL %s: one decoder ended early\n", c.name); differ++; break; }
            if (!a) break;
            const AVFrame *x = own.frame, *y = pooled.frame;
            if (!pool->owns(y->data[0])) { printf("FAIL %s frame %d: not in the pool\n", c.name, frames); differ++; }
            const int bytes = x->format == AV_PIX_FMT_YUV420P10LE ? 2 : 1;
            for (int p = 0; p < 3; p++) {
                const int w = (p ? (x->width + 1) / 2 : x->width) * bytes, h = p ? (x->height + 1) / 2 : x->height;
                for (int r = 0; r < h; r++) {
                    if (memcmp(x->data[p] + (size_t) r * x->linesize[p], y->data[p] + (size_t) r * y->linesize[p], w)) {
                        if (differ++ < 3) printf("FAIL %s frame %d plane %d row %d differs\n", c.name, frames, p, r);
                        break;
                    }
                }
                if ((uintptr_t) y->data[p] % 256 || y->linesize[p] % 256) { differ++; printf("FAIL alignment\n"); }
            }
            av_frame_unref(own.frame);
            av_frame_unref(pooled.frame);
            frames++;
        }
        printf("%s %s: %d pictures equal, pool frames %d, fallback %d, peak %d\n", differ ? "FAIL" : "PASS", c.name,
               frames, poolFrames.load(), defaultFrames.load(), pool->peak);
        failures += differ ? 1 : 0;
    }
    // every slot back after the decoders are gone
    int index = -1, taken = 0;
    std::vector<int> got;
    while (pool->take(index)) { got.push_back(index); taken++; }
    for (int i: got) pool->give(i);
    printf("%s pool: %d of %d slots free after decoding\n", taken == pool->count ? "PASS" : "FAIL", taken, pool->count);
    failures += taken == pool->count ? 0 : 1;
    const std::string bench = mediaDecodeBench(4);
    printf("bench: %s\n", bench.c_str());
    failures += bench.rfind("PASS", 0) == 0 ? 0 : 1;
    printf("%s, %d failures\n", failures ? "FAIL" : "PASS", failures);
    pool->close();
    return failures ? 1 : 0;
}

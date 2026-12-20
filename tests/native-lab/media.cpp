// SPDX-License-Identifier: GPL-3.0-only
// The native lab's 4K steps (VNAT00002 / VNAT00003): FFmpeg's software HEVC decoder writes its pictures straight into
// direct memory the GPU reads (a frame pool from the large gd budget: no copy between decoder and screen), compose.cl
// converts, scales and tone maps them into the console's display buffers, flips follow the vertical blank.
//
//   cores      which processors this process may use (the 7th core: VNAT00003's package attribute)
//   decode-N   every bundled clip decoded as fast as possible with N frame threads: once into FFmpeg's own buffers
//              (as V7 Player today), once into the direct-memory pool; frames per second against the clip's rate
//   play-hdr   the HDR10 clips shown at their own speed with BT.2020 PQ output (HDR passthrough), the refresh rate
//              asked to follow the clip; late / dropped / repeated pictures counted against the vertical blank
//   play-sdr   the same tone mapped to SDR (what a non-HDR TV gets)
// No sound is played: A/V synchronisation is not part of these numbers (the player keeps mpv's audio clock).
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/mastering_display_metadata.h>
#include <libavutil/pixdesc.h>
}

#ifdef __PS4__
#include <orbis/libkernel.h>
#else
#include <unistd.h>
static void sceKernelUsleep(unsigned us) { usleep(us); }
#endif

#include "stages.h"

namespace platform {
    int labLoadedModule(const char *name);
    void *labFind(int module, const char *name);
}

namespace lab {

    namespace {
        std::string fmt(const char *format, ...) __attribute__((format(printf, 1, 2)));

        std::string fmt(const char *format, ...) {   // any length
            va_list a, b;
            va_start(a, format);
            va_copy(b, a);
            const int n = vsnprintf(nullptr, 0, format, a);
            va_end(a);
            std::string t((size_t) std::max(n, 0) + 1, 0);
            vsnprintf(&t[0], t.size(), format, b);
            va_end(b);
            t.pop_back();
            return t;
        }

        struct Clip {
            const char *file, *name;
            bool hdr;   // PQ (HDR10)
        };

        const Clip clips[] = {
                {"hdr10-3840x1600-23976.mkv", "HDR10 3840x1600 23.976 fps 20 Mbit/s", true},
                {"sdr10-3840x2160-24.mkv", "SDR 10-bit 3840x2160 24 fps", false},
                {"dci-hdr10-4096x2160-24.mkv", "DCI HDR10 4096x2160 24 fps", true},
                {"hlg-3840x2160-50.mkv", "HLG 3840x2160 50 fps", false},
        };

        double benchSeconds() {
#ifdef __PS4__
            return 90;
#else
            const char *v = getenv("V7_NATIVE_BENCH_SECONDS");
            return v ? atof(v) : 90;
#endif
        }

        std::string clipPath(const Clip &c) {
#ifdef __PS4__
            return std::string("/app0/media/") + c.file;
#else
            const char *root = getenv("V7_NATIVE_MEDIA");   // the PC test (test_media_host.cpp)
            return std::string(root ? root : ".") + "/" + c.file;
#endif
        }

        // ---- the frame pool --------------------------------------------------------------------------------------

        // fixed slots in one direct-memory block (the processor's cached memory, which the GPU reads coherently:
        // the decoder reads its reference pictures back, which the GPU's write-combined memory would make very slow)
        class FramePool {
        public:
            bool open(size_t slotBytes, int slots, std::string &error) {
                slot = (slotBytes + 0xffff) & ~(size_t) 0xffff;
                if (!platform::map(false, slot * (size_t) slots, block, error)) {
                    return false;
                }
                for (int i = slots - 1; i >= 0; i--) free.push_back(i);
                count = slots;
                return true;
            }

            void close() {
                std::unique_lock<std::mutex> lock(mutex);
                if (block.data && (int) free.size() == count) {
                    platform::unmap(block);
                }
            }

            uint8_t *take(int &index) {
                std::unique_lock<std::mutex> lock(mutex);
                if (free.empty()) {
                    misses++;
                    return nullptr;
                }
                index = free.back();
                free.pop_back();
                peak = std::max(peak, count - (int) free.size());
                return block.data + slot * (size_t) index;
            }

            void give(int index) {
                std::unique_lock<std::mutex> lock(mutex);
                free.push_back(index);
            }

            bool owns(const uint8_t *p) const {
                return block.data && p >= block.data && p < block.data + block.bytes;
            }

            size_t slot = 0;
            int count = 0, peak = 0, misses = 0;
            platform::Memory block;

        private:
            std::mutex mutex;
            std::vector<int> free;
        };

        FramePool *pool = nullptr;
        std::atomic<int> poolFrames{0}, defaultFrames{0};

        struct SlotRef {
            FramePool *pool;
            int index;
        };

        void freeSlot(void *opaque, uint8_t *) {
            auto *ref = static_cast<SlotRef *>(opaque);
            ref->pool->give(ref->index);
            delete ref;
        }

        // FFmpeg's buffer rules: dimensions aligned as avcodec_align_dimensions2 says, line sizes aligned (256 bytes
        // here: the GPU reads whole dwords and the decoder's SIMD wants 32), padding behind each plane
        int poolBuffer(AVCodecContext *c, AVFrame *f, int flags) {
            const AVPixFmtDescriptor *d = av_pix_fmt_desc_get((AVPixelFormat) f->format);
            if (pool == nullptr || d == nullptr || (d->flags & AV_PIX_FMT_FLAG_HWACCEL) || d->nb_components != 3
                || (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUV420P10LE)) {
                defaultFrames++;
                return avcodec_default_get_buffer2(c, f, flags);
            }
            int w = f->width, h = f->height, align[AV_NUM_DATA_POINTERS];
            avcodec_align_dimensions2(c, &w, &h, align);
            const int bytes = f->format == AV_PIX_FMT_YUV420P ? 1 : 2;
            const size_t lumaPitch = ((size_t) w * bytes + 255) & ~(size_t) 255;
            const size_t chromaPitch = ((size_t) ((w + 1) / 2) * bytes + 255) & ~(size_t) 255;
            const size_t lumaBytes = lumaPitch * (size_t) (h + 2), chromaBytes = chromaPitch * (size_t) ((h + 1) / 2 + 2);
            const size_t need = lumaBytes + 2 * chromaBytes + 3 * 256;
            int index = -1;
            uint8_t *p = need <= pool->slot ? pool->take(index) : nullptr;
            if (p == nullptr) {
                defaultFrames++;
                return avcodec_default_get_buffer2(c, f, flags);
            }
            auto *ref = new SlotRef{pool, index};
            f->buf[0] = av_buffer_create(p, (int) std::min(need, (size_t) INT32_MAX), freeSlot, ref, 0);
            if (f->buf[0] == nullptr) {
                pool->give(index);
                delete ref;
                return AVERROR(ENOMEM);
            }
            f->data[0] = p;
            f->data[1] = p + ((lumaBytes + 255) & ~(size_t) 255);
            f->data[2] = f->data[1] + ((chromaBytes + 255) & ~(size_t) 255);
            f->linesize[0] = (int) lumaPitch;
            f->linesize[1] = f->linesize[2] = (int) chromaPitch;
            f->extended_data = f->data;
            poolFrames++;
            return 0;
        }

        size_t slotBytesFor(int w, int h) {
            // 10-bit 4:2:0 of the largest clip (4096x2160) with alignment and padding
            const size_t lumaPitch = ((size_t) (w + 64) * 2 + 255) & ~(size_t) 255;
            return lumaPitch * (size_t) (h + 72) * 2;
        }

        // ---- decoding ---------------------------------------------------------------------------------------------

        struct Decoder {
            AVFormatContext *format = nullptr;
            AVCodecContext *codec = nullptr;
            AVPacket *packet = nullptr;
            AVFrame *frame = nullptr;
            int stream = -1;
            double rate = 0;
            bool eof = false;
            std::string error;

            bool open(const char *file, int threads, bool usePool) {
                if (avformat_open_input(&format, file, nullptr, nullptr) < 0) {
                    error = "cannot open the clip";
                    return false;
                }
                if (avformat_find_stream_info(format, nullptr) < 0) {
                    error = "no stream information";
                    return false;
                }
                stream = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
                if (stream < 0) {
                    error = "no video";
                    return false;
                }
                const AVStream *s = format->streams[stream];
                const AVCodec *dec = avcodec_find_decoder(s->codecpar->codec_id);
                codec = dec ? avcodec_alloc_context3(dec) : nullptr;
                if (!codec || avcodec_parameters_to_context(codec, s->codecpar) < 0) {
                    error = "no decoder";
                    return false;
                }
                codec->thread_count = threads;
                codec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
                if (usePool) {
                    codec->get_buffer2 = poolBuffer;
#if FF_API_THREAD_SAFE_CALLBACKS
                    // FFmpeg 5.0: without it every frame thread hands its buffer request to the thread that sends
                    // the packets and waits (serialised); poolBuffer is safe to call from any thread (a mutex)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
                    codec->thread_safe_callbacks = 1;
#pragma GCC diagnostic pop
#endif
                }
                if (avcodec_open2(codec, dec, nullptr) < 0) {
                    error = "the decoder did not open";
                    return false;
                }
                rate = s->avg_frame_rate.num > 0 ? av_q2d(s->avg_frame_rate) : av_q2d(s->r_frame_rate);
                packet = av_packet_alloc();
                frame = av_frame_alloc();
                return packet && frame;
            }

            // the next picture into `frame` (false at the end or on an error)
            bool next() {
                for (;;) {
                    const int r = avcodec_receive_frame(codec, frame);
                    if (r == 0) {
                        return true;
                    }
                    if (r != AVERROR(EAGAIN)) {
                        return false;
                    }
                    if (eof) {
                        return false;
                    }
                    const int rr = av_read_frame(format, packet);
                    if (rr < 0) {
                        eof = true;
                        avcodec_send_packet(codec, nullptr);
                        continue;
                    }
                    if (packet->stream_index == stream) {
                        avcodec_send_packet(codec, packet);
                    }
                    av_packet_unref(packet);
                }
            }

            double seconds(const AVFrame *f) const {
                const int64_t t = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
                return t == AV_NOPTS_VALUE ? 0 : (double) t * av_q2d(format->streams[stream]->time_base);
            }

            ~Decoder() {
                av_frame_free(&frame);
                av_packet_free(&packet);
                avcodec_free_context(&codec);
                avformat_close_input(&format);
            }
        };

        bool ensurePool(std::string &error) {
            if (pool != nullptr) {
                return true;
            }
            auto *p = new FramePool();
            // 40 slots of a 4096x2160 10-bit picture: about 1.4 GiB of the 4608 MiB (V7's gde profile has 768 MiB
            // in all). Enough for 7 frame threads, HEVC's reference pictures and a presentation queue of 8.
            if (!p->open(slotBytesFor(4096, 2160), 40, error)) {
                delete p;
                return false;
            }
            pool = p;
            return true;
        }
    }

    std::string mediaCores() {
        const int kernel = platform::labLoadedModule("libkernel");
        auto self = (void *(*)()) platform::labFind(kernel, "scePthreadSelf");
        auto getAffinity = (int (*)(void *, uint64_t *)) platform::labFind(kernel, "scePthreadGetaffinity");
        auto setAffinity = (int (*)(void *, uint64_t)) platform::labFind(kernel, "scePthreadSetaffinity");
        auto cpuMode = (int (*)()) platform::labFind(kernel, "sceKernelGetCpumode");
        uint64_t before = 0;
        if (self && getAffinity) getAffinity(self(), &before);
        std::string out = fmt("main thread processors 0x%llx, sceKernelGetCpumode %d; ", (unsigned long long) before,
                              cpuMode ? cpuMode() : -1);
        // a worker that asks for each processor in turn (0-6); restores its mask afterwards
        if (self && getAffinity && setAffinity) {
            std::string usable;
            std::thread t([&] {
                uint64_t mine = 0;
                getAffinity(self(), &mine);
                for (int cpu = 0; cpu < 7; cpu++) {
                    const int rc = setAffinity(self(), 1ull << cpu);
                    uint64_t now = 0;
                    getAffinity(self(), &now);
                    usable += fmt("cpu%d %s ", cpu, rc == 0 && now == (1ull << cpu) ? "yes" : "no");
                }
                setAffinity(self(), mine);
            });
            t.join();
            out += "a thread pinned to: " + usable;
        }
        return "PASS " + out;
    }

    std::string mediaDecodeBench(int threads) {
        std::string error, out;
        if (!ensurePool(error)) {
            return "FAIL frame pool: " + error;
        }
        Lab &l = theLab();
        int ok = 0;
        for (const Clip &c: clips) {
            for (bool usePool: {false, true}) {
                l.status(fmt("Decoding %s with %d threads into %s", c.name, threads,
                             usePool ? "the direct-memory pool" : "FFmpeg's own buffers"),
                         "No picture during this measurement.");
                Decoder d;
                poolFrames = 0, defaultFrames = 0;
                if (!d.open(clipPath(c).c_str(), threads, usePool)) {
                    out += fmt("%s: %s; ", c.name, d.error.c_str());
                    continue;
                }
                const double t0 = now();
                int frames = 0;
                double first = 0;
                while (d.next()) {
                    if (frames == 0) first = now() - t0;
                    frames++;
                    av_frame_unref(d.frame);
                    if (now() - t0 > benchSeconds()) break;
                }
                const double wall = now() - t0, fps = frames / std::max(wall, 1e-6);
                const double speed = d.rate > 0 ? fps / d.rate : 0;
                out += fmt("%s, %s: %d frames in %.2f s = %.2f fps = %.2fx real time (first picture %.2f s)%s; ", c.name,
                           usePool ? "pool" : "own buffers", frames, wall, fps, speed, first,
                           usePool ? fmt(" pool frames %d, fallback %d, pool peak %d of %d", poolFrames.load(),
                                         defaultFrames.load(), pool->peak, pool->count).c_str() : "");
                lab::log("decode %s threads=%d %s: %.2f fps %.2fx", c.name, threads, usePool ? "pool" : "own", fps,
                         speed);
                ok += frames > 0 ? 1 : 0;
            }
        }
        return (ok ? "PASS " : "FAIL ") + out;
    }

    // ---- playback --------------------------------------------------------------------------------------------------

    namespace {
        struct Picture {
            AVFrame *frame;
            double at;   // seconds
        };

        // decodes ahead on its own thread into a queue of at most `depth` pictures
        class Feeder {
        public:
            Decoder decoder;
            std::deque<Picture> queue;
            std::mutex mutex;
            std::condition_variable changed;
            bool done = false, stop = false;
            int depth = 8, decoded = 0;
            std::thread thread;

            void start() {
                thread = std::thread([this] {
                    while (decoder.next()) {
                        AVFrame *f = av_frame_clone(decoder.frame);
                        av_frame_unref(decoder.frame);
                        Picture p{f, decoder.seconds(f)};
                        std::unique_lock<std::mutex> lock(mutex);
                        changed.wait(lock, [&] { return stop || (int) queue.size() < depth; });
                        if (stop) {
                            av_frame_free(&f);
                            break;
                        }
                        queue.push_back(p);
                        decoded++;
                    }
                    std::unique_lock<std::mutex> lock(mutex);
                    done = true;
                    changed.notify_all();
                });
            }

            void finish() {
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    stop = true;
                    changed.notify_all();
                }
                if (thread.joinable()) thread.join();
                for (Picture &p: queue) av_frame_free(&p.frame);
                queue.clear();
            }
        };

        native::Source sourceOf(const AVFrame *f) {
            native::Source s;
            s.fullRange = f->color_range == AVCOL_RANGE_JPEG;
            s.matrix = f->colorspace == AVCOL_SPC_BT2020_NCL || f->colorspace == AVCOL_SPC_BT2020_CL
                       ? native::Matrix::Bt2020 : f->colorspace == AVCOL_SPC_BT470BG || f->colorspace == AVCOL_SPC_SMPTE170M
                                                  ? native::Matrix::Bt601 : native::Matrix::Bt709;
            s.bt2020 = f->color_primaries == AVCOL_PRI_BT2020;
            s.transfer = f->color_trc == AVCOL_TRC_SMPTE2084 ? native::Transfer::Pq
                         : f->color_trc == AVCOL_TRC_ARIB_STD_B67 ? native::Transfer::Hlg : native::Transfer::Sdr;
            if (const AVFrameSideData *sd = av_frame_get_side_data(f, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL)) {
                const auto *cll = reinterpret_cast<const AVContentLightMetadata *>(sd->data);
                if (cll->MaxCLL > 0) s.peakNits = (double) cll->MaxCLL;
            }
            return s;
        }

        uint64_t refreshFor(double rate) {
            if (std::abs(rate - 24000.0 / 1001) < 0.01 || std::abs(rate - 24) < 0.01) return native::REFRESH_23_98;
            if (std::abs(rate - 25) < 0.01 || std::abs(rate - 50) < 0.01) return native::REFRESH_50;
            return native::REFRESH_59_94;
        }

        std::string playClip(const Clip &c, bool pqWanted) {
            Lab &l = theLab();
            Display &d = l.display;
            std::string error;
            Feeder feeder;
            poolFrames = 0, defaultFrames = 0;
            if (!feeder.decoder.open(clipPath(c).c_str(), 7, true)) {
                return fmt("%s: %s; ", c.name, feeder.decoder.error.c_str());
            }
            // the output: PQ for HDR10 when asked, else SDR; the refresh rate of the clip
            const bool pq = pqWanted && c.hdr;
            // (measured by NATIVE2: the console refuses every request that names a rate, 0x80290016; PQ with ANY is taken)
            const uint64_t refresh = pq ? native::REFRESH_ANY : refreshFor(feeder.decoder.rate);
            const int cfg = d.vo.configure(pq ? native::COLORIMETRY_BT2020_PQ : native::COLORIMETRY_ANY, refresh);
            sceKernelUsleep(2500000);
            const double hz = d.vo.measureRefresh(1.0);
            Group &g = pq ? d.pq : d.sdr;
            if (pq && !d.registerGroup(d.pq, native::VO_A2R10G10B10_BT2020_PQ, native::NO_A2RGB10, 3, error)) {
                feeder.finish();
                d.vo.configure(native::COLORIMETRY_ANY, native::REFRESH_ANY);
                return fmt("%s: PQ buffers: %s; ", c.name, error.c_str());
            }
            feeder.start();
            // tables of the first picture (a clip keeps its colours)
            AVFrame *firstFrame = nullptr;
            {
                std::unique_lock<std::mutex> lock(feeder.mutex);
                feeder.changed.wait_for(lock, std::chrono::seconds(20), [&] { return !feeder.queue.empty() || feeder.done; });
                if (!feeder.queue.empty()) firstFrame = feeder.queue.front().frame;
            }
            if (firstFrame == nullptr) {
                feeder.finish();
                return fmt("%s: no picture decoded; ", c.name);
            }
            native::Display out;
            out.pq = pq;
            out.eightBit = !pq;
            const native::Tables t = native::buildTables(sourceOf(firstFrame), out);
            const size_t mark = l.scratchUsed;
            auto *table = static_cast<uint32_t *>(l.take(t.words.size() * 4));
            auto *copy = static_cast<uint8_t *>(l.take(slotBytesFor(4096, 2160)));   // for a picture outside the pool
            if (!table || !copy) {
                feeder.finish();
                l.scratchUsed = mark;
                return fmt("%s: no scratch memory; ", c.name);
            }
            memcpy(table, t.words.data(), t.words.size() * 4);
            const native::Placement place = native::place(firstFrame->width, firstFrame->height,
                                                          firstFrame->sample_aspect_ratio.num > 0
                                                          ? av_q2d(firstFrame->sample_aspect_ratio) : 1.0,
                                                          d.width, d.height);
            // presentation: at every vertical blank the picture due at the NEXT one is put on screen
            native::VblankStatus v;
            d.vo.vblank(v);
            const uint64_t v0 = v.count;
            const double frameHz = hz > 1 ? hz : native::refreshHz(refresh) > 0 ? native::refreshHz(refresh) : 59.94;
            uint64_t lastV = v0;
            double start = -1, clipStart = 0;
            int shown = 0, dropped = 0, starved = 0, copies = 0, gpuErrors = 0, flipErrors = 0, missedVblank = 0;
            double gpuTotal = 0, gpuWorst = 0;
            AVFrame *current = nullptr;
            const double t0 = now();
            while (now() - t0 < 75) {
                if (d.vo.vblank(v) != 0) break;
                if (v.count == lastV) {
                    sceKernelUsleep(500);
                    continue;
                }
                missedVblank += (int) (v.count - lastV - 1);
                lastV = v.count;
                Picture due{nullptr, 0};
                bool end = false;
                {
                    std::unique_lock<std::mutex> lock(feeder.mutex);
                    if (start < 0 && !feeder.queue.empty()) {
                        start = (double) (v.count + 1 - v0) / frameHz;
                        clipStart = feeder.queue.front().at;
                    }
                    const double next = (double) (v.count + 1 - v0) / frameHz - start + clipStart + 0.25 / frameHz;
                    while (!feeder.queue.empty() && feeder.queue.front().at <= next) {
                        if (due.frame) {
                            av_frame_free(&due.frame);
                            dropped++;
                        }
                        due = feeder.queue.front();
                        feeder.queue.pop_front();
                    }
                    if (due.frame == nullptr && feeder.queue.empty()) {
                        if (feeder.done) end = true;
                        else if (start >= 0) starved++;
                    }
                    feeder.changed.notify_all();
                }
                if (end) break;
                if (due.frame == nullptr) continue;
                ComposeJob j;
                const AVFrame *f = due.frame;
                const bool tenBit = f->format == AV_PIX_FMT_YUV420P10LE;
                const uint8_t *planes[3] = {f->data[0], f->data[1], f->data[2]};
                int pitches[2] = {f->linesize[0], f->linesize[1]};
                if (!pool->owns(f->data[0])) {   // FFmpeg's own buffer: copied once into GPU-visible memory
                    copies++;
                    const int bytes = tenBit ? 2 : 1;
                    const size_t lp = ((size_t) f->width * bytes + 255) & ~(size_t) 255;
                    const size_t cp = ((size_t) ((f->width + 1) / 2) * bytes + 255) & ~(size_t) 255;
                    uint8_t *y = copy, *u = y + lp * f->height, *w = u + cp * ((f->height + 1) / 2);
                    av_image_copy_plane(y, (int) lp, f->data[0], f->linesize[0], f->width * bytes, f->height);
                    av_image_copy_plane(u, (int) cp, f->data[1], f->linesize[1], ((f->width + 1) / 2) * bytes,
                                        (f->height + 1) / 2);
                    av_image_copy_plane(w, (int) cp, f->data[2], f->linesize[2], ((f->width + 1) / 2) * bytes,
                                        (f->height + 1) / 2);
                    planes[0] = y, planes[1] = u, planes[2] = w, pitches[0] = (int) lp, pitches[1] = (int) cp;
                }
                j.luma = planes[0], j.cb = planes[1], j.cr = planes[2], j.table = table;
                j.fmt = native::sourceFormat(false, tenBit ? 10 : 8, false);
                j.lumaPitch = (uint32_t) pitches[0], j.chromaPitch = (uint32_t) pitches[1];
                j.srcW = (uint32_t) f->width, j.srcH = (uint32_t) f->height;
                j.outPitch = (uint32_t) d.pitch, j.outW = (uint32_t) d.width, j.outH = (uint32_t) d.height;
                j.outFormat = g.outFormat, j.placement = place;
                // a buffer that is neither on screen nor waiting to be shown
                native::FlipStatus fs;
                for (int w = 0; w < 100 && d.vo.flipStatus(fs) == 0 && fs.pending > 0; w++) sceKernelUsleep(200);
                const int index = d.nextBuffer(g);
                j.out = g.pixels(index - g.first);
                if (!composeGpu(l.gpu, j, false, error)) {
                    gpuErrors++;
                    av_frame_free(&due.frame);
                    if (l.gpu.stuck()) break;
                    continue;
                }
                const double ms = l.gpu.gpuSeconds() * 1000;
                gpuTotal += ms, gpuWorst = std::max(gpuWorst, ms);
                if (!d.submit(index)) flipErrors++;
                platform::submitDone();
                shown++;
                if (current) av_frame_free(&current);
                current = due.frame;
            }
            const double wall = now() - t0;
            const int decoded = feeder.decoded;
            feeder.finish();
            if (current) av_frame_free(&current);
            l.scratchUsed = mark;
            const int back = d.vo.configure(native::COLORIMETRY_ANY, native::REFRESH_ANY);
            sceKernelUsleep(1500000);
            return fmt("%s -> %s at %s (configure rc 0x%08x, measured %.3f Hz) [%s]: %.1f s, decoded %d, shown %d, "
                       "dropped %d, vblanks without a ready picture %d, missed vblanks %d, copies %d, GPU compose "
                       "%.2f ms average / %.2f worst, GPU errors %d, flip errors %d, pool peak %d of %d, fallback "
                       "buffers %d; back to SDR rc 0x%08x; ",
                       c.name, pq ? "PQ" : "SDR", native::refreshName(refresh), (unsigned) cfg, hz, t.summary.c_str(),
                       wall, decoded, shown, dropped, starved, missedVblank, copies,
                       shown ? gpuTotal / shown : 0, gpuWorst, gpuErrors, flipErrors, pool->peak, pool->count,
                       defaultFrames.load(), (unsigned) back);
        }
    }

    std::string mediaPlay(bool pqWanted) {
        std::string error;
        if (!ensurePool(error)) {
            return "FAIL frame pool: " + error;
        }
        Lab &l = theLab();
        std::string out;
        int played = 0;
        for (const Clip &c: clips) {
            if (pqWanted && !c.hdr) continue;
            l.status(fmt("Next: %s, %s output", c.name, pqWanted && c.hdr ? "HDR (PQ)" : "SDR"),
                     "The TV may go black for a moment when the output changes.");
            sceKernelUsleep(1500000);
            const std::string r = playClip(c, pqWanted);
            out += r;
            lab::log("play: %s", r.c_str());
            played++;
            if (l.gpu.stuck()) break;
        }
        l.status(pqWanted ? "Did the HDR clips play smoothly with correct colours (TV in HDR)?"
                          : "Did the clips play smoothly with natural colours?",
                 "X = yes     O = no (stutter, wrong colours, too dark or too bright)");
        const int answer = l.input.isOpen() ? l.input.ask(40) : -1;
        return fmt("%s %d clips; owner: %s; %s", played ? "PASS" : "FAIL", played,
                   answer == 1 ? "LOOKED RIGHT" : answer == 0 ? "PROBLEM SEEN" : "not answered", out.c_str());
    }
}

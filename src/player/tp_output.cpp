#include "tp_output.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "tp_limiter.h"

namespace tpout {

    Shape shapeOf(uint32_t param, uint32_t length, uint32_t rate) {
        Shape s;
        const uint32_t id = param & 0xffu;
        switch (id) {
            case 0: s.format = Format::S16; s.channels = 1; break;
            case 1: s.format = Format::S16; s.channels = 2; break;
            case 2: case 6: s.format = Format::S16; s.channels = 8; break;
            case 3: s.format = Format::Float; s.channels = 1; break;
            case 4: s.format = Format::Float; s.channels = 2; break;
            case 5: case 7: s.format = Format::Float; s.channels = 8; break;
            default: return Shape();
        }
        s.frames = length;
        s.rate = rate;
        return s;
    }

    namespace {
        const char *formatName(Format f) {
            return f == Format::S16 ? "S16" : f == Format::Float ? "float" : "unknown";
        }
    }

    std::string describe(const Stats &s) {
        char line[512];
        const double sound = s.soundSeconds();
        if (!s.enabled) {
            snprintf(line, sizeof(line), "true-peak output stage: off (the sound goes out as before)%s%s",
                     s.port.empty() ? "" : "; port ", s.port.c_str());
            return line;
        }
        if (!s.active) {
            snprintf(line, sizeof(line), "true-peak output stage: on, not limiting (%s)",
                     s.port.empty() ? "no sound output open yet" : ("port not supported: " + s.port).c_str());
            return line;
        }
        snprintf(line, sizeof(line),
                 "true-peak output stage: on, %s; %.1f s of sound in %llu buffers, %.2f %% of frames turned down, "
                 "deepest %.2f dB; processing %.2f %% of the sound's time (slowest buffer %.3f ms); added latency "
                 "%.2f ms (not compensated)",
                 s.port.c_str(), sound, s.buffers, s.frames ? 100.0 * (double) s.reduced / (double) s.frames : 0.0,
                 s.deepestDb, sound > 0 ? 100.0 * s.share() : 0.0, s.worstMs, s.latencyMs);
        return line;
    }

    Stage::Stage() = default;
    Stage::~Stage() = default;

    void Stage::setEnabled(bool on) {
        wanted.store(on, std::memory_order_relaxed);
        std::lock_guard<std::mutex> l(mutex);
        st.enabled = on;
    }

    void Stage::open(int handle, const Shape &s) {
        port = handle;
        shape = s;
        running = false;   // the next buffer starts a fresh limiter (if on)
        limiter.reset();
        char text[128];
        snprintf(text, sizeof(text), "%s %s %u Hz, %u frames", formatName(s.format),
                 s.channels == 1 ? "mono" : s.channels == 2 ? "stereo" : s.channels == 8 ? "8-channel" : "?", s.rate,
                 s.frames);
        std::lock_guard<std::mutex> l(mutex);
        st.port = s.supported() ? text : std::string(text) + " (unsupported)";
        st.active = false;
        st.rate = s.rate;
        st.buffers = st.frames = st.reduced = 0;
        st.deepestDb = st.busyMs = st.worstMs = 0;
    }

    const void *Stage::process(int handle, const void *data, double (*now)()) {
        const bool on = wanted.load(std::memory_order_relaxed);
        if (data == nullptr || handle != port || !shape.supported()) {
            return data;
        }
        if (!on) {
            if (running) {
                running = false;
                limiter.reset();
                std::lock_guard<std::mutex> l(mutex);
                st.active = false;
            }
            return data;
        }
        const double t0 = now ? now() : 0;
        if (!running) {
            tplimit::Settings set;
            set.channels = shape.channels;
            set.rate = (int) shape.rate;
            limiter.reset(new tplimit::Limiter(set));
            work.assign((size_t) shape.frames * (size_t) shape.channels, 0.0f);
            out.assign(shape.bytes(), 0);
            running = true;
            std::lock_guard<std::mutex> l(mutex);
            st.active = true;
            st.latencyMs = limiter->latencyMs();
            st.buffers = st.frames = st.reduced = 0;
            st.deepestDb = st.busyMs = st.worstMs = 0;
        }
        const size_t n = work.size();
        if (shape.format == Format::S16) {
            const auto *in = static_cast<const int16_t *>(data);
            for (size_t i = 0; i < n; i++) work[i] = (float) in[i] * (1.0f / 32768.0f);
        } else {
            std::memcpy(work.data(), data, n * sizeof(float));
        }
        limiter->process(work.data(), work.data(), shape.frames);
        if (shape.format == Format::S16) {
            auto *o = reinterpret_cast<int16_t *>(out.data());
            for (size_t i = 0; i < n; i++) {
                const float v = std::nearbyint(work[i] * 32768.0f);
                o[i] = (int16_t) std::max(-32768.0f, std::min(32767.0f, v));
            }
        } else {
            std::memcpy(out.data(), work.data(), n * sizeof(float));
        }
        const double t1 = now ? now() : 0;
        std::lock_guard<std::mutex> l(mutex);
        st.buffers++;
        st.frames += shape.frames;
        st.reduced = (unsigned long long) std::llround(limiter->reducedShare() * (double) st.frames);
        st.deepestDb = limiter->deepestDb();
        const double ms = (t1 - t0) * 1000.0;
        st.busyMs += ms;
        st.worstMs = std::max(st.worstMs, ms);
        return out.data();
    }

    Stats Stage::stats() const {
        std::lock_guard<std::mutex> l(mutex);
        return st;
    }

    Stage &global() {
        static Stage stage;
        return stage;
    }
}

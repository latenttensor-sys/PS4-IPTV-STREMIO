// NEXT4 §5 EXPERIMENTAL: the true-peak limiter (player/tp_limiter.h) at the very end of the sound path.
//
// Where: on the buffers SDL's PS4 output hands to sceAudioOutOutput (platform/audio_watch.cpp, --wrap), i.e. after
// everything mpv and SDL do to the sound: V7's filter chain (downmix, dialogue enhancement, night mode, alimiter),
// mpv's scaletempo at a speed other than 1x, its resampling to the output's rate, its software volume and SDL's own
// format conversion. Nothing that comes after it can raise a peak again: the next step is the system's mixer.
//
// What: the samples of one AudioOut port (S16 or float, 1, 2 or 8 channels, the port's rate) to float, limited to
// -1 dBTP (4x oversampled detection, 5 ms look-ahead, channels linked), back to the port's format. Below the ceiling
// the output is the input, 5.27 ms later (latency 253 frames at 48 kHz: the look-ahead and the interpolator); S16
// round-trips exactly (x / 32768 * 32768). The added latency is NOT told to mpv (its clock does not include it): the
// sound plays 5.27 ms later against the picture than without the stage - measured and reported, not compensated
// (below a sixth of a 24 fps picture; V7's audio-delay steps are 25 ms).
// Off (the default): the buffer goes to the system as before, untouched (the old path, unchanged).
// V7's alimiter stays in the chain either way: before this stage the sound may still be converted to S16 by mpv /
// SDL, and a float sample above full scale would clip there before the stage could act.
//
// The cost is measured on the sound thread itself (time per buffer, against the buffer's own duration).

#ifndef PS4IPTV_PLAYER_TP_OUTPUT_H
#define PS4IPTV_PLAYER_TP_OUTPUT_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace tplimit {
    class Limiter;
}

namespace tpout {

    enum class Format { Unknown, S16, Float };

    struct Shape {
        Format format = Format::Unknown;
        int channels = 0;
        unsigned frames = 0;   // a buffer's frames (the port's length)
        unsigned rate = 0;
        size_t bytes() const { return (size_t) frames * (size_t) channels * (format == Format::S16 ? 2 : 4); }
        bool supported() const { return format != Format::Unknown && channels > 0 && frames > 0 && rate > 0; }
    };

    // sceAudioOutOpen's parameter (its low byte: 0 S16 mono, 1 S16 stereo, 2 S16 8ch, 3 float mono, 4 float stereo,
    // 5 float 8ch, 6 S16 8ch standard order, 7 float 8ch standard order), length and rate
    Shape shapeOf(uint32_t param, uint32_t length, uint32_t rate);

    struct Stats {
        bool enabled = false;               // the setting
        bool active = false;                // limiting the open port now
        std::string port;                   // "float stereo 48000 Hz, 256 frames" ("" before a port opened)
        double latencyMs = 0;
        unsigned long long buffers = 0;     // limited since the port opened (or since the stage was turned on)
        unsigned long long frames = 0;
        unsigned long long reduced = 0;     // frames the limiter turned down
        double deepestDb = 0;               // the deepest reduction (<= 0)
        double busyMs = 0;                  // processing time, all buffers
        double worstMs = 0;                 // the slowest buffer
        unsigned rate = 0;                  // the port's
        double soundSeconds() const { return rate > 0 ? (double) frames / rate : 0; }
        double share() const { return soundSeconds() > 0 ? busyMs / 1000.0 / soundSeconds() : -1; }   // of real time
    };

    std::string describe(const Stats &s);   // one line for the log / the diagnostics

    class Stage {
    public:
        Stage();
        ~Stage();
        // any thread; takes effect at the next buffer (on: a fresh limiter, 5 ms of delay begins; off: the delayed
        // 5 ms are dropped and the buffers go out untouched again)
        void setEnabled(bool on);
        bool enabled() const { return wanted.load(std::memory_order_relaxed); }
        // the sound thread: a port opened (its shape; an unsupported one is never touched)
        void open(int handle, const Shape &shape);
        // the sound thread: the buffer for `handle`; returns what to give the system (`data` itself, or the stage's
        // own limited copy, valid until the next call)
        const void *process(int handle, const void *data, double (*now)() = nullptr);
        Stats stats() const;

    private:
        std::atomic<bool> wanted{false};
        mutable std::mutex mutex;   // stats only: the sound thread writes once a buffer, the player reads
        Stats st;
        int port = -1;
        Shape shape;
        bool running = false;
        std::unique_ptr<tplimit::Limiter> limiter;
        std::vector<float> work;
        std::vector<uint8_t> out;
    };

    Stage &global();
}

#endif // PS4IPTV_PLAYER_TP_OUTPUT_H

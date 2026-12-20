// NEXT3 §8: the audio lab's channel walk. An accepted AudioOut format proves only that the system mixer took the
// samples; whether a channel reaches a speaker, and which one, only a listener can tell. So every channel plays its own
// number of short beeps, one channel after the other (channel 1: 1 beep, channel 8: 8 beeps): counting the beeps that
// come from each speaker gives the real mapping, whatever the channel names are. Header only: host-tested
// (tests/host/test_audio_walk.cpp), used by src/platform/audio_probe.cpp in the lab, never by the player.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace audiowalk {

    constexpr int RATE = 48000;
    constexpr double LEVEL = 0.1;            // -20 dBFS: audible, never loud
    constexpr double BEEP_S = 0.12, BEEP_GAP_S = 0.12, CHANNEL_GAP_S = 0.7, FADE_S = 0.005;
    constexpr double TONE_HZ = 440.0, LFE_HZ = 60.0;   // a subwoofer's low-pass would hide 440 Hz

    // The names are what public sources presume (shadPS4 audioout.h); the walk does not depend on them
    inline const char *presumedName(unsigned channels, bool standardOrder, unsigned c) {
        if (channels == 1) return "mono";
        if (channels == 2) return c == 0 ? "left" : "right";
        static const char *const native[8] = {"front left", "front right", "centre", "LFE", "side left", "side right",
                                              "back left", "back right"};
        static const char *const standard[8] = {"front left", "front right", "centre", "LFE", "back left", "back right",
                                                "side left", "side right"};
        return c < 8 ? (standardOrder ? standard[c] : native[c]) : "?";
    }

    class Plan {
    public:
        explicit Plan(unsigned channels) : channels_(channels) {}

        unsigned channels() const { return channels_; }

        static size_t frames(double seconds) { return (size_t) std::lround(seconds * RATE); }

        // channel c's share: (c + 1) beeps, then the gap before the next channel
        static size_t channelFrames(unsigned c) {
            return (c + 1) * (frames(BEEP_S) + frames(BEEP_GAP_S)) + frames(CHANNEL_GAP_S);
        }

        size_t totalFrames() const {
            size_t n = 0;
            for (unsigned c = 0; c < channels_; c++) n += channelFrames(c);
            return n;
        }

        double seconds() const { return (double) totalFrames() / RATE; }

        // which channel sounds at this frame and how loud (0 between beeps); -1 when silent everywhere
        int at(size_t frame, double &gain, double &hz, bool lfeAtFour) const {
            size_t start = 0;
            for (unsigned c = 0; c < channels_; c++) {
                const size_t length = channelFrames(c);
                if (frame < start + length) {
                    const size_t local = frame - start, beep = frames(BEEP_S), cycle = beep + frames(BEEP_GAP_S);
                    if (local >= (c + 1) * cycle || local % cycle >= beep) return -1;
                    const size_t in = local % cycle, fade = frames(FADE_S);
                    gain = LEVEL;
                    if (in < fade) gain *= (double) in / fade;
                    if (beep - in <= fade) gain *= (double) (beep - in) / fade;
                    hz = lfeAtFour && channels_ == 8 && c == 3 ? LFE_HZ : TONE_HZ;
                    return (int) c;
                }
                start += length;
            }
            return -1;
        }

        // interleaved samples for frames [first, first + count): S16 or float, every channel of the format
        void fill(bool isFloat, size_t first, size_t count, uint8_t *out) const {
            const size_t bytes = isFloat ? 4 : 2;
            std::memset(out, 0, count * channels_ * bytes);
            for (size_t i = 0; i < count; i++) {
                double gain = 0, hz = TONE_HZ;
                const int c = at(first + i, gain, hz, true);
                if (c < 0) continue;
                const double v = gain * std::sin(2.0 * M_PI * hz * (double) (first + i) / RATE);
                uint8_t *slot = out + (i * channels_ + (size_t) c) * bytes;
                if (isFloat) {
                    const float f = (float) v;
                    std::memcpy(slot, &f, 4);
                } else {
                    const int16_t s = (int16_t) std::lround(v * 32767.0);
                    std::memcpy(slot, &s, 2);
                }
            }
        }

    private:
        unsigned channels_;
    };
}

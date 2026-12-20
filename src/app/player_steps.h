// Next cycle §11.2 / §12: the player's manual subtitle timing steps and its playback speeds (host-testable).
// Timing: 0.25 s steps from 0.00 (the default and the reset), no user-facing limit (only DELAY_SAFETY); + = shown
// later.
// Speeds: 0.5x to 2x; mpv keeps the pitch (audio-pitch-correction).

#ifndef PS4IPTV_APP_PLAYER_STEPS_H
#define PS4IPTV_APP_PLAYER_STEPS_H

#include <algorithm>
#include <cmath>

#include "../platform/input.h"

namespace playersteps {
    const double DELAY_STEP = 0.25;
    // §11.2: no user-facing limit. Only a numerical safety bound: mpv keeps sub-delay as a float, and quarter
    // seconds stay exact in a float far beyond a day; no video is longer than this
    const double DELAY_SAFETY = 86400;
    const int DELAY_FAST_AFTER = 12;     // a held button: after this many repeats, 1.00 s a repeat
    const int DELAY_BIG_STEPS = 20;      // L1 / R1: 5.00 s

    // a finite value on the 0.25 s grid within the safety bound (NaN / inf: 0)
    inline double snapDelay(double seconds) {
        if (!std::isfinite(seconds)) {
            return 0;
        }
        seconds = std::min(std::max(seconds, -DELAY_SAFETY), DELAY_SAFETY);
        double v = std::round(seconds / DELAY_STEP) * DELAY_STEP;
        return v == 0 ? 0 : v;   // never -0.00
    }

    inline double stepDelay(double seconds, int steps) {
        return snapDelay(snapDelay(seconds) + steps * DELAY_STEP);
    }

    // the timing adjuster's input (screens::makeTimingAdjuster): Left / Right = -/+ 0.25 s (held: 1.00 s after
    // DELAY_FAST_AFTER repeats), L1 / R1 = -/+ 5.00 s, Square = 0.00, Cross / Circle / Options = done (the value is
    // applied at every change, nothing to undo)
    struct TimingAdjust {
        enum class Result {
            None,
            Changed,
            Done
        };

        double value = 0;

        explicit TimingAdjust(double start) : value(snapDelay(start)) {}

        Result apply(PadButton b, bool repeat, int repeatCount) {
            int steps = 0;
            switch (b) {
                case PadButton::Left:
                case PadButton::Right:
                    steps = (repeat && repeatCount >= DELAY_FAST_AFTER) ? 4 : 1;
                    steps = b == PadButton::Left ? -steps : steps;
                    break;
                case PadButton::L1:
                case PadButton::R1:
                    steps = b == PadButton::L1 ? -DELAY_BIG_STEPS : DELAY_BIG_STEPS;
                    break;
                case PadButton::Square:
                    if (value == 0) {
                        return Result::None;
                    }
                    value = 0;
                    return Result::Changed;
                case PadButton::Cross:
                case PadButton::Circle:
                case PadButton::Options:
                    return repeat ? Result::None : Result::Done;
                default:
                    return Result::None;
            }
            double next = stepDelay(value, steps);
            if (next == value) {
                return Result::None;
            }
            value = next;
            return Result::Changed;
        }
    };

    const double SPEEDS[] = {0.5, 0.75, 1, 1.25, 1.5, 1.75, 2};
    const int SPEED_COUNT = (int) (sizeof(SPEEDS) / sizeof(SPEEDS[0]));

    inline int speedIndex(double speed) {
        int best = 2;
        for (int i = 0; i < SPEED_COUNT; i++) {
            if (std::fabs(SPEEDS[i] - speed) < std::fabs(SPEEDS[best] - speed)) {
                best = i;
            }
        }
        return best;
    }
}

#endif // PS4IPTV_APP_PLAYER_STEPS_H

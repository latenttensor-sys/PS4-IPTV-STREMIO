// SPDX-License-Identifier: GPL-3.0-or-later
// What a playing film does when the system's interface comes over V7 (the PS button's home screen or quick menu, the
// power menu, V7 put in the background) and when V7 is in front again.
//
// On the PS4 a close from the system menu, "Turn off PS4" and an installation end the process without any signal
// (every lifecycle trace since HW2: no close record, the log ends at "system interface: over V7"). Whatever V7 had not
// written by then is lost, and the decoder and the graphics processor were still being fed while the process was
// taken down. The only notice V7 ever gets is that the system's interface came over it, a few seconds before (the
// user still has to choose Close and confirm it). So at that moment the film's exact position is written and the film
// paused: the close then finds nothing in flight and nothing unsaved. When V7 is in front again, a film V7 paused
// itself plays on; one the user had paused stays paused. Pure logic: no clock, no player.
#ifndef PS4IPTV_APP_SYSTEM_UI_PAUSE_H
#define PS4IPTV_APP_SYSTEM_UI_PAUSE_H

namespace sysui {

    enum class Action {
        None,
        SaveAndPause,   // write the exact position now, then pause
        Resume          // V7 had paused it: play on
    };

    class FilmPause {
    public:
        // the system's interface changed (over: it is over V7 now); playing: the film plays or waits for data
        // (Playing / Buffering), paused: the user's pause (or the end's)
        Action change(bool over, bool playing, bool paused) {
            if (over) {
                if (byV7) {
                    return Action::None;   // already paused for it (a second notice: overlaid, then background)
                }
                if (playing) {
                    byV7 = true;
                    return Action::SaveAndPause;
                }
                return Action::None;   // stopped, opening, or the user's own pause: left as it is
            }
            const bool resume = byV7 && paused;
            byV7 = false;
            return resume ? Action::Resume : Action::None;
        }

        // the user paused or played the film themselves (or another file opened): V7 no longer resumes it
        void userChanged() { byV7 = false; }

        bool pausedByV7() const { return byV7; }

    private:
        bool byV7 = false;
    };

}

#endif

// The film's pause when the system's interface comes over V7 (app/system_ui_pause.h): a close from the system menu
// ends the process without notice, so the position is written and the film paused at the only notice V7 gets.
#include "check.h"
#include "../../src/app/system_ui_pause.h"

using sysui::Action;
using sysui::FilmPause;

TEST(system_ui_a_playing_film_is_saved_paused_and_resumed) {
    FilmPause p;
    CHECK(p.change(true, true, false) == Action::SaveAndPause);
    CHECK(p.pausedByV7());
    CHECK(p.change(false, false, true) == Action::Resume);   // V7 in front again: it plays on
    CHECK(!p.pausedByV7());
    CHECK(p.change(false, false, true) == Action::None);     // only once
}

TEST(system_ui_the_users_pause_is_kept) {
    FilmPause p;
    CHECK(p.change(true, false, true) == Action::None);      // already paused by the user: nothing to write again
    CHECK(p.change(false, false, true) == Action::None);     // and it stays paused
    // paused by V7, then the user plays or pauses (or another item opens) before V7 is in front: never resumed by V7
    CHECK(p.change(true, true, false) == Action::SaveAndPause);
    p.userChanged();
    CHECK(p.change(false, false, true) == Action::None);
}

TEST(system_ui_a_film_that_stopped_meanwhile_is_not_started) {
    FilmPause p;
    CHECK(p.change(true, true, false) == Action::SaveAndPause);
    CHECK(p.change(false, false, false) == Action::None);    // ended or stopped while the menu was open
    CHECK(p.change(true, false, false) == Action::None);     // nothing plays: nothing to do
    CHECK(p.change(false, false, true) == Action::None);
}

TEST(system_ui_waiting_for_data_counts_as_playing) {
    FilmPause p;   // Buffering is passed as playing: it would play on its own once the data is there
    CHECK(p.change(true, true, false) == Action::SaveAndPause);
    CHECK(p.change(true, false, true) == Action::None);   // a second notice (overlaid, then background): V7's pause kept
    CHECK(p.pausedByV7());
    CHECK(p.change(false, false, true) == Action::Resume);
}

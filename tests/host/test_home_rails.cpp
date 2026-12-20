// Home rails (v7-ux-9): Recently Watched cards identify the item only (never where playback stopped - that is Continue
// Watching), and the "more" chevron right of a rail shows exactly while items lie off-screen to the right
// (scroll::moreAfter), while scrolling and after removals.

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "check.h"
#include "../../src/app/home_cards.h"
#include "../../src/app/player_steps.h"
#include "../../src/i18n/i18n.h"
#include "../../src/ui/layout.h"
#include "../../src/ui/scroll_math.h"
#include "../../src/platform/input_actions.h"

using homecards::Rail;
using iptv::ContentType;

namespace {
    HistoryEntry entry(ContentType t, double pos, double dur, bool watched = false) {
        HistoryEntry h;
        h.type = t;
        h.id = "x";
        h.name = "Pilot";
        h.seriesId = t == ContentType::Series ? "s1" : "";
        h.seriesName = "The Series";
        h.season = 1;
        h.episode = 3;
        h.position = pos;
        h.duration = dur;
        h.watched = watched;
        return h;
    }

    bool mentionsPlayback(const homecards::Text &t, const HistoryEntry &h) {
        const std::string watched = i18n::tr("progress.watched");
        const std::string upNext = i18n::tr("home.up_next");
        return t.progress > 0 || t.third.find(watched) != std::string::npos || t.third.find(upNext) != std::string::npos
               || (h.duration > 0 && t.third.find(':') != std::string::npos)      // "12:34 left" / times
               || t.second.find(':') != std::string::npos;
    }
}

TEST(home_recently_watched_cards_identify_only) {
    i18n::setLanguage(i18n::Language::English);
    // an episode / a movie in progress, watched ones, a series' next episode, a channel
    std::vector<HistoryEntry> items = {entry(ContentType::Series, 1200, 2700), entry(ContentType::Movie, 3000, 6000),
                                       entry(ContentType::Movie, 6000, 6000, true), entry(ContentType::Series, 2690, 2700, true),
                                       entry(ContentType::Live, 0, 0)};
    HistoryEntry next = entry(ContentType::Series, 0, 2700);
    next.upNext = true;
    items.push_back(next);
    for (const HistoryEntry &h: items) {
        homecards::Text r = homecards::historyCard(h, Rail::Recent, h.type == ContentType::Live ? "101" : "");
        CHECK(!mentionsPlayback(r, h));            // no position, time, progress bar, Watched or Next episode
        CHECK(r.progress == 0);
    }
    // what each card says instead
    homecards::Text ep = homecards::historyCard(items[0], Rail::Recent);
    CHECK(ep.second == "S01E03 \xC2\xB7 Pilot" && ep.third == i18n::tr("home.kind_series"));
    homecards::Text movie = homecards::historyCard(items[1], Rail::Recent);
    CHECK(movie.second == i18n::tr("home.kind_movie") && movie.third.empty());
    homecards::Text ch = homecards::historyCard(items[4], Rail::Recent, "101");
    CHECK(ch.second == i18n::tr("home.kind_live") && ch.third == "101");
    CHECK(homecards::historyCard(items[4], Rail::Recent, "").third.empty());   // number unknown: nothing
    HistoryEntry untitled = items[0];
    untitled.name = "";
    CHECK(homecards::historyCard(untitled, Rail::Recent).second == "S01E03 \xC2\xB7 " + i18n::tr("episode.number", {"3"}));
}

TEST(home_continue_watching_cards_keep_their_progress) {
    i18n::setLanguage(i18n::Language::English);
    homecards::Text ep = homecards::historyCard(entry(ContentType::Series, 1200, 2700), Rail::Continue);
    CHECK(ep.progress > 0.4f && ep.progress < 0.5f && !ep.third.empty());   // time left + the bar
    HistoryEntry next = entry(ContentType::Series, 0, 2700);
    next.upNext = true;
    CHECK(homecards::historyCard(next, Rail::Continue).third == i18n::tr("home.up_next"));
    CHECK(homecards::historyCard(entry(ContentType::Movie, 3000, 6000), Rail::Continue).progress > 0);
}

namespace {
    // Home's rail scrolling (refresh()): whole cards, the focused one always among the three on screen; a rebuild
    // (a removal) clamps the first card to the new count
    struct RailSim {
        int count;
        int index = 0;
        int first = 0;
        const int visible = layout::home::CARDS_VISIBLE;

        void refresh() {
            index = std::min(index, std::max(0, count - 1));
            if (index < first) {
                first = index;
            } else if (index >= first + visible) {
                first = index - visible + 1;
            }
        }

        void move(int d) {
            index = std::min(std::max(index + d, 0), std::max(0, count - 1));
            refresh();
        }

        void remove() {   // the focused card is removed: the row is rebuilt, then refreshed
            count = std::max(0, count - 1);
            first = std::min(first, std::max(0, count - visible));
            refresh();
        }

        bool more() const { return scroll::moreAfter(first, visible, count); }
    };
}

TEST(home_rail_more_indicator) {
    CHECK(layout::home::CARDS_VISIBLE == 2);   // design-references/home.webp: two wide cards per rail
    // fits completely: never shown
    for (int n = 0; n <= 2; n++) {
        RailSim r{n};
        r.refresh();
        CHECK(!r.more());
        r.move(1);
        r.move(1);
        CHECK(!r.more());
    }
    // ten items: shown until the end is on screen, while scrolling both ways
    RailSim r{10};
    r.refresh();
    CHECK(r.more());
    for (int i = 0; i < 9; i++) {
        r.move(1);
        CHECK(r.more() == (r.first + 2 < 10));
    }
    CHECK(r.index == 9 && r.first == 8 && !r.more());   // the end reached: hidden
    r.move(-1);
    CHECK(!r.more());                                    // still the last two on screen
    r.move(-1);
    CHECK(r.first == 7 && r.more());                     // scrolled back: shown again
    // removals: three items, at the last one -> after removing it two fit: hidden
    RailSim rm{3};
    rm.refresh();
    CHECK(rm.more());
    rm.move(2);
    CHECK(rm.first == 1 && !rm.more());
    rm.remove();
    CHECK(rm.count == 2 && rm.first == 0 && !rm.more());
    // removing from the front of a long rail keeps it shown while more remain, hides it when they fit
    RailSim front{5};
    front.refresh();
    front.remove();
    CHECK(front.more());
    front.remove();
    front.remove();
    CHECK(front.count == 2 && !front.more());
    // edge values
    CHECK(!scroll::moreAfter(0, 3, 3) && scroll::moreAfter(0, 3, 4) && !scroll::moreAfter(1, 3, 4));
    CHECK(!scroll::moreAfter(0, 0, 10) && scroll::moreAfter(-2, 3, 4));
}

// ---- v7-ux-10: the chevron inside the TV-safe area, the Settings gear, L1 / R1 through the top navigation

#include <cmath>

#include "../../src/app/home_nav.h"
#include "../../src/ui/icon_shapes.h"

TEST(home_rail_more_chevron_inside_the_safe_area) {
    namespace L = layout::home;
    CHECK(L::RAIL_MORE_RIGHT <= layout::SAFE_RIGHT);                       // never outside the 5 % right margin
    CHECK(L::RAIL_MORE_RIGHT >= layout::SAFE_RIGHT - 1);                   // at the rail's right edge
    // the rail's right edge is the third card's right edge: three cards fill the content width
    CHECK(layout::SAFE_X + L::CARDS_VISIBLE * L::CARD_W + (L::CARDS_VISIBLE - 1) * L::CARD_GAP == layout::SAFE_RIGHT);
    // on the heading line, not over the cards (they start RAIL_HEADING_H below the rail's top)
    CHECK(L::RAIL_MORE_CENTER_Y > 0 && L::RAIL_MORE_CENTER_Y < L::RAIL_HEADING_H / 2);
}

TEST(home_settings_icon_is_a_gear_like_the_other_icons) {
    const float s = 64, c = s / 2;
    std::vector<ui::icons::Point> p = ui::icons::gear(c, c, s);
    CHECK_EQ(p.size(), (size_t) (4 * ui::icons::GEAR_TEETH));
    float maxR = 0, minR = 1e9f, prev = -1e9f;
    double turn = 0;
    for (size_t i = 0; i < p.size(); i++) {
        float r = std::hypot(p[i].x - c, p[i].y - c);
        maxR = std::max(maxR, r);
        minR = std::min(minR, r);
        // star-shaped around the centre: the angle only ever increases (the fan fill and the outline both work)
        float a = std::atan2(p[i].y - c, p[i].x - c);
        if (i > 0) {
            float d = a - prev;
            while (d < 0) {
                d += 2 * 3.14159265f;
            }
            CHECK(d > 0 && d < 3.14159265f);
            turn += d;
        }
        prev = a;
    }
    // closing the outline (last point -> first) completes exactly one turn around the centre
    float close = std::atan2(p[0].y - c, p[0].x - c) - prev;
    while (close < 0) {
        close += 2 * 3.14159265f;
    }
    CHECK(close > 0 && std::fabs(turn + close - 2 * 3.14159265) < 0.001);
    // the same size as the other icons (the favorites star's points reach 0.24 x the button): teeth stand out
    CHECK(std::fabs(maxR - 0.235f * s) < 0.01f && std::fabs(minR - 0.175f * s) < 0.01f);
    CHECK(maxR - minR > 0.05f * s && maxR <= 0.25f * s);
    CHECK(ui::icons::GEAR_HUB * s > 2 && ui::icons::GEAR_HUB < ui::icons::GEAR_INNER / 2);
    // inside the round button
    for (const auto &q: p) {
        CHECK(q.x > 0 && q.x < s && q.y > 0 && q.y < s);
    }
}

TEST(home_l1_r1_through_the_top_navigation) {
    // Home, Live TV, Movies, Series, Local Media, Search, Favorites, Downloads, Settings
    const int n = 9;
    std::vector<int> visited;
    int at = 0;
    for (int i = 0; i < 12; i++) {           // R1 from Home to Settings, then it stops
        at = homenav::shoulder(at, n, 1);
        visited.push_back(at);
    }
    CHECK((std::vector<int>(visited.begin(), visited.begin() + 8) == std::vector<int>{1, 2, 3, 4, 5, 6, 7, 8}));
    CHECK(at == 8 && homenav::shoulder(8, n, 1) == 8);     // the end: no wrap
    for (int i = 0; i < 12; i++) {           // L1 back to Home, then it stops
        at = homenav::shoulder(at, n, -1);
    }
    CHECK(at == 0 && homenav::shoulder(0, n, -1) == 0);
    // from the hero / a rail: the item after / before the navigation's last focus (Home at first)
    CHECK(homenav::shoulder(0, n, 1) == 1 && homenav::shoulder(0, n, -1) == 0);
    CHECK(homenav::shoulder(3, n, 1) == 4 && homenav::shoulder(3, n, -1) == 2);
    // playlist sources (no Movies / Series: 7 items) and odd input
    CHECK(homenav::shoulder(6, 7, 1) == 6 && homenav::shoulder(20, 7, -1) == 5 && homenav::shoulder(-3, 7, 1) == 1);
    CHECK(homenav::shoulder(0, 0, 1) == 0);
    // the keyboard follows the centralized mapping: Tab / Shift+Tab are R1 / L1 everywhere (platform/input_actions.h)
    kbd::Event tab;
    tab.key = kbd::Key::Tab;
    InputEvent out;
    CHECK(actions::routeUniversal(tab, out) && out.button == PadButton::R1);
    tab.shift = true;
    CHECK(actions::routeUniversal(tab, out) && out.button == PadButton::L1);
}

// §15: L1 / R1 on a tab's page open the neighbouring tab; the ends stop; a page that is not a tab is not taken
TEST(nav_l1_r1_step_through_the_tabs) {
    enum S { Home, Discover, Live, Movies, Series, Local, Search };
    const std::vector<S> tabs = {Home, Discover, Live, Movies, Series, Local};
    CHECK(homenav::sectionStep(tabs, Home, 1) == 1);
    CHECK(homenav::sectionStep(tabs, Movies, -1) == 2);
    CHECK(homenav::sectionStep(tabs, Series, 1) == 5);
    CHECK(homenav::sectionStep(tabs, Home, -1) == -1);     // the first tab: nothing further
    CHECK(homenav::sectionStep(tabs, Local, 1) == -1);     // the last tab
    CHECK(homenav::sectionStep(tabs, Search, 1) == -2);    // an icon page keeps its own L1 / R1
    const std::vector<S> playlist = {Home, Live, Local};   // an M3U source: no Discover, Movies, Series
    CHECK(homenav::sectionStep(playlist, Live, 1) == 2);
    CHECK(homenav::sectionStep(playlist, Movies, 1) == -2);
}

// §11.2: subtitle timing in even 0.25 s steps, 0.00 in the middle, wide range; §12: speeds, 1x the default
TEST(player_subtitle_timing_and_speed_steps) {
    using namespace playersteps;
    // §11.2: 0.25 s steps from 0.00, no user-facing limit (owner 2026-12-15: the ±60 s of P3 removed)
    CHECK(stepDelay(0, 1) == 0.25 && stepDelay(0, -1) == -0.25 && stepDelay(0.25, -1) == 0.0);
    double v = 0;
    for (int i = 0; i < 1000; i++) {
        v = stepDelay(v, 1);
    }
    CHECK(v == 250.0);                                   // far beyond P3's 60 s, exact (no drift after 1000 presses)
    CHECK(stepDelay(-59.75, -4) == -60.75);
    CHECK(snapDelay(7.3) == 7.25 && snapDelay(-13.4) == -13.5);
    CHECK(snapDelay(1e9) == DELAY_SAFETY && snapDelay(-1e9) == -DELAY_SAFETY);   // only the numerical bound
    CHECK(snapDelay(std::nan("")) == 0 && snapDelay(INFINITY) == 0);
    CHECK(!std::signbit(snapDelay(-0.1)));                 // never "-0.00"
    TimingAdjust t(0);
    CHECK(t.apply(PadButton::Right, false, 0) == TimingAdjust::Result::Changed && t.value == 0.25);
    CHECK(t.apply(PadButton::Left, false, 0) == TimingAdjust::Result::Changed && t.value == 0);
    CHECK(t.apply(PadButton::Left, true, 3) == TimingAdjust::Result::Changed && t.value == -0.25);
    CHECK(t.apply(PadButton::Left, true, DELAY_FAST_AFTER) == TimingAdjust::Result::Changed && t.value == -1.25);
    CHECK(t.apply(PadButton::R1, false, 0) == TimingAdjust::Result::Changed && t.value == 3.75);
    CHECK(t.apply(PadButton::L1, false, 0) == TimingAdjust::Result::Changed && t.value == -1.25);
    CHECK(t.apply(PadButton::Square, false, 0) == TimingAdjust::Result::Changed && t.value == 0);
    CHECK(t.apply(PadButton::Square, false, 0) == TimingAdjust::Result::None);
    CHECK(t.apply(PadButton::Up, false, 0) == TimingAdjust::Result::None);
    CHECK(t.apply(PadButton::Cross, true, 2) == TimingAdjust::Result::None);   // a held Cross from the menu
    CHECK(t.apply(PadButton::Circle, false, 0) == TimingAdjust::Result::Done);
    TimingAdjust edge(DELAY_SAFETY);
    CHECK(edge.apply(PadButton::Right, false, 0) == TimingAdjust::Result::None && edge.value == DELAY_SAFETY);
    CHECK(SPEEDS[speedIndex(1)] == 1.0 && SPEEDS[speedIndex(1.26)] == 1.25 && SPEEDS[speedIndex(9)] == 2.0);
}

// NEXT1-FIX1: every destination of the navigation; a press opens the neighbour, a hold walks the highlight and opens
// what it rests on when let go; the ends stop; the other button never steps a walk
TEST(nav_shoulder_walk_through_every_destination) {
    enum S { Home, Discover, Live, Movies, Series, Local, Search, Favorites, Downloads, Settings, Profiles };
    const std::vector<S> dest = {Home, Discover, Live, Movies, Series, Local, Search, Favorites, Downloads, Settings};
    const int n = (int) dest.size();
    // a press on Local Media now reaches Search (the NEXT1 console run: it stopped at Local Media)
    CHECK(homenav::sectionStep(dest, Local, 1) == 6);
    CHECK(homenav::sectionStep(dest, Settings, 1) == -1 && homenav::sectionStep(dest, Home, -1) == -1);
    CHECK(homenav::sectionStep(dest, Profiles, 1) == -2);   // not a destination: not taken
    // held R1 from Home: the press opened Discover, 7 repeats walk to Settings and further repeats stay there
    homenav::ShoulderWalk w;
    CHECK(!w.walking() && w.highlighted() == -1 && w.release() == -1 && !w.step(1, n));
    w.start(1, 1);
    CHECK(w.walking() && w.highlighted() == 1);
    for (int i = 0; i < 7; i++) CHECK(w.step(1, n));
    CHECK(w.highlighted() == 8);
    for (int i = 0; i < 5; i++) CHECK(w.step(1, n));
    CHECK(w.highlighted() == 9);                     // Settings: the end, no wrap
    CHECK(!w.step(-1, n) && w.highlighted() == 9);   // L1's repeat never steps an R1 walk
    CHECK(w.release() == 9 && !w.walking());         // let go: Settings opens
    // a press with no repeat (a tap): nothing more opens at the release
    w.start(4, -1);
    CHECK(w.release() == -1);
    // held L1 from Series: the press opened Movies (3), the walk ends at Home (0)
    w.start(3, -1);
    for (int i = 0; i < 9; i++) w.step(-1, n);
    CHECK(w.highlighted() == 0 && w.release() == 0);
    // a playlist source (Home, Live TV, Local Media + the four icons): the indexes follow its own list
    const std::vector<S> playlist = {Home, Live, Local, Search, Favorites, Downloads, Settings};
    CHECK(homenav::sectionStep(playlist, Local, 1) == 3 && homenav::sectionStep(playlist, Search, -1) == 2);
    w.start(1, 1);
    for (int i = 0; i < 20; i++) w.step(1, (int) playlist.size());
    CHECK(w.release() == 6);
    // cancelled (a modal opened, the page changed under it): nothing opens
    w.start(2, 1);
    w.step(1, n);
    w.cancel();
    CHECK(!w.walking() && w.release() == -1);
}

// NEXT3 §11 (owner, NEXT2 console use): the source chip right of the icons is the last destination: R1 on Settings
// reaches it, L1 from it returns to Settings, a hold walks onto it and stops there; it opens no page (App focuses the
// chip on Home; the active source changes only in the selector Cross opens)
TEST(nav_source_chip_is_the_last_destination) {
    enum S { Home, Discover, Live, Movies, Series, Local, Search, Favorites, Downloads, Settings, Source };
    const std::vector<S> dest = {Home, Discover, Live, Movies, Series, Local, Search, Favorites, Downloads, Settings,
                                 Source};
    const int n = (int) dest.size();
    CHECK(homenav::sectionStep(dest, Settings, 1) == 10);   // R1 on Settings: the chip
    CHECK(homenav::sectionStep(dest, Source, -1) == 9);     // L1 on the chip: Settings again
    CHECK(homenav::sectionStep(dest, Source, 1) == -1);     // the end: nothing further, no wrap
    homenav::ShoulderWalk w;
    w.start(1, 1);                                          // held R1 from Home
    for (int i = 0; i < 30; i++) w.step(1, n);
    CHECK(w.highlighted() == 10 && w.release() == 10);      // the walk rests on the chip
    w.start(9, -1);                                         // held L1 from the chip: the press opened Settings
    for (int i = 0; i < 30; i++) w.step(-1, n);
    CHECK(w.release() == 0);                                // ... and walks back to Home
    // a playlist source keeps its own list, the chip last
    const std::vector<S> playlist = {Home, Live, Local, Search, Favorites, Downloads, Settings, Source};
    CHECK(homenav::sectionStep(playlist, Settings, 1) == 7 && homenav::sectionStep(playlist, Source, -1) == 6);
}

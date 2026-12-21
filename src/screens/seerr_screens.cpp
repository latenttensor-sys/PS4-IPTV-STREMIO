// Seerr (Overseerr / Jellyseerr) UI screens (ADR-003, visual design approved 2026-12-21):
//   - makeSeerrSettings: enter ONLY Seerr URL/IP; auto-reuses saved Jellyfin profile login.
//   - makeSeerrBrowse:   Request (Seerr) mode for Discover, Movies, and Series with L2/R2 Library <-> Seerr split,
//                        Filter modal (sort, genre, min rating, year, TV status), and distinct status pills.
//   - makeSeerrDetail:   Dedicated detail screen (season toggles for partialRequestsEnabled, Request/Cancel/Issue,
//                        and "Watch in Library" when AVAILABLE matches the active VOD library).
//   - makeSeerrSearch:   Separated Seerr search (keeps Search > All 100% local/playable).
//   - makeSeerrRequests: Manage requests (approve, decline, retry, cancel).
//
// Strict theme rule: all colours come from theme::* tokens (no colour literals).

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <set>
#include <utility>

#include "common.h"
#include "../core/format.h"
#include "../iptv/seerr_api.h"
#include "../platform/clock.h"
#include "../storage/seerr_meta_cache.h"

using namespace c2d;

namespace {

    std::string lowerAscii(std::string s) {
        for (char &c: s) {
            c = (char) std::tolower((unsigned char) c);
        }
        return s;
    }

    Color statusBg(seerr::MediaStatus st) {
        switch (st) {
            case seerr::MediaStatus::Available:
                return theme::success();
            case seerr::MediaStatus::Pending:
            case seerr::MediaStatus::Processing:
                return theme::warning();
            case seerr::MediaStatus::PartiallyAvailable:
                return theme::accent();
            default:
                return theme::surfaceElevated();
        }
    }

    Color statusFg(seerr::MediaStatus st) {
        switch (st) {
            case seerr::MediaStatus::Available:
            case seerr::MediaStatus::Pending:
            case seerr::MediaStatus::Processing:
            case seerr::MediaStatus::PartiallyAvailable:
                return theme::onAccent();
            default:
                return theme::textPrimary();
        }
    }

    std::string statusLabel(seerr::MediaStatus st) {
        switch (st) {
            case seerr::MediaStatus::Available:
                return tr("seerr.status.available");
            case seerr::MediaStatus::Pending:
                return tr("seerr.status.pending");
            case seerr::MediaStatus::Processing:
                return tr("seerr.status.processing");
            case seerr::MediaStatus::PartiallyAvailable:
                return tr("seerr.status.partial");
            case seerr::MediaStatus::Deleted:
                return tr("seerr.status.deleted");
            default:
                return tr("seerr.status.request");
        }
    }

    // Small status badge drawn on Seerr poster tiles (never reuses Watched checkmark or Downloaded arrow).
    class StatusPill : public RectangleShape {
    public:
        StatusPill(float w = 132, float h = 28) : RectangleShape(FloatRect(0, 0, w, h)) {
            setCornersRadius(6);
            setFillColor(theme::surfaceElevated());
            text = ui::label(this, "", 14, 0, 5, ui::Weight::SemiBold, theme::textPrimary());
            text->setAlign(ui::Align::Center, w);
        }

        void setStatus(seerr::MediaStatus st) {
            setFillColor(statusBg(st));
            text->setColor(statusFg(st));
            text->setText(statusLabel(st));
        }

        void setTextRaw(const std::string &s, Color bg, Color fg) {
            setFillColor(bg);
            text->setColor(fg);
            text->setText(s);
        }

    private:
        ui::Label *text = nullptr;
    };

    // Match an AVAILABLE Seerr title against the signed-in VOD library (movie or series) by normalized title + year.
    int findInLibrary(App &app, const std::string &title, int year, bool isTv) {
        const std::string target = lowerAscii(title);
        if (target.empty()) {
            return -1;
        }
        if (isTv) {
            const auto &items = app.vod().series().items();
            int fallback = -1;
            for (size_t i = 0; i < items.size(); i++) {
                const std::string name = lowerAscii(items[i].title.empty() ? items[i].name : items[i].title);
                if (name == target) {
                    if (year <= 0 || items[i].year == year) {
                        return (int) i;
                    }
                    if (fallback < 0) {
                        fallback = (int) i;
                    }
                }
            }
            return fallback;
        }
        const auto &items = app.vod().movies().items();
        int fallback = -1;
        for (size_t i = 0; i < items.size(); i++) {
            const std::string name = lowerAscii(items[i].title.empty() ? items[i].name : items[i].title);
            if (name == target) {
                if (year <= 0 || items[i].year == year) {
                    return (int) i;
                }
                if (fallback < 0) {
                    fallback = (int) i;
                }
            }
        }
        return fallback;
    }

    // ------------------------------------------------------------------ Seerr Settings Screen
    class SeerrSettingsScreen final : public Screen {
    public:
        explicit SeerrSettingsScreen(App &a) : Screen(a) {
            ui::background(this);
            screens::header(this, tr("seerr.title"), tr("seerr.settings.subtitle"), screens::Section::Settings);

            const float x = theme::SAFE_X;
            const float w = 980;
            ui::label(this, tr("seerr.settings.url_label"), theme::CAPTION, x, 240, ui::Weight::SemiBold,
                      theme::textMuted());
            urlBox = ui::box(this, FloatRect(x, 274, w, 68), theme::card(), theme::RADIUS);
            urlBox->setOutlineThickness(theme::FOCUS_RING);
            urlBox->setOutlineColor(theme::accent());
            urlText = ui::label(urlBox, "", theme::BODY, 24, 18, ui::Weight::Regular, theme::textStrong());
            urlText->setMaxWidth(w - 48);

            jfLine = ui::label(this, "", theme::LABEL, x, 370, ui::Weight::Regular, theme::textSecondary());
            jfLine->setMaxWidth(w);
            statusLine = ui::label(this, "", theme::BODY, x, 424, ui::Weight::SemiBold, theme::textPrimary());
            statusLine->setMaxWidth(w);
            detailLine = ui::label(this, "", theme::LABEL, x, 474, ui::Weight::Regular, theme::textSecondary());
            detailLine->setMaxWidth(w);
            detailLine->setMaxLines(4);

            for (int i = 0; i < 4; i++) {
                buttons[i] = new ui::Button("", FloatRect(0, 0, 280, 62), i == 1);
                add(buttons[i]);
            }

            screens::hintBar(this, {{A::Confirm, tr("common.select")}, {A::Back, tr("common.back")}});
            refresh();
        }

        ~SeerrSettingsScreen() override {
            token.cancel();
            discoverToken.cancel();
        }

        const char *name() const override { return "seerr-settings"; }

        void onResume() override { refresh(); }

        void handleInput(const InputEvent &e) override {
            if (e.button == PadButton::Circle && !e.repeat) {
                app.pop();
                return;
            }
            if (e.button == PadButton::Left || e.button == PadButton::Right) {
                const int d = e.button == PadButton::Right ? 1 : -1;
                focus = std::max(0, std::min(buttonCount - 1, focus + d));
                refresh();
                return;
            }
            if (e.button == PadButton::Cross && !e.repeat && focus < buttonCount) {
                runAction(actions[focus]);
            }
        }

    private:
        enum BtnAct {
            ActEditUrl,
            ActConnect,
            ActDiscover,
            ActPickJf
        };

        void runAction(BtnAct act) {
            if (act == ActEditUrl) {
                app.push(screens::makeKeyboard(app, tr("seerr.settings.url_label"),
                                               app.settings().get().seerrUrl, false,
                                               guardedArgs([this](const std::string &v) {
                                                   discoverToken.cancel();
                                                   discovering = false;
                                                   app.settings().get().seerrUrl = v;
                                                   std::string serr;
                                                   if (!app.settings().save(&serr)) {
                                                       app.toast(tr("settings.save_failed"), ToastKind::Error);
                                                   }
                                                   app.seerr().clearSession();
                                                   refresh();
                                               })));
            } else if (act == ActConnect) {
                startConnect();
            } else if (act == ActDiscover) {
                startDiscover();
            } else if (act == ActPickJf) {
                pickJellyfinProfile();
            }
        }

        void startConnect() {
            discovering = false;
            discoverToken.cancel();
            busy = true;
            statusLine->setText(tr("seerr.settings.connecting"));
            redraw();
            token.cancel();
            token = app.seerr().connect(guardedArgs([this](const SeerrService::ConnectOutcome &o) {
                busy = false;
                app.toast(o.message, o.ok ? ToastKind::Success : ToastKind::Error);
                refresh();
            }));
        }

        void applyDiscoveredUrl(const std::string &url, bool toastFound) {
            app.settings().get().seerrUrl = url;
            std::string serr;
            if (!app.settings().save(&serr)) {
                app.toast(tr("settings.save_failed"), ToastKind::Error);
            }
            app.seerr().clearSession();
            if (toastFound) {
                app.toast(tr("seerr.discover.found_one", {url}), ToastKind::Success);
            }
            startConnect();
        }

        void startDiscover() {
            busy = false;
            token.cancel();
            discovering = true;
            statusLine->setText(tr("seerr.discover.searching"));
            detailLine->setText("");
            redraw();
            discoverToken.cancel();
            discoverToken = app.seerr().discoverLan(
                    "", true,
                    guardedArgs([this](const std::vector<landisc::SeerrServer> &list) {
                        discovering = false;
                        if (list.empty()) {
                            app.toast(tr("seerr.discover.none"), ToastKind::Info);
                            refresh();
                            return;
                        }
                        if (list.size() == 1) {
                            applyDiscoveredUrl(list[0].url, true);
                            return;
                        }
                        std::vector<std::string> labels;
                        labels.reserve(list.size());
                        for (const auto &s: list) {
                            labels.push_back(s.version.empty()
                                             ? s.url
                                             : tr("seerr.discover.item_version", {s.url, s.version}));
                        }
                        refresh();
                        app.push(screens::makeChoicePicker(
                                app, tr("seerr.discover.pick_title"), labels, 0,
                                whileAlive([this, list](int idx) {
                                    if (idx >= 0 && idx < (int) list.size()) {
                                        applyDiscoveredUrl(list[(size_t) idx].url, false);
                                    }
                                })));
                    }));
        }

        void pickJellyfinProfile() {
            std::vector<std::string> ids = {""};
            std::vector<std::string> labels = {tr("seerr.settings.auto_jf")};
            int cur = 0;
            const std::string sel = app.settings().get().seerrJellyfinProfileId;
            for (const iptv::Profile &p: app.profiles().profiles()) {
                if (p.isMediaServer()) {
                    if (p.id == sel) {
                        cur = (int) ids.size();
                    }
                    ids.push_back(p.id);
                    labels.push_back(p.name + " (" + p.username + ")");
                }
            }
            app.push(screens::makeChoicePicker(app, tr("seerr.settings.pick_jf"), labels, cur,
                                               whileAlive([this, ids](int idx) {
                                                   if (idx >= 0 && idx < (int) ids.size()) {
                                                       app.settings().get().seerrJellyfinProfileId = ids[(size_t) idx];
                                                       std::string serr;
                                                       if (!app.settings().save(&serr)) {
                                                           app.toast(tr("settings.save_failed"), ToastKind::Error);
                                                       }
                                                       app.seerr().clearSession();
                                                       refresh();
                                                   }
                                               })));
        }

        void refresh() {
            const std::string u = app.settings().get().seerrUrl;
            urlText->setText(u.empty() ? "http://example.com:8080" : u);
            urlText->setColor(u.empty() ? theme::textMuted() : theme::textStrong());

            int jfCount = 0;
            for (const iptv::Profile &p: app.profiles().profiles()) {
                if (p.isMediaServer()) {
                    jfCount++;
                }
            }

            bool multi = false;
            const iptv::Profile *jf = app.seerr().linkedJellyfinProfile(&multi);
            if (jf) {
                jfLine->setText(tr("seerr.settings.linked_jf", {jf->name, jf->username}));
            } else if (multi) {
                jfLine->setText(tr("seerr.settings.multiple_jf"));
            } else {
                jfLine->setText(tr("seerr.settings.no_jf"));
            }

            if (discovering) {
                statusLine->setText(tr("seerr.discover.searching"));
                detailLine->setText("");
            } else if (busy) {
                statusLine->setText(tr("seerr.settings.connecting"));
            } else if (app.seerr().signedIn()) {
                const auto st = app.seerr().serverStatus();
                const auto ps = app.seerr().publicSettings();
                statusLine->setText(tr("seerr.settings.connected", {st.version}));
                detailLine->setText(tr("seerr.settings.caps",
                                       {ps.partialRequestsEnabled ? tr("common.on") : tr("common.off"),
                                        ps.cacheImages ? tr("seerr.img.proxy") : tr("seerr.img.next")}));
            } else if (!app.seerr().lastError().empty()) {
                statusLine->setText(app.seerr().lastError());
                detailLine->setText("");
            } else {
                statusLine->setText(tr("seerr.settings.not_connected"));
                detailLine->setText(tr("seerr.settings.desc"));
            }

            buttonCount = 0;
            actions[buttonCount] = ActEditUrl;
            buttons[buttonCount]->setText(tr("seerr.settings.edit_url"));
            buttonCount++;
            actions[buttonCount] = ActConnect;
            buttons[buttonCount]->setText(tr("seerr.settings.connect"));
            buttonCount++;
            actions[buttonCount] = ActDiscover;
            buttons[buttonCount]->setText(tr("seerr.discover.find_button"));
            buttonCount++;
            if (jfCount > 1) {
                actions[buttonCount] = ActPickJf;
                buttons[buttonCount]->setText(tr("seerr.settings.pick_jf"));
                buttonCount++;
            }

            focus = std::max(0, std::min(buttonCount - 1, focus));
            for (int i = 0; i < 4; i++) {
                buttons[i]->setVisibility(i < buttonCount ? Visibility::Visible : Visibility::Hidden);
                buttons[i]->setFocused(i == focus);
            }
            screens::layoutButtons(buttons, buttonCount, theme::SAFE_X, 580, theme::CONTENT_W);
            redraw();
        }

        RectangleShape *urlBox = nullptr;
        ui::Label *urlText = nullptr;
        ui::Label *jfLine = nullptr;
        ui::Label *statusLine = nullptr;
        ui::Label *detailLine = nullptr;
        ui::Button *buttons[4] = {};
        BtnAct actions[4] = {};
        int buttonCount = 0;
        int focus = 0;
        bool busy = false;
        bool discovering = false;
        CancelToken token;
        CancelToken discoverToken;
    };

    // ------------------------------------------------------------------ Seerr Home Screen (Trending Movies + TV rails)
    class SeerrHomeScreen final : public Screen {
    public:
        explicit SeerrHomeScreen(App &a) : Screen(a) {
            ui::background(this);
            screens::pageNav(this, screens::Section::Home);

            float cx = theme::SAFE_X - ui::Chip::PAD;
            chipLibrary = new ui::Chip(tr("seerr.tab.library"), cx, 152, 0, 48);
            chipLibrary->setState(false, false);
            add(chipLibrary);
            cx += chipLibrary->width() + 12;
            chipSeerr = new ui::Chip(tr("seerr.tab.request"), cx, 152, 0, 48);
            chipSeerr->setState(true, false);
            add(chipSeerr);

            title = ui::label(this, "", theme::HEADING, theme::SAFE_X, 212, ui::Weight::SemiBold, theme::textStrong());
            title->setMaxWidth(theme::CONTENT_W);
            meta = ui::label(this, "", theme::LABEL, theme::SAFE_X, 252, ui::Weight::Regular, theme::textSecondary());
            meta->setMaxWidth(theme::CONTENT_W);

            const float panelLeft = theme::SAFE_X - PANEL_BLEED;
            panel = new ui::ClipPanel(FloatRect(panelLeft, PANEL_Y, theme::CONTENT_W + PANEL_BLEED * 2, PANEL_H));
            add(panel);

            const char *headings[2] = {"seerr.home.trending_movies", "seerr.home.trending_tv"};
            for (int r = 0; r < 2; r++) {
                Rail &rail = rails[r];
                rail.headingKey = headings[r];
                rail.root = new RectangleShape(FloatRect(0, (float) r * ROW_PITCH, panel->getSize().x, ROW_PITCH));
                rail.root->setFillColor(theme::none());
                panel->add(rail.root);

                rail.heading = ui::label(rail.root, tr(rail.headingKey), theme::BODY, PANEL_BLEED, 0,
                                         ui::Weight::SemiBold, theme::textStrong());
                rail.heading->setMaxWidth(theme::CONTENT_W);

                for (int s = 0; s < SLOTS; s++) {
                    auto *cell = new RectangleShape(FloatRect(0, POSTER_TOP, POSTER_W, POSTER_H));
                    cell->setFillColor(theme::none());
                    cell->setVisibility(Visibility::Hidden);
                    rail.root->add(cell);

                    auto *poster = new ui::PosterView(FloatRect(0, 0, POSTER_W, POSTER_H), theme::CAPTION);
                    poster->setFocusScale(1.04f);
                    cell->add(poster);

                    auto *pill = new StatusPill(120, 26);
                    pill->setPosition(POSTER_W - 128, 8);
                    cell->add(pill);

                    rail.cells.push_back(cell);
                    rail.posters.push_back(poster);
                    rail.pills.push_back(pill);
                }
            }

            screens::bottomFade(this);
            empty = new ui::EmptyState(FloatRect(theme::SAFE_X, 320, theme::CONTENT_W, 420));
            add(empty);

            spinner = new ui::Spinner(40);
            spinner->setPosition(theme::SAFE_X, 340);
            add(spinner);

            screens::hintBar(this, {{A::Confirm, tr("seerr.hint.details")},
                                    {A::Search, tr("seerr.search.title")},
                                    {A::Options, tr("seerr.heading.discover")},
                                    {A::ToggleSeerr, tr("seerr.hint.toggle_mode")},
                                    {A::Back, tr("common.back")}});

            reload();
        }

        ~SeerrHomeScreen() override {
            moviesToken.cancel();
            tvToken.cancel();
        }

        const char *name() const override { return "seerr-home"; }

        int topSection() const override { return (int) screens::Section::Home; }

        int navSection() const override { return (int) screens::Section::Home; }

        bool animating() const override { return loadingMovies || loadingTv || moving(); }

        void onEnter() override { requestImages(); }

        void onResume() override {
            requestImages();
            if (needsRefresh && app.seerr().configured() && !loadingMovies && !loadingTv) {
                needsRefresh = false;
                reload();
            }
        }

        void onPause() override { app.images().want(std::vector<ImageRequest>()); }

        void tick(double now) override {
            if (imageGen != app.images().generation()) {
                imageGen = app.images().generation();
                place();
                redraw();
            }
            if (moving()) {
                const double dt = lastTick > 0 ? now - lastTick : 0.016;
                across.step((float) rails[focusRow].first, dt);
                down.step(focusRow == 0 ? 0.0f : ROW_SCROLL_Y, dt);
                place();
                redraw();
            }
            lastTick = now;
            if ((loadingMovies || loadingTv) && spinner->tick(now)) {
                redraw();
            }
        }

        void handleInput(const InputEvent &e) override {
            if ((e.button == PadButton::Circle || e.button == PadButton::L3) && !e.repeat) {
                app.pop();
                return;
            }
            if (e.button == PadButton::Square && !e.repeat) {
                app.push(screens::makeSeerrSearch(app));
                return;
            }
            if ((e.button == PadButton::Options || e.button == PadButton::Triangle) && !e.repeat) {
                app.push(screens::makeSeerrBrowse(app, screens::SeerrBrowseMode::Discover));
                return;
            }
            if (!app.seerr().configured()) {
                if (e.button == PadButton::Cross && !e.repeat) {
                    app.push(screens::makeSeerrSettings(app));
                }
                return;
            }

            if ((e.button == PadButton::Up || e.button == PadButton::Down) && !e.repeat) {
                const int nextRow = e.button == PadButton::Up ? 0 : 1;
                if (nextRow != focusRow && !rails[nextRow].items.empty()) {
                    focusRow = nextRow;
                    Rail &r = rails[focusRow];
                    r.focus = std::max(0, std::min(r.focus, (int) r.items.size() - 1));
                    r.first = scroll::firstVisible(r.focus, r.first, VISIBLE_COLS, (int) r.items.size(), 1);
                    across.snap((float) r.first);
                    refresh();
                }
                return;
            }

            Rail &active = rails[focusRow];
            if (active.items.empty()) {
                return;
            }
            if (e.button == PadButton::Left || e.button == PadButton::Right) {
                const int delta = e.button == PadButton::Left ? -1 : 1;
                const int next = std::max(0, std::min((int) active.items.size() - 1, active.focus + delta));
                if (next != active.focus) {
                    active.focus = next;
                    active.first = scroll::firstVisible(active.focus, active.first, VISIBLE_COLS,
                                                        (int) active.items.size(), 1);
                    refresh();
                }
                return;
            }

            if (e.button == PadButton::Cross && !e.repeat) {
                const seerr::MediaItem &it = active.items[(size_t) active.focus];
                needsRefresh = true;
                app.push(screens::makeSeerrDetail(app, it.id, it.type == seerr::MediaType::Tv,
                                                  it.title, it.posterPath, (int) it.mediaInfo.status));
            }
        }

    private:
        static constexpr float POSTER_W = 216.0f;
        static constexpr float POSTER_H = 324.0f;
        static constexpr float GAP = 24.0f;
        static constexpr float POSTER_TOP = 38.0f;
        static constexpr float ROW_PITCH = 380.0f;
        static constexpr float ROW_SCROLL_Y = 90.0f;
        static constexpr float PANEL_Y = 296.0f;
        static constexpr float PANEL_H = 674.0f;
        static constexpr float PANEL_BLEED = 16.0f;
        static constexpr int VISIBLE_COLS = 7;
        static constexpr int SLOTS = 9;

        struct Rail {
            const char *headingKey = "";
            RectangleShape *root = nullptr;
            ui::Label *heading = nullptr;
            std::vector<RectangleShape *> cells;
            std::vector<ui::PosterView *> posters;
            std::vector<StatusPill *> pills;
            std::vector<seerr::MediaItem> items;
            int focus = 0;
            int first = 0;
        };

        bool moving() const {
            return std::abs(across.pos - (float) rails[focusRow].first) > 0.005f
                   || std::abs(down.pos - (focusRow == 0 ? 0.0f : ROW_SCROLL_Y)) > 0.25f;
        }

        void reload() {
            moviesToken.cancel();
            tvToken.cancel();
            if (!app.seerr().configured()) {
                loadingMovies = false;
                loadingTv = false;
                spinner->setVisibility(Visibility::Hidden);
                panel->setVisibility(Visibility::Hidden);
                empty->set(tr("seerr.unconfigured.title"), tr("seerr.unconfigured.body"));
                empty->setVisibility(Visibility::Visible);
                title->setText(tr("seerr.tab.request"));
                meta->setText("");
                redraw();
                return;
            }
            empty->setVisibility(Visibility::Hidden);
            panel->setVisibility(Visibility::Visible);
            loadingMovies = true;
            loadingTv = true;
            spinner->setVisibility(Visibility::Visible);

            moviesToken = app.seerr().discoverTrending(1, "movie", "week",   // i18n-exempt: API enum
                                                       guardedArgs([this](bool ok, const seerr::PagedMedia &res,
                                                                          const std::string &err) {
                loadingMovies = false;
                if (ok) {
                    rails[0].items = res.results;
                    rails[0].focus = 0;
                    rails[0].first = 0;
                } else if (rails[0].items.empty()) {
                    moviesErr = err;
                }
                onFetchDone();
            }));

            tvToken = app.seerr().discoverTrending(1, "tv", "week",   // i18n-exempt: API enum
                                                   guardedArgs([this](bool ok, const seerr::PagedMedia &res,
                                                                      const std::string &err) {
                loadingTv = false;
                if (ok) {
                    rails[1].items = res.results;
                    rails[1].focus = 0;
                    rails[1].first = 0;
                } else if (rails[1].items.empty()) {
                    tvErr = err;
                }
                onFetchDone();
            }));
        }

        void onFetchDone() {
            if (!loadingMovies && !loadingTv) {
                spinner->setVisibility(Visibility::Hidden);
            }
            if (rails[focusRow].items.empty() && !rails[1 - focusRow].items.empty()) {
                focusRow = 1 - focusRow;
            }
            const bool any = !rails[0].items.empty() || !rails[1].items.empty();
            if (!loadingMovies && !loadingTv && !any) {
                panel->setVisibility(Visibility::Hidden);
                const std::string &err = !moviesErr.empty() ? moviesErr : tvErr;
                if (!err.empty()) {
                    empty->set(tr("seerr.error.title"), err);
                } else {
                    empty->set(tr("seerr.empty.title"), tr("seerr.empty.body"));
                }
                empty->setVisibility(Visibility::Visible);
            } else {
                empty->setVisibility(Visibility::Hidden);
                panel->setVisibility(Visibility::Visible);
            }
            across.snap((float) rails[focusRow].first);
            down.snap(focusRow == 0 ? 0.0f : ROW_SCROLL_Y);
            refresh();
        }

        void refresh() {
            const Rail &r = rails[focusRow];
            if (!r.items.empty() && r.focus >= 0 && r.focus < (int) r.items.size()) {
                const auto &it = r.items[(size_t) r.focus];
                title->setText(it.title);
                std::string m = it.year > 0 ? std::to_string(it.year) : "";
                if (it.rating > 0) {
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "%.1f", it.rating);
                    m += (m.empty() ? "" : "  ·  ") + std::string("★ ") + buf;
                }
                m += (m.empty() ? "" : "  ·  ") + statusLabel(it.mediaInfo.status);
                meta->setText(m);
            } else {
                title->setText(tr("seerr.tab.request"));
                meta->setText("");
            }
            place();
            requestImages();
            redraw();
        }

        void place() {
            for (int r = 0; r < 2; r++) {
                Rail &rail = rails[r];
                const bool current = (r == focusRow);
                rail.root->setPosition(0, (float) r * ROW_PITCH - down.pos);
                rail.heading->setColor(current ? theme::textStrong() : theme::textMuted());
                if (rail.items.empty()) {
                    for (auto *c: rail.cells) {
                        c->setVisibility(Visibility::Hidden);
                    }
                    continue;
                }
                const float pos = current ? across.pos : (float) rail.first;
                const int start = (int) std::floor(pos);
                for (int s = 0; s < SLOTS; s++) {
                    const int idx = start + s;
                    const bool visible = idx >= 0 && idx < (int) rail.items.size();
                    rail.cells[s]->setVisibility(visible ? Visibility::Visible : Visibility::Hidden);
                    if (!visible) {
                        continue;
                    }
                    rail.cells[s]->setPosition(PANEL_BLEED + ((float) idx - pos) * (POSTER_W + GAP), POSTER_TOP);
                    const auto &it = rail.items[(size_t) idx];
                    std::shared_ptr<Texture> tex;
                    Vector2i sz;
                    if (!it.posterPath.empty()) {
                        const std::string u = app.seerr().imageUrl(it.posterPath);
                        if (auto set = app.images().get(ImageKind::Poster, u)) {
                            tex = set->at(0).texture;
                            sz = set->at(0).size;
                        }
                    }
                    rail.posters[s]->set(it.title, tex, sz);
                    rail.posters[s]->setDimmed(!current);
                    rail.posters[s]->setFocused(current && idx == rail.focus);
                    rail.pills[s]->setStatus(it.mediaInfo.status);
                }
            }
        }

        void requestImages() {
            std::vector<ImageRequest> reqs;
            for (int r = 0; r < 2; r++) {
                const Rail &rail = rails[r];
                const int end = std::min((int) rail.items.size(), rail.first + SLOTS);
                for (int i = std::max(0, rail.first - 1); i < end; i++) {
                    const auto &it = rail.items[(size_t) i];
                    if (!it.posterPath.empty()) {
                        reqs.push_back({ImageKind::Poster, app.seerr().imageUrl(it.posterPath)});
                    }
                }
            }
            app.images().want(reqs);
        }

        ui::Chip *chipLibrary = nullptr;
        ui::Chip *chipSeerr = nullptr;
        ui::Label *title = nullptr;
        ui::Label *meta = nullptr;
        ui::ClipPanel *panel = nullptr;
        ui::EmptyState *empty = nullptr;
        ui::Spinner *spinner = nullptr;
        Rail rails[2];
        int focusRow = 0;
        scroll::Smooth across;
        scroll::Smooth down;
        double lastTick = 0.0;
        bool loadingMovies = false;
        bool loadingTv = false;
        bool needsRefresh = false;
        std::string moviesErr;
        std::string tvErr;
        unsigned imageGen = 0;
        CancelToken moviesToken;
        CancelToken tvToken;
    };

    // ------------------------------------------------------------------ Seerr Browse / Discover / Filter Screen
    class SeerrBrowseScreen final : public Screen {
    public:
        SeerrBrowseScreen(App &a, screens::SeerrBrowseMode m) : Screen(a), mode(m) {
            ui::background(this);
            const screens::Section sec = mode == screens::SeerrBrowseMode::Movies ? screens::Section::Movies
                                         : mode == screens::SeerrBrowseMode::Series ? screens::Section::Series
                                         : screens::Section::Discover;
            screens::breadcrumb(this, sec);

            // Top sub-tab bar matching approved mockups (Library | Request (Seerr) + Requests + Filter + Sort)
            float x = theme::SAFE_X - ui::Chip::PAD;
            chipLibrary = new ui::Chip(tr("seerr.tab.library"), x, 152, 0, 48);
            chipLibrary->setState(false, false);
            add(chipLibrary);
            x += chipLibrary->width() + 12;
            chipSeerr = new ui::Chip(tr("seerr.tab.request"), x, 152, 0, 48);
            chipSeerr->setState(true, false);
            add(chipSeerr);
            chipFilter = new ui::Chip(tr("seerr.filter.button"), 0, 152, 0, 48);
            chipFilter->setState(false, false);
            add(chipFilter);
            chipSort = new ui::Chip(tr("seerr.sort.button"), 0, 152, 0, 48);
            chipSort->setState(false, false);
            add(chipSort);
            layoutTopChips();

            title = ui::label(this, "", theme::HEADING, theme::SAFE_X, 214, ui::Weight::SemiBold, theme::textStrong());
            title->setMaxWidth(theme::CONTENT_W - 220);
            meta = ui::label(this, "", theme::LABEL, theme::SAFE_X, 258, ui::Weight::Regular, theme::textSecondary());
            meta->setMaxWidth(theme::CONTENT_W - 220);

            pageLabel = ui::label(this, "", theme::LABEL, 0, 224, ui::Weight::Regular, theme::textMuted());
            pageLabel->setAlign(ui::Align::Right, layout::SAFE_RIGHT);
            pageLabel->setMaxWidth(240);

            grid = new ui::GridView(FloatRect(theme::SAFE_X, 304, theme::CONTENT_W, 648), 198, 297, 7, 2, &adapter, 1);
            add(grid);

            empty = new ui::EmptyState(FloatRect(theme::SAFE_X, 320, theme::CONTENT_W, 420));
            add(empty);

            spinner = new ui::Spinner(40);
            spinner->setPosition(theme::SAFE_X, 340);
            add(spinner);

            screens::bottomFade(this);
            screens::hintBar(this, {{A::Confirm, tr("seerr.hint.details")},
                                    {A::Options, tr("seerr.hint.filter")},
                                    {A::ToggleSeerr, tr("seerr.hint.toggle_mode")},
                                    {A::Page, tr("seerr.hint.page")},
                                    {A::Back, tr("common.back")}});

            if (mode != screens::SeerrBrowseMode::Discover) {
                filter.sortBy = "popularity.desc";
            }
            loadGenres();
            loadPage(1);
        }

        ~SeerrBrowseScreen() override {
            token.cancel();
            genreToken.cancel();
        }

        const char *name() const override { return "seerr-browse"; }

        int topSection() const override {
            return (int) (mode == screens::SeerrBrowseMode::Movies ? screens::Section::Movies
                        : mode == screens::SeerrBrowseMode::Series ? screens::Section::Series
                        : screens::Section::Discover);
        }

        int navSection() const override { return topSection(); }

        bool animating() const override { return loading || pendingPage > 0; }

        void onEnter() override { requestImages(); }

        void onResume() override {
            requestImages();
            if (needsRefresh && app.seerr().configured() && !loading) {
                needsRefresh = false;
                loadPage(data.page > 0 ? data.page : 1);
            }
        }

        void onPause() override { app.images().want(std::vector<ImageRequest>()); }

        void tick(double now) override {
            if (pendingPage > 0 && clockx::monotonic() >= pageDebounceAt) {
                const int target = pendingPage;
                pendingPage = 0;
                if (!loading || target != loadingPage) {
                    loadPage(target);
                }
            }
            if (imageGen != app.images().generation()) {
                imageGen = app.images().generation();
                grid->reload();
                redraw();
            }
            if (loading && spinner->tick(now)) {
                redraw();
            }
        }

        void handleInput(const InputEvent &e) override {
            if (e.button == PadButton::Circle && !e.repeat) {
                app.pop();
                return;
            }
            if (e.button == PadButton::L3 && !e.repeat) {
                app.pop();
                return;
            }
            if ((e.button == PadButton::L2 || e.button == PadButton::R2) && !e.repeat) {
                const int base = pendingPage > 0 ? pendingPage : (data.page > 0 ? data.page : 1);
                const int maxPage = std::max(1, std::min(data.totalPages, 500));
                const int delta = e.button == PadButton::L2 ? -1 : 1;
                const int target = std::max(1, std::min(maxPage, base + delta));
                if (target != base) {
                    pendingPage = target;
                    pageDebounceAt = clockx::monotonic() + 0.18;
                    pageLabel->setText(data.totalPages > 0
                                       ? std::to_string(target) + " / " + std::to_string(maxPage)
                                       : "");
                    redraw();
                }
                return;
            }
            if ((e.button == PadButton::Triangle || e.button == PadButton::Options) && !e.repeat) {
                openFilterMenu();
                return;
            }
            if (e.button == PadButton::Square && !e.repeat) {
                app.push(screens::makeSeerrSearch(app));
                return;
            }
            if (data.results.empty()) {
                if (e.button == PadButton::Cross && !e.repeat && !app.seerr().configured()) {
                    app.push(screens::makeSeerrSettings(app));
                }
                return;
            }
            int dx = e.button == PadButton::Left ? -1 : e.button == PadButton::Right ? 1 : 0;
            int dy = e.button == PadButton::Up ? -1 : e.button == PadButton::Down ? 1 : 0;
            if ((dx != 0 || dy != 0) && grid->navigate(dx, dy)) {
                if (!loading && data.page < std::min(data.totalPages, 500)
                    && grid->selected() >= (int) data.results.size() - 7) {
                    loadPage(data.page + 1, true);
                }
                refreshHeader();
                requestImages();
                redraw();
                return;
            }
            if (e.button == PadButton::Cross && !e.repeat) {
                const int idx = grid->selected();
                if (idx >= 0 && idx < (int) data.results.size()) {
                    const seerr::MediaItem &it = data.results[(size_t) idx];
                    needsRefresh = true;
                    app.push(screens::makeSeerrDetail(app, it.id, it.type == seerr::MediaType::Tv,
                                                      it.title, it.posterPath, (int) it.mediaInfo.status));
                }
            }
        }

    private:
        struct Tile {
            RectangleShape *root = nullptr;
            ui::PosterView *poster = nullptr;
            StatusPill *pill = nullptr;
            StatusPill *typeBadge = nullptr;
        };

        struct Adapter final : ui::GridView::Adapter {
            explicit Adapter(SeerrBrowseScreen *s) : screen(s) {}

            int count() override { return (int) screen->data.results.size(); }

            C2DObject *createCell(float w, float h) override {
                Tile t;
                t.root = new RectangleShape(FloatRect(0, 0, w, h));
                t.root->setFillColor(theme::none());
                t.poster = new ui::PosterView(FloatRect(0, 0, w, h), theme::CAPTION);
                t.root->add(t.poster);
                t.typeBadge = new StatusPill(64, 24);
                t.typeBadge->setPosition(8, 8);
                t.typeBadge->setVisibility(Visibility::Hidden);
                t.root->add(t.typeBadge);
                t.pill = new StatusPill(120, 26);
                t.pill->setPosition(w - 128, 8);
                t.root->add(t.pill);
                tiles.push_back(t);
                return t.root;
            }

            void bindCell(C2DObject *obj, int index, bool focused) override {
                for (auto &t: tiles) {
                    if (t.root != obj) {
                        continue;
                    }
                    const auto &it = screen->data.results[(size_t) index];
                    std::shared_ptr<Texture> tex;
                    Vector2i sz;
                    if (!it.posterPath.empty()) {
                        std::string u = screen->app.seerr().imageUrl(it.posterPath);
                        if (auto set = screen->app.images().get(ImageKind::Poster, u)) {
                            tex = set->at(0).texture;
                            sz = set->at(0).size;
                        }
                    }
                    t.poster->set(it.title, tex, sz);
                    t.poster->setFocused(focused);
                    t.pill->setStatus(it.mediaInfo.status);
                    if (screen->mode == screens::SeerrBrowseMode::Discover) {
                        t.typeBadge->setVisibility(Visibility::Visible);
                        t.typeBadge->setTextRaw(it.type == seerr::MediaType::Tv ? tr("seerr.badge.tv")
                                                                                : tr("seerr.badge.movie"),
                                                theme::surfaceElevated(), theme::textPrimary());
                    } else {
                        t.typeBadge->setVisibility(Visibility::Hidden);
                    }
                }
            }

            SeerrBrowseScreen *screen;
            std::vector<Tile> tiles;
        };

        void loadGenres() {
            if (!app.seerr().configured()) {
                return;
            }
            const bool tv = mode == screens::SeerrBrowseMode::Series;
            genreToken.cancel();
            genreToken = app.seerr().genres(tv, guardedArgs([this](bool ok, const std::vector<seerr::Genre> &g,
                                                                   const std::string &) {
                if (ok) {
                    genres = g;
                }
            }));
        }

        void loadPage(int page, bool append = false) {
            page = std::max(1, std::min(page, 500));
            if (loading && page == loadingPage) {
                return;
            }
            pendingPage = 0;
            if (!app.seerr().configured()) {
                loading = false;
                loadingMore = false;
                loadingPage = 0;
                spinner->setVisibility(Visibility::Hidden);
                grid->setVisibility(Visibility::Hidden);
                empty->set(tr("seerr.unconfigured.title"), tr("seerr.unconfigured.body"));
                empty->setVisibility(Visibility::Visible);
                refreshHeader();
                redraw();
                return;
            }
            loading = true;
            loadingMore = append;
            loadingPage = page;
            if (!append) {
                empty->setVisibility(Visibility::Hidden);
                spinner->setVisibility(Visibility::Visible);
            } else {
                refreshHeader();
                redraw();
            }
            filter.page = page;
            auto cb = guardedArgs([this, append](bool ok, const seerr::PagedMedia &res, const std::string &err) {
                loading = false;
                loadingMore = false;
                loadingPage = 0;
                spinner->setVisibility(Visibility::Hidden);
                if (!ok) {
                    if (append) {
                        refreshHeader();
                        redraw();
                        return;
                    }
                    grid->setVisibility(Visibility::Hidden);
                    empty->set(tr("seerr.error.title"), err);
                    empty->setVisibility(Visibility::Visible);
                    redraw();
                    return;
                }
                if (append) {
                    std::set<std::pair<int, int64_t>> seen;
                    for (const auto &existing: data.results) {
                        seen.insert({(int) existing.type, existing.id});
                    }
                    for (const auto &item: res.results) {
                        if (seen.insert({(int) item.type, item.id}).second) {
                            data.results.push_back(item);
                        }
                    }
                    data.page = res.page;
                    data.totalPages = res.totalPages;
                    data.totalResults = res.totalResults;
                } else {
                    data = res;
                    grid->setSelected(0);
                }
                grid->setVisibility(data.results.empty() ? Visibility::Hidden : Visibility::Visible);
                if (data.results.empty()) {
                    empty->set(tr("seerr.empty.title"), tr("seerr.empty.body"));
                    empty->setVisibility(Visibility::Visible);
                }
                grid->reload();
                refreshHeader();
                requestImages();
                redraw();
            });
            const bool hasFilter = !filter.genre.empty() || filter.voteAverageGte > 0.0 || !filter.sortBy.empty();
            token.cancel();
            if (mode == screens::SeerrBrowseMode::Movies) {
                token = app.seerr().discoverMovies(filter, cb);
            } else if (mode == screens::SeerrBrowseMode::Series) {
                token = app.seerr().discoverTv(filter, cb);
            } else if (hasFilter) {
                token = app.seerr().discoverMovies(filter, cb);
            } else {
                token = app.seerr().discoverTrending(page, "all", "week", cb);   // i18n-exempt: API enum
            }
        }

        void openFilterMenu() {
            std::vector<std::string> opts = {
                    tr("seerr.filter.sort_popular"),
                    tr("seerr.filter.sort_rating"),
                    tr("seerr.filter.sort_newest"),
                    tr("seerr.filter.genre"),
                    tr("seerr.filter.min_rating"),
                    tr("seerr.filter.clear"),
                    tr("seerr.requests.title"),
                    tr("seerr.search.title")
            };
            app.push(screens::makeMenu(app, tr("seerr.filter.title"), opts, -1,
                                       whileAlive([this](int choice) {
                                           if (choice == 0) {
                                               filter.sortBy = "popularity.desc";
                                               loadPage(1);
                                           } else if (choice == 1) {
                                               filter.sortBy = "vote_average.desc";
                                               loadPage(1);
                                           } else if (choice == 2) {
                                               filter.sortBy = mode == screens::SeerrBrowseMode::Series
                                                               ? "first_air_date.desc" : "primary_release_date.desc";
                                               loadPage(1);
                                           } else if (choice == 3) {
                                               pickGenre();
                                           } else if (choice == 4) {
                                               pickMinRating();
                                           } else if (choice == 5) {
                                               filter = seerr::DiscoverFilter();
                                               loadPage(1);
                                           } else if (choice == 6) {
                                               app.push(screens::makeSeerrRequests(app));
                                           } else if (choice == 7) {
                                               app.push(screens::makeSeerrSearch(app));
                                           }
                                       })));
        }

        void pickGenre() {
            std::vector<std::string> names = {tr("seerr.filter.any")};
            for (const auto &g: genres) {
                names.push_back(g.name);
            }
            app.push(screens::makeChoicePicker(app, tr("seerr.filter.genre"), names, 0,
                                               whileAlive([this](int idx) {
                                                   if (idx < 0 || idx > (int) genres.size()) return;
                                                   filter.genre = idx == 0 ? "" : std::to_string(genres[(size_t) (idx - 1)].id);
                                                   loadPage(1);
                                               })));
        }

        void pickMinRating() {
            const std::vector<std::string> names = {tr("seerr.filter.any"), "6.0+", "7.0+", "8.0+"};
            const double vals[] = {0.0, 6.0, 7.0, 8.0};
            app.push(screens::makeChoicePicker(app, tr("seerr.filter.min_rating"), names, 0,
                                               whileAlive([this, vals](int idx) {
                                                   if (idx < 0 || idx >= 4) return;
                                                   filter.voteAverageGte = vals[idx];
                                                   loadPage(1);
                                               })));
        }

        void layoutTopChips() {
            float rx = layout::SAFE_RIGHT;
            rx -= chipSort->width();
            chipSort->setPosition(rx, 152);
            rx -= 12 + chipFilter->width();
            chipFilter->setPosition(rx, 152);
        }

        void refreshHeader() {
            const int idx = grid->selected();
            if (!data.results.empty() && idx >= 0 && idx < (int) data.results.size()) {
                const auto &it = data.results[(size_t) idx];
                title->setText(it.title);
                std::string m = it.year > 0 ? std::to_string(it.year) : "";
                if (it.rating > 0) {
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "%.1f", it.rating);
                    m += (m.empty() ? "" : "  ·  ") + std::string("★ ") + buf;
                }
                m += (m.empty() ? "" : "  ·  ") + statusLabel(it.mediaInfo.status);
                meta->setText(m);
            } else {
                title->setText(mode == screens::SeerrBrowseMode::Movies ? tr("seerr.heading.movies")
                               : mode == screens::SeerrBrowseMode::Series ? tr("seerr.heading.series")
                               : tr("seerr.heading.discover"));
                meta->setText(tr("seerr.tab.request"));
            }
            const int shownPage = pendingPage > 0 ? pendingPage : data.page;
            const int shownTotal = std::max(1, std::min(data.totalPages, 500));
            if (loadingMore) {
                pageLabel->setText(tr("seerr.browse.loading_more"));
            } else {
                pageLabel->setText(data.totalPages > 0 ? std::to_string(shownPage) + " / " + std::to_string(shownTotal)
                                                       : "");
            }
            chipSort->setText(filter.sortBy == "vote_average.desc" ? tr("seerr.filter.sort_rating")
                              : filter.sortBy.find("date") != std::string::npos ? tr("seerr.filter.sort_newest")   // i18n-exempt: API key
                              : mode == screens::SeerrBrowseMode::Discover ? tr("seerr.sort.trending")
                              : tr("seerr.filter.sort_popular"));
            layoutTopChips();
        }

        void requestImages() {
            std::vector<ImageRequest> reqs;
            for (const auto &it: data.results) {
                if (!it.posterPath.empty()) {
                    reqs.push_back({ImageKind::Poster, app.seerr().imageUrl(it.posterPath)});
                }
            }
            app.images().want(reqs);
        }

        screens::SeerrBrowseMode mode;
        seerr::DiscoverFilter filter;
        seerr::PagedMedia data;
        std::vector<seerr::Genre> genres;
        Adapter adapter{this};
        ui::Chip *chipLibrary = nullptr;
        ui::Chip *chipSeerr = nullptr;
        ui::Chip *chipFilter = nullptr;
        ui::Chip *chipSort = nullptr;
        ui::Label *title = nullptr;
        ui::Label *meta = nullptr;
        ui::Label *pageLabel = nullptr;
        ui::GridView *grid = nullptr;
        ui::EmptyState *empty = nullptr;
        ui::Spinner *spinner = nullptr;
        bool loading = false;
        bool loadingMore = false;
        bool needsRefresh = false;
        int loadingPage = 0;
        int pendingPage = 0;
        double pageDebounceAt = 0.0;
        unsigned imageGen = 0;
        CancelToken token;
        CancelToken genreToken;
    };

    // ------------------------------------------------------------------ Dedicated Seerr Detail Screen
    class SeerrDetailScreen final : public Screen {
    public:
        SeerrDetailScreen(App &a, int64_t id, bool tv, std::string t, std::string poster, int st)
                : Screen(a), tmdbId(id), isTv(tv), itemTitle(std::move(t)), posterPath(std::move(poster)),
                  mediaStatus(seerr::mediaStatusFromInt(st)) {
            ui::background(this);
            screens::breadcrumb(this, isTv ? screens::Section::Series : screens::Section::Movies);

            posterView = new ui::PosterView(FloatRect(theme::SAFE_X, 196, 340, 510), theme::BODY);
            add(posterView);

            const float tx = 494;
            pill = new StatusPill(240, 34);
            pill->setPosition(tx, 200);
            add(pill);

            titleLabel = ui::label(this, itemTitle, theme::DETAIL_TITLE - 12, tx, 250, ui::Weight::SemiBold,
                                   theme::textStrong());
            titleLabel->setMaxWidth(1330);
            titleLabel->setMaxLines(2);

            metaLabel = ui::label(this, "", theme::LABEL, tx, 344, ui::Weight::Regular, theme::textSecondary());
            metaLabel->setMaxWidth(1330);

            overviewLabel = ui::label(this, "", theme::BODY - 2, tx, 392, ui::Weight::Regular, theme::textPrimary());
            overviewLabel->setMaxWidth(1330);
            overviewLabel->setMaxLines(3);

            seasonHint = ui::label(this, tr("seerr.detail.seasons"), theme::CAPTION, tx, 516, ui::Weight::SemiBold,
                                   theme::textMuted());
            seasonHint->setVisibility(Visibility::Hidden);

            for (int i = 0; i < 4; i++) {
                buttons[i] = new ui::Button("", FloatRect(0, 0, 260, 62), i == 0);
                add(buttons[i]);
            }

            screens::hintBar(this, {{A::Confirm, tr("common.select")},
                                    {A::Tabs, tr("seerr.detail.toggle_seasons")},
                                    {A::Back, tr("common.back")}});
            if (app.session().profile.hasVod()) {
                if (isTv) {
                    app.vod().openSeries(app.session().profile);
                } else {
                    app.vod().openMovies(app.session().profile);
                }
            }
            loadDetails();
            refresh();
        }

        ~SeerrDetailScreen() override {
            token.cancel();
            reqToken.cancel();
        }

        const char *name() const override { return "seerr-detail"; }

        void tick(double) override {
            if (imageGen != app.images().generation()) {
                imageGen = app.images().generation();
                bindPoster();
                redraw();
            }
        }

        void handleInput(const InputEvent &e) override {
            if (e.button == PadButton::Circle && !e.repeat) {
                app.pop();
                return;
            }
            if ((e.button == PadButton::L1 || e.button == PadButton::R1) && isTv
                && app.seerr().publicSettings().partialRequestsEnabled && !seasons.empty() && !e.repeat) {
                pickSeasons();
                return;
            }
            if (e.button == PadButton::Left || e.button == PadButton::Right) {
                const int d = e.button == PadButton::Right ? 1 : -1;
                focus = std::max(0, std::min(buttonCount - 1, focus + d));
                refresh();
                return;
            }
            if (e.button == PadButton::Cross && !e.repeat && focus < buttonCount) {
                runAction(actions[focus]);
            }
        }

    private:
        enum BtnAct {
            ActRequest,
            ActWatch,
            ActReportIssue,
            ActRequestsList
        };

        void loadDetails() {
            bindPoster();
            if (!app.seerr().configured()) {
                return;
            }
            if (isTv) {
                token.cancel();
                token = app.seerr().tvDetails(tmdbId, guardedArgs([this](bool ok, const seerr::TvDetails &d,
                                                                         const std::string &) {
                    if (!ok) return;
                    itemTitle = d.item.title.empty() ? itemTitle : d.item.title;
                    year = d.item.year;
                    rating = d.item.rating;
                    overview = d.item.overview;
                    posterPath = d.item.posterPath.empty() ? posterPath : d.item.posterPath;
                    mediaStatus = d.item.mediaInfo.status;
                    mediaDbId = d.item.mediaInfo.id;
                    seasons = d.seasons;
                    selectedSeasons.clear();
                    for (const auto &s: seasons) {
                        if (s.seasonNumber > 0) {
                            selectedSeasons.insert(s.seasonNumber);
                        }
                    }
                    bindPoster();
                    refresh();
                }));
            } else {
                token.cancel();
                token = app.seerr().movieDetails(tmdbId, guardedArgs([this](bool ok, const seerr::MovieDetails &d,
                                                                            const std::string &) {
                    if (!ok) return;
                    itemTitle = d.item.title.empty() ? itemTitle : d.item.title;
                    year = d.item.year;
                    rating = d.item.rating;
                    overview = d.item.overview;
                    posterPath = d.item.posterPath.empty() ? posterPath : d.item.posterPath;
                    mediaStatus = d.item.mediaInfo.status;
                    mediaDbId = d.item.mediaInfo.id;
                    bindPoster();
                    refresh();
                }));
            }
        }

        void bindPoster() {
            if (posterPath.empty()) {
                posterView->set(itemTitle, nullptr, {0, 0});
                return;
            }
            std::string u = app.seerr().imageUrl(posterPath, "w500", 640);
            app.images().want({{ImageKind::PosterLarge, u}});
            if (auto set = app.images().get(ImageKind::PosterLarge, u)) {
                posterView->set(itemTitle, set->at(0).texture, set->at(0).size);
            } else {
                posterView->set(itemTitle, nullptr, {0, 0});
            }
        }

        void pickSeasons() {
            std::vector<std::string> opts;
            for (const auto &s: seasons) {
                if (s.seasonNumber <= 0) continue;
                bool on = selectedSeasons.count(s.seasonNumber) > 0;
                opts.push_back((on ? "[x] " : "[ ] ") + (s.name.empty() ? tr("seerr.detail.season_num", {std::to_string(s.seasonNumber)}) : s.name));
            }
            if (opts.empty()) return;
            app.push(screens::makeMenu(app, tr("seerr.detail.seasons"), opts, -1,
                                       whileAlive([this](int idx) {
                                           int k = 0;
                                           for (const auto &s: seasons) {
                                               if (s.seasonNumber <= 0) continue;
                                               if (k == idx) {
                                                   if (selectedSeasons.count(s.seasonNumber)) {
                                                       selectedSeasons.erase(s.seasonNumber);
                                                   } else {
                                                       selectedSeasons.insert(s.seasonNumber);
                                                   }
                                                   refresh();
                                                   return;
                                               }
                                               k++;
                                           }
                                       })));
        }

        void runAction(BtnAct act) {
            if (act == ActRequest) {
                seerr::CreateRequestBody req;
                req.mediaType = isTv ? seerr::MediaType::Tv : seerr::MediaType::Movie;
                req.mediaId = tmdbId;
                if (isTv) {
                    const bool partial = app.seerr().publicSettings().partialRequestsEnabled;
                    if (!partial || selectedSeasons.empty()) {
                        req.allSeasons = true;
                    } else {
                        for (int s: selectedSeasons) {
                            req.seasons.push_back(s);
                        }
                    }
                }
                reqToken.cancel();
                reqToken = app.seerr().createRequest(req, guardedArgs([this](bool ok, const seerr::MediaRequest &,
                                                                             const std::string &err) {
                    app.toast(ok ? tr("seerr.detail.requested") : err, ok ? ToastKind::Success : ToastKind::Error);
                    if (ok) {
                        mediaStatus = seerr::MediaStatus::Pending;
                        refresh();
                    }
                }));
            } else if (act == ActWatch) {
                const int libIdx = findInLibrary(app, itemTitle, year, isTv);
                if (libIdx >= 0) {
                    app.push(isTv ? screens::makeSeriesDetail(app, app.vod().series().items()[(size_t) libIdx])
                                  : screens::makeMovieDetail(app, app.vod().movies().items()[(size_t) libIdx]));
                } else {
                    app.toast(tr("seerr.detail.not_in_active_lib"), ToastKind::Info);
                }
            } else if (act == ActReportIssue) {
                app.push(screens::makeKeyboard(app, tr("seerr.detail.issue_prompt"), "", false,
                                               guardedArgs([this](const std::string &msg) {
                                                   if (msg.empty() || mediaDbId <= 0) return;
                                                   reqToken.cancel();
                                                   reqToken = app.seerr().createIssue(
                                                           4, mediaDbId, msg,
                                                           guardedArgs([this](bool ok, const seerr::Issue &,
                                                                              const std::string &err) {
                                                               app.toast(ok ? tr("seerr.detail.issue_sent") : err,
                                                                         ok ? ToastKind::Success : ToastKind::Error);
                                                           }));
                                               })));
            } else if (act == ActRequestsList) {
                app.push(screens::makeSeerrRequests(app));
            }
        }

        void refresh() {
            pill->setStatus(mediaStatus);
            titleLabel->setText(itemTitle);
            std::string m = year > 0 ? std::to_string(year) : "";
            if (rating > 0) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.1f", rating);
                m += (m.empty() ? "" : "  ·  ") + std::string("★ ") + buf;
            }
            int regularSeasons = 0;
            for (const auto &s: seasons) {
                if (s.seasonNumber > 0) regularSeasons++;
            }
            if (isTv && regularSeasons > 0) {
                m += (m.empty() ? "" : "  ·  ") + std::to_string(regularSeasons) + " " + tr("seerr.detail.seasons");
            }
            metaLabel->setText(m);
            overviewLabel->setText(overview);
            const bool partial = app.seerr().publicSettings().partialRequestsEnabled;
            seasonHint->setVisibility(isTv && partial && regularSeasons > 0 ? Visibility::Visible : Visibility::Hidden);

            buttonCount = 0;
            if (mediaStatus != seerr::MediaStatus::Available) {
                actions[buttonCount] = ActRequest;
                buttons[buttonCount]->setText(isTv && partial && !selectedSeasons.empty()
                                              ? tr("seerr.detail.request_seasons", {std::to_string(selectedSeasons.size())})
                                              : tr("seerr.detail.request"));
                buttonCount++;
            }
            if (mediaStatus == seerr::MediaStatus::Available || mediaStatus == seerr::MediaStatus::PartiallyAvailable) {
                actions[buttonCount] = ActWatch;
                buttons[buttonCount]->setText(tr("seerr.detail.watch_library"));
                buttonCount++;
            }
            if (mediaDbId > 0) {
                actions[buttonCount] = ActReportIssue;
                buttons[buttonCount]->setText(tr("seerr.detail.report_issue"));
                buttonCount++;
            }
            actions[buttonCount] = ActRequestsList;
            buttons[buttonCount]->setText(tr("seerr.requests.title"));
            buttonCount++;

            focus = std::max(0, std::min(buttonCount - 1, focus));
            for (int i = 0; i < 4; i++) {
                buttons[i]->setVisibility(i < buttonCount ? Visibility::Visible : Visibility::Hidden);
                buttons[i]->setFocused(i == focus);
            }
            screens::layoutButtons(buttons, buttonCount, 494, 620, 1330);
            redraw();
        }

        int64_t tmdbId = 0;
        int64_t mediaDbId = 0;
        bool isTv = false;
        std::string itemTitle;
        std::string posterPath;
        std::string overview;
        int year = 0;
        double rating = 0.0;
        seerr::MediaStatus mediaStatus = seerr::MediaStatus::Unknown;
        std::vector<seerr::SeasonInfo> seasons;
        std::set<int> selectedSeasons;
        ui::PosterView *posterView = nullptr;
        StatusPill *pill = nullptr;
        ui::Label *titleLabel = nullptr;
        ui::Label *metaLabel = nullptr;
        ui::Label *overviewLabel = nullptr;
        ui::Label *seasonHint = nullptr;
        ui::Button *buttons[4] = {};
        BtnAct actions[4] = {};
        int buttonCount = 0;
        int focus = 0;
        unsigned imageGen = 0;
        CancelToken token;
        CancelToken reqToken;
    };

    // ------------------------------------------------------------------ Separated Seerr Search Screen
    class SeerrSearchScreen final : public Screen {
    public:
        SeerrSearchScreen(App &a, std::string q) : Screen(a), query(std::move(q)) {
            ui::background(this);
            screens::header(this, tr("seerr.search.title"), tr("seerr.search.subtitle"), screens::Section::Search);

            queryBox = ui::box(this, FloatRect(theme::SAFE_X, 224, theme::CONTENT_W, 66), theme::card(), theme::RADIUS);
            queryBox->setOutlineThickness(theme::FOCUS_RING);
            queryBox->setOutlineColor(theme::accent());
            queryLabel = ui::label(queryBox, "", theme::BODY, 24, 17, ui::Weight::Regular, theme::textStrong());
            queryLabel->setMaxWidth(theme::CONTENT_W - 48);

            list = new ui::ListView(FloatRect(theme::SAFE_X, 314, theme::CONTENT_W, 624), 92, 6, &adapter);
            add(list);

            empty = new ui::EmptyState(FloatRect(theme::SAFE_X, 340, theme::CONTENT_W, 380));
            add(empty);

            screens::hintBar(this, {{A::Confirm, tr("seerr.hint.details")},
                                    {A::Options, tr("seerr.search.edit")},
                                    {A::Back, tr("common.back")}});
            if (!query.empty()) {
                runSearch();
            } else {
                refreshQuery();
                empty->set(tr("seerr.search.prompt_title"), tr("seerr.search.prompt_body"));
            }
        }

        ~SeerrSearchScreen() override { token.cancel(); }

        const char *name() const override { return "seerr-search"; }

        void handleInput(const InputEvent &e) override {
            if (e.button == PadButton::Circle && !e.repeat) {
                app.pop();
                return;
            }
            if ((e.button == PadButton::Triangle || e.button == PadButton::Options) && !e.repeat) {
                editQuery();
                return;
            }
            if (data.results.empty()) {
                if (e.button == PadButton::Cross && !e.repeat) {
                    editQuery();
                }
                return;
            }
            if ((e.button == PadButton::Up || e.button == PadButton::Down)
                && list->moveSelection(e.button == PadButton::Up ? -1 : 1)) {
                redraw();
                return;
            }
            if (e.button == PadButton::Cross && !e.repeat) {
                const int idx = list->selected();
                if (idx >= 0 && idx < (int) data.results.size()) {
                    const auto &it = data.results[(size_t) idx];
                    app.push(screens::makeSeerrDetail(app, it.id, it.type == seerr::MediaType::Tv,
                                                      it.title, it.posterPath, (int) it.mediaInfo.status));
                }
            }
        }

    private:
        struct Row {
            ui::RowFrame *bg = nullptr;
            ui::Label *title = nullptr;
            ui::Label *meta = nullptr;
            StatusPill *pill = nullptr;
        };

        struct Adapter final : ui::ListView::Adapter {
            explicit Adapter(SeerrSearchScreen *s) : screen(s) {}

            int count() override { return (int) screen->data.results.size(); }

            C2DObject *createRow(float w, float h) override {
                Row r;
                r.bg = new ui::RowFrame(w, h, 0);
                r.title = ui::label(r.bg, "", theme::BODY, 24, 16, ui::Weight::SemiBold, theme::textStrong());
                r.title->setMaxWidth(w - 220);
                r.meta = ui::label(r.bg, "", theme::CAPTION, 24, 52, ui::Weight::Regular, theme::textSecondary());
                r.meta->setMaxWidth(w - 220);
                r.pill = new StatusPill(150, 32);
                r.pill->setPosition(w - 178, 30);
                r.bg->add(r.pill);
                rows.push_back(r);
                return r.bg;
            }

            void bindRow(C2DObject *obj, int index, bool selected, bool focused) override {
                for (auto &r: rows) {
                    if (r.bg != obj) continue;
                    const auto &it = screen->data.results[(size_t) index];
                    r.bg->setState(focused, selected);
                    r.title->setText(it.title);
                    std::string m = it.type == seerr::MediaType::Tv ? tr("home.kind_series") : tr("home.kind_movie");
                    if (it.year > 0) m += "  ·  " + std::to_string(it.year);
                    r.meta->setText(m);
                    r.pill->setStatus(it.mediaInfo.status);
                }
            }

            SeerrSearchScreen *screen;
            std::vector<Row> rows;
        };

        void editQuery() {
            app.push(screens::makeKeyboard(app, tr("seerr.search.title"), query, false,
                                           guardedArgs([this](const std::string &q) {
                                               query = q;
                                               runSearch();
                                           })));
        }

        void refreshQuery() {
            queryLabel->setText(query.empty() ? tr("seerr.search.prompt_title") : query);
            queryLabel->setColor(query.empty() ? theme::textMuted() : theme::textStrong());
        }

        void runSearch() {
            refreshQuery();
            if (query.empty()) return;
            empty->setVisibility(Visibility::Hidden);
            token.cancel();
            token = app.seerr().search(query, 1, guardedArgs([this](bool ok, const seerr::PagedMedia &res,
                                                                    const std::string &err) {
                if (!ok) {
                    list->setVisibility(Visibility::Hidden);
                    empty->set(tr("seerr.error.title"), err);
                    empty->setVisibility(Visibility::Visible);
                    redraw();
                    return;
                }
                data = res;
                // Keep movie/TV only for requesting
                data.results.erase(std::remove_if(data.results.begin(), data.results.end(),
                                                  [](const seerr::MediaItem &i) {
                                                      return i.type == seerr::MediaType::Person;
                                                  }),
                                   data.results.end());
                list->setVisibility(data.results.empty() ? Visibility::Hidden : Visibility::Visible);
                list->reload();
                if (data.results.empty()) {
                    empty->set(tr("seerr.empty.title"), tr("seerr.empty.body"));
                    empty->setVisibility(Visibility::Visible);
                }
                redraw();
            }));
        }

        std::string query;
        seerr::PagedMedia data;
        Adapter adapter{this};
        RectangleShape *queryBox = nullptr;
        ui::Label *queryLabel = nullptr;
        ui::ListView *list = nullptr;
        ui::EmptyState *empty = nullptr;
        CancelToken token;
    };

    // ------------------------------------------------------------------ Seerr Requests Management Screen
    class SeerrRequestsScreen final : public Screen {
    public:
        explicit SeerrRequestsScreen(App &a) : Screen(a) {
            ui::background(this);
            screens::breadcrumb(this, screens::Section::Settings);

            cachePath = std::string(APP_DATA_DIR) + "cache/seerr_meta.json";   // i18n-exempt: cache path
            metaCache.load(cachePath);

            float cx = theme::SAFE_X - ui::Chip::PAD;
            const char *chipKeys[3] = {"seerr.requests.all", "seerr.requests.movies", "seerr.requests.tv"};
            for (int i = 0; i < 3; i++) {
                filterChips[i] = new ui::Chip(tr(chipKeys[i]), cx, 152, 0, 48);
                filterChips[i]->setState(i == 0, false);
                add(filterChips[i]);
                cx += filterChips[i]->width() + 12;
            }

            headingLabel = ui::label(this, tr("seerr.requests.title"), theme::LABEL, 0, 162, ui::Weight::SemiBold,
                                     theme::textSecondary());
            headingLabel->setAlign(ui::Align::Right, layout::SAFE_RIGHT);
            headingLabel->setMaxWidth(420);

            title = ui::label(this, "", theme::HEADING, theme::SAFE_X, 214, ui::Weight::SemiBold, theme::textStrong());
            title->setMaxWidth(theme::CONTENT_W - 220);
            meta = ui::label(this, "", theme::LABEL, theme::SAFE_X, 258, ui::Weight::Regular, theme::textSecondary());
            meta->setMaxWidth(theme::CONTENT_W - 220);

            countLabel = ui::label(this, "", theme::LABEL, 0, 224, ui::Weight::Regular, theme::textMuted());
            countLabel->setAlign(ui::Align::Right, layout::SAFE_RIGHT);
            countLabel->setMaxWidth(240);

            grid = new ui::GridView(FloatRect(theme::SAFE_X, 304, theme::CONTENT_W, 648), 198, 297, 7, 2, &adapter, 1);
            add(grid);

            empty = new ui::EmptyState(FloatRect(theme::SAFE_X, 320, theme::CONTENT_W, 420));
            add(empty);

            spinner = new ui::Spinner(40);
            spinner->setPosition(theme::SAFE_X, 340);
            add(spinner);

            screens::bottomFade(this);
            screens::hintBar(this, {{A::Confirm, tr("seerr.requests.actions")},
                                    {A::Page, tr("seerr.requests.filter_hint")},
                                    {A::Back, tr("common.back")}});
            reload();
        }

        ~SeerrRequestsScreen() override {
            token.cancel();
            cancelHydration();
        }

        const char *name() const override { return "seerr-requests"; }

        bool animating() const override { return loading; }

        void onEnter() override { requestImages(); }

        void onResume() override { requestImages(); }

        void onPause() override { app.images().want(std::vector<ImageRequest>()); }

        void tick(double now) override {
            if (imageGen != app.images().generation()) {
                imageGen = app.images().generation();
                grid->reload();
                redraw();
            }
            if (loading && spinner->tick(now)) {
                redraw();
            }
        }

        void handleInput(const InputEvent &e) override {
            if (e.button == PadButton::Circle && !e.repeat) {
                app.pop();
                return;
            }
            if ((e.button == PadButton::L2 || e.button == PadButton::R2) && !e.repeat) {
                const int delta = e.button == PadButton::L2 ? 2 : 1;
                filterMode = (filterMode + delta) % 3;
                for (int i = 0; i < 3; i++) {
                    filterChips[i]->setState(i == filterMode, false);
                }
                applyFilter();
                return;
            }
            if (filtered.empty()) {
                if (e.button == PadButton::Cross && !e.repeat && !app.seerr().configured()) {
                    app.push(screens::makeSeerrSettings(app));
                }
                return;
            }
            int dx = e.button == PadButton::Left ? -1 : e.button == PadButton::Right ? 1 : 0;
            int dy = e.button == PadButton::Up ? -1 : e.button == PadButton::Down ? 1 : 0;
            if ((dx != 0 || dy != 0) && grid->navigate(dx, dy)) {
                refreshHeader();
                requestImages();
                redraw();
                return;
            }
            if (e.button == PadButton::Cross && !e.repeat) {
                const int idx = grid->selected();
                if (idx >= 0 && idx < (int) filtered.size()) {
                    openActions(data.results[(size_t) filtered[(size_t) idx]]);
                }
            }
        }

    private:
        struct Tile {
            RectangleShape *root = nullptr;
            ui::PosterView *poster = nullptr;
            StatusPill *pill = nullptr;
        };

        struct Adapter final : ui::GridView::Adapter {
            explicit Adapter(SeerrRequestsScreen *s) : screen(s) {}

            int count() override { return (int) screen->filtered.size(); }

            C2DObject *createCell(float w, float h) override {
                Tile t;
                t.root = new RectangleShape(FloatRect(0, 0, w, h));
                t.root->setFillColor(theme::none());
                t.poster = new ui::PosterView(FloatRect(0, 0, w, h), theme::CAPTION);
                t.root->add(t.poster);
                t.pill = new StatusPill(120, 26);
                t.pill->setPosition(w - 128, 8);
                t.root->add(t.pill);
                tiles.push_back(t);
                return t.root;
            }

            void bindCell(C2DObject *obj, int index, bool focused) override {
                for (auto &t: tiles) {
                    if (t.root != obj) {
                        continue;
                    }
                    const auto &req = screen->data.results[(size_t) screen->filtered[(size_t) index]];
                    const bool isTv = req.type == seerr::MediaType::Tv;
                    const seerr::CachedMeta *cm = screen->metaCache.find(isTv, req.media.tmdbId);
                    const std::string displayTitle = (cm && !cm->title.empty())
                                                     ? cm->title
                                                     : screen->fallbackTitle(req);
                    std::shared_ptr<Texture> tex;
                    Vector2i sz;
                    if (cm && !cm->posterPath.empty()) {
                        const std::string u = screen->app.seerr().imageUrl(cm->posterPath);
                        if (auto set = screen->app.images().get(ImageKind::Poster, u)) {
                            tex = set->at(0).texture;
                            sz = set->at(0).size;
                        }
                    }
                    t.poster->set(displayTitle, tex, sz);
                    t.poster->setFocused(focused);
                    t.pill->setStatus(req.media.status);
                }
            }

            SeerrRequestsScreen *screen;
            std::vector<Tile> tiles;
        };

        std::string fallbackTitle(const seerr::MediaRequest &req) const {
            const std::string kind = req.type == seerr::MediaType::Tv ? tr("home.kind_series") : tr("home.kind_movie");
            return tr("seerr.requests.tmdb", {kind, std::to_string(req.media.tmdbId)});
        }

        void openActions(const seerr::MediaRequest &req) {
            const bool isTv = req.type == seerr::MediaType::Tv;
            const seerr::CachedMeta *cm = metaCache.find(isTv, req.media.tmdbId);
            const std::string displayTitle = (cm && !cm->title.empty()) ? cm->title : fallbackTitle(req);
            const std::string posterPath = cm ? cm->posterPath : "";

            std::vector<std::string> opts = {
                    tr("seerr.requests.open_detail"),
                    tr("seerr.requests.approve"),
                    tr("seerr.requests.decline"),
                    tr("seerr.requests.delete")
            };
            app.push(screens::makeMenu(app, "#" + std::to_string(req.id) + " · " + displayTitle, opts, -1,
                                       whileAlive([this, req, isTv, displayTitle, posterPath](int c) {
                                           if (c == 0) {
                                               app.push(screens::makeSeerrDetail(app, req.media.tmdbId, isTv,
                                                                                 displayTitle, posterPath,
                                                                                 (int) req.media.status));
                                           } else if (c == 1 || c == 2) {
                                               token.cancel();
                                               token = app.seerr().decideRequest(
                                                       req.id, c == 1,
                                                       guardedArgs([this](bool ok, const seerr::MediaRequest &,
                                                                          const std::string &err) {
                                                           app.toast(ok ? tr("seerr.requests.updated") : err,
                                                                     ok ? ToastKind::Success : ToastKind::Error);
                                                           reload();
                                                       }));
                                           } else if (c == 3) {
                                               token.cancel();
                                               token = app.seerr().deleteRequest(
                                                       req.id,
                                                       guardedArgs([this](bool ok, const std::string &err) {
                                                           app.toast(ok ? tr("seerr.requests.deleted") : err,
                                                                     ok ? ToastKind::Success : ToastKind::Error);
                                                           reload();
                                                       }));
                                           }
                                       })));
        }

        void reload() {
            cancelHydration();
            if (!app.seerr().configured()) {
                loading = false;
                spinner->setVisibility(Visibility::Hidden);
                grid->setVisibility(Visibility::Hidden);
                empty->set(tr("seerr.unconfigured.title"), tr("seerr.unconfigured.body"));
                empty->setVisibility(Visibility::Visible);
                refreshHeader();
                redraw();
                return;
            }
            loading = true;
            empty->setVisibility(Visibility::Hidden);
            spinner->setVisibility(Visibility::Visible);
            token.cancel();
            token = app.seerr().listRequests(50, 0, "all",   // i18n-exempt: API filter
                                             guardedArgs([this](bool ok, const seerr::RequestPage &res,
                                                                const std::string &err) {
                loading = false;
                spinner->setVisibility(Visibility::Hidden);
                if (!ok) {
                    grid->setVisibility(Visibility::Hidden);
                    empty->set(tr("seerr.error.title"), err);
                    empty->setVisibility(Visibility::Visible);
                    refreshHeader();
                    redraw();
                    return;
                }
                data = res;
                queueMissingHydration();
                applyFilter();
            }));
        }

        void applyFilter() {
            filtered.clear();
            for (int i = 0; i < (int) data.results.size(); i++) {
                const auto &req = data.results[(size_t) i];
                if (filterMode == 1 && req.type != seerr::MediaType::Movie) continue;
                if (filterMode == 2 && req.type != seerr::MediaType::Tv) continue;
                filtered.push_back(i);
            }
            grid->setSelected(0);
            grid->setVisibility(filtered.empty() ? Visibility::Hidden : Visibility::Visible);
            if (filtered.empty() && app.seerr().configured()) {
                empty->set(tr("seerr.requests.empty"), tr("seerr.empty.body"));
                empty->setVisibility(Visibility::Visible);
            } else if (!filtered.empty()) {
                empty->setVisibility(Visibility::Hidden);
            }
            grid->reload();
            refreshHeader();
            requestImages();
            redraw();
        }

        void refreshHeader() {
            const int idx = grid->selected();
            if (!filtered.empty() && idx >= 0 && idx < (int) filtered.size()) {
                const auto &req = data.results[(size_t) filtered[(size_t) idx]];
                const bool isTv = req.type == seerr::MediaType::Tv;
                const seerr::CachedMeta *cm = metaCache.find(isTv, req.media.tmdbId);
                std::string t = (cm && !cm->title.empty()) ? cm->title : fallbackTitle(req);
                if (cm && cm->year > 0) {
                    t += " (" + std::to_string(cm->year) + ")";
                }
                title->setText(t);

                std::string m = "#" + std::to_string(req.id);
                if (!req.requestedByName.empty()) {
                    m += "  ·  " + req.requestedByName;
                }
                if (!req.createdAt.empty()) {
                    m += "  ·  " + req.createdAt.substr(0, 10);
                }
                m += "  ·  " + statusLabel(req.media.status);
                meta->setText(m);
                countLabel->setText(std::to_string(idx + 1) + " / " + std::to_string(filtered.size()));
            } else {
                title->setText(tr("seerr.requests.title"));
                meta->setText(tr("seerr.requests.subtitle"));
                countLabel->setText("");
            }
        }

        void requestImages() {
            std::vector<ImageRequest> reqs;
            for (int rawIdx: filtered) {
                const auto &req = data.results[(size_t) rawIdx];
                const bool isTv = req.type == seerr::MediaType::Tv;
                if (const seerr::CachedMeta *cm = metaCache.find(isTv, req.media.tmdbId)) {
                    if (!cm->posterPath.empty()) {
                        reqs.push_back({ImageKind::Poster, app.seerr().imageUrl(cm->posterPath)});
                    }
                }
            }
            app.images().want(reqs);
        }

        void cancelHydration() {
            pendingHydrate.clear();
            for (auto &t: detailTokens) {
                t.cancel();
            }
            detailTokens.clear();
            inFlightHydrate = 0;
            dirtyCacheCount = 0;
        }

        void queueMissingHydration() {
            cancelHydration();
            std::set<std::pair<bool, int64_t>> seen;
            for (const auto &req: data.results) {
                if (req.media.tmdbId <= 0) continue;
                const bool isTv = req.type == seerr::MediaType::Tv;
                if (metaCache.find(isTv, req.media.tmdbId) != nullptr) {
                    continue;
                }
                if (seen.insert({isTv, req.media.tmdbId}).second) {
                    pendingHydrate.push_back({isTv, req.media.tmdbId});
                }
            }
            pumpHydration();
        }

        void pumpHydration() {
            while (inFlightHydrate < 2 && !pendingHydrate.empty()) {
                const auto next = pendingHydrate.front();
                pendingHydrate.pop_front();
                const bool isTv = next.first;
                const int64_t tmdbId = next.second;
                inFlightHydrate++;

                if (isTv) {
                    CancelToken t = app.seerr().tvDetails(
                            tmdbId, guardedArgs([this, tmdbId](bool ok, const seerr::TvDetails &det,
                                                               const std::string &) {
                        onHydrateDone(true, tmdbId, ok, det.item.title, det.item.year, det.item.posterPath);
                    }));
                    detailTokens.push_back(t);
                } else {
                    CancelToken t = app.seerr().movieDetails(
                            tmdbId, guardedArgs([this, tmdbId](bool ok, const seerr::MovieDetails &det,
                                                               const std::string &) {
                        onHydrateDone(false, tmdbId, ok, det.item.title, det.item.year, det.item.posterPath);
                    }));
                    detailTokens.push_back(t);
                }
            }
        }

        void onHydrateDone(bool isTv, int64_t tmdbId, bool ok, const std::string &itemTitle, int year,
                           const std::string &posterPath) {
            if (inFlightHydrate > 0) {
                inFlightHydrate--;
            }
            if (ok && !itemTitle.empty()) {
                metaCache.put(isTv, tmdbId, {itemTitle, year, posterPath, clockx::unixNow()});
                dirtyCacheCount++;
                grid->reload();
                refreshHeader();
                requestImages();
                redraw();
            }
            pumpHydration();
            if (dirtyCacheCount >= 5 || (pendingHydrate.empty() && inFlightHydrate == 0 && dirtyCacheCount > 0)) {
                metaCache.save(cachePath);
                dirtyCacheCount = 0;
            }
        }

        seerr::RequestPage data;
        std::vector<int> filtered;
        seerr::MetaCache metaCache;
        std::string cachePath;
        std::deque<std::pair<bool, int64_t>> pendingHydrate;
        std::vector<CancelToken> detailTokens;
        int inFlightHydrate = 0;
        int dirtyCacheCount = 0;
        int filterMode = 0;
        Adapter adapter{this};
        ui::Chip *filterChips[3] = {nullptr, nullptr, nullptr};
        ui::Label *headingLabel = nullptr;
        ui::Label *title = nullptr;
        ui::Label *meta = nullptr;
        ui::Label *countLabel = nullptr;
        ui::GridView *grid = nullptr;
        ui::EmptyState *empty = nullptr;
        ui::Spinner *spinner = nullptr;
        bool loading = false;
        unsigned imageGen = 0;
        CancelToken token;
    };
}

namespace screens {

    Screen *makeSeerrSettings(App &app) {
        return new SeerrSettingsScreen(app);
    }

    Screen *makeSeerrHome(App &app) {
        return new SeerrHomeScreen(app);
    }

    Screen *makeSeerrBrowse(App &app, SeerrBrowseMode mode) {
        return new SeerrBrowseScreen(app, mode);
    }

    Screen *makeSeerrDetail(App &app, int64_t tmdbId, bool isTv, const std::string &title,
                            const std::string &posterPath, int initialStatus) {
        return new SeerrDetailScreen(app, tmdbId, isTv, title, posterPath, initialStatus);
    }

    Screen *makeSeerrSearch(App &app, const std::string &initialQuery) {
        return new SeerrSearchScreen(app, initialQuery);
    }

    Screen *makeSeerrRequests(App &app) {
        return new SeerrRequestsScreen(app);
    }
}

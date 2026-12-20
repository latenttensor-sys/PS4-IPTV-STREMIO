// The source sheet (screens::showSourceSheet): where a title can play from.
//
// NEXT3 §12 (owner): no sort and no filters, one quality selector on L2 / R2, like Search's filters. 1.1.0 (owner): the
// rows keep the account's layout (streamchoice::order: the add-ons in the account's order, each add-on's streams as it
// sent them); "Recommended for PS4" / "Best 4K" only mark rows; there is no "Automatic" row (the viewer picks, the
// stream that played is remembered and played next time). The older layout below showed the Automatic row:
//
//   Choose a source                                  ┌──────────────────────────────────────┐
//   Charge                                           │ Recommended for PS4                  │
//   [All 40]  4K 12   1080p 20   720p and lower 5    │ 1080p · H.264                        │
//   ┌ ✓ Automatic                                 ┐  │ Picture      1080p · H.264 · 8-bit   Stated │
//   │   Now: 1080p · H.264                        │  │ Bitrate      ≈ 14 Mbit/s       Estimated │
//   ├ 1080p · H.264              Recommended for PS4 │ Size         11 GB              Checked │
//   │ 11 GB · TR dub · 25 seeders · Add-on        │  │ ...  (every field; "Not stated" when   │
//   ├ 4K · HEVC · HDR10                    Best 4K │  │       nothing says it)          ▼     │
//                                                    └──────────────────────────────────────┘
//   ✕ Select   L2 R2 Quality   ◀▶ Details   ○ Back
//
// All is the default and shows every stream, a stream that states no resolution too (unknown is not unavailable);
// 4K / 1080p / 720p and lower show the streams that state or were checked to have that picture. Any stream can be
// picked. A row has two lines of short facts (sourceinfo::rowOf): the picture (resolution, codec, HDR kind) with a mark
// on the right (a problem, else the badge), then size, audio languages, seeders / cached and the add-on, each kept
// whole: the parts that do not fit are left out (the last first), never cut. The focused row's details panel lists
// every field with where it comes from (Measured / Checked / Stated / Estimated); a field nothing states says
// "Not stated" (sourceinfo::detailsOf). Right moves into the panel, Up / Down scroll it when it is longer than the
// screen, Left or Circle come back to the list. Nothing is invented; no text claims that subtitles are in sync.
//
// The first CHECKS streams are checked with their servers (one small request at a time, only while the sheet is open):
// a stream that is gone or refused says so. The focused row never moves away (NEXT1-FIX1: the order is worked out
// again when it changes, when the subtitle add-ons answer and when a check finds a stream that cannot play; any other
// check only updates the facts). Subtitle add-ons are asked once for the title while the sheet is open.
//
// NATIVE6: the add-ons answer one by one; with a screens::SourceFeed the sheet lists every later answer while it is
// open ("Looking for sources…" beside the title until the last one), the focused row and the stream marked as chosen
// kept, the checks known kept, the first streams of the new order checked. Closed before the last answer: it stops
// listening, the owner's request goes on (the details page keeps the list; the player plays from it).
//
// Download mode (showDownloadSourceSheet): the torrents only, no Automatic row; the viewer picks the very stream the
// download keeps (the episode download flow uses it too). The quality selector works there the same way.

#include <algorithm>
#include <memory>
#include <set>

#include "common.h"
#include "../app/source_filter.h"
#include "../app/source_info.h"
#include "../player/tracks.h"
#include "../platform/log.h"

using namespace c2d;

namespace {

    const size_t CHECKS = 6;
    const float SHEET_X = 160;                        // the page stays visible on the left, faded
    const float SHEET_W = theme::SCREEN_W - SHEET_X;
    const float PAD = 56;
    const float ROW_H = 104;
    const float CHIPS_Y = theme::SAFE_Y + 100;        // the quality selector
    const float CHIP_H = 48;
    const float CHIP_GAP = 12;
    const float LIST_Y = CHIPS_Y + CHIP_H + 16;
    const float LIST_W = 820;
    const float GAP = 44;
    const float PANEL_X = PAD + LIST_W + ui::ScrollBar::WIDTH + ui::ScrollBar::GAP + GAP;
    const float PANEL_W = SHEET_W - PANEL_X - theme::SAFE_X;
    const float PANEL_Y = theme::SAFE_Y;               // beside the heading too: the details need the height
    const float PANEL_H = layout::CONTENT_BOTTOM - PANEL_Y;
    const float PANEL_PAD = 28;
    const float LABEL_W = 206;                         // the field names' column (wrapped, never cut)
    const float TAG_W = 130;                           // the source tags' column (right)
    const int FIELDS = 16;
    const float SCROLL_STEP = 80;                      // the details panel: one Up / Down
    const char *const DOT = " \xC2\xB7 ";

    c2d::Color levelColor(sourceinfo::Level l) {
        switch (l) {
            case sourceinfo::Level::Measured:
                return theme::success();
            case sourceinfo::Level::Checked:
                return theme::textSecondary();
            default:
                return theme::textMuted();
        }
    }

    // ------------------------------------------------------------------ the sheet
    class SourceSheet : public Screen, public ui::ListView::Adapter {
    public:
        SourceSheet(App &a, const std::string &title, std::string id, const StremioService::StreamsUpdate &u,
                    double runtimeSeconds, std::function<void(const std::string &, const std::string &)> pick, std::string playingKey,
                    bool downloadMode, std::shared_ptr<screens::SourceFeed> sourceFeed,
                    std::function<void()> cancelled = nullptr)
                : Screen(a, true), itemId(std::move(id)), runtime(runtimeSeconds),
                  onPick(std::move(pick)), onCancel(std::move(cancelled)), playing(std::move(playingKey)),
                  download(downloadMode),
                  // 1.1.0 (owner): no "Automatic" row: the viewer picks the stream; what played is remembered
                  automatic(false),
                  // the servers are asked about the first streams wherever nothing plays yet (not beside a playing one)
                  probe(!downloadMode && (playing.empty() || onCancel != nullptr)),
                  feed(std::move(sourceFeed)), titleText(title) {
            options = usable(u);
            searching = feed != nullptr && !u.done;
            const streamchoice::Context known = context();
            order = streamchoice::order(options, known);
            marks = sourceinfo::badges(options, order, &known);
            LOG_I("sources", "sheet: %zu streams, automatic order%s", options.size(), download ? ", download" : "");
            for (const auto &o: options) {
                several |= o.addonId != options[0].addonId;
            }
            measure = new ui::Label("", theme::LABEL);   // never drawn: the width of a row's parts
            ui::fade(this, FloatRect(SHEET_X - layout::player::OPTIONS_EDGE_W, 0, layout::player::OPTIONS_EDGE_W,
                                     theme::SCREEN_H), theme::panel(), ui::Edge::Right);
            auto *sheet = ui::box(this, FloatRect(SHEET_X, 0, SHEET_W, theme::SCREEN_H), theme::panel(), 0);
            const float w = SHEET_W - PAD - theme::SAFE_X;
            auto *heading = ui::label(sheet, tr(download ? "source.download_choose" : "source.choose"), theme::TITLE, PAD,
                                      theme::SAFE_Y, ui::Weight::SemiBold);
            heading->setMaxWidth(LIST_W);
            titleLabel = ui::label(sheet, "", theme::LABEL, PAD, theme::SAFE_Y + 64, ui::Weight::Regular,
                                   theme::textSecondary());
            titleLabel->setMaxWidth(LIST_W);
            refreshTitle();
            const float shift = download ? 32 : 0;   // the download's own rule takes a line above the selector
            if (download) {
                auto *note = ui::label(sheet, tr("source.download_note"), theme::CAPTION, PAD, theme::SAFE_Y + 100,
                                       ui::Weight::Regular, theme::textMuted());
                note->setMaxWidth(LIST_W);
            }
            for (int q = 0; q < (int) sourcefilter::Quality::COUNT; q++) {
                chips[q] = new ui::Chip(tr(sourcefilter::qualityKey((sourcefilter::Quality) q)), PAD, CHIPS_Y + shift, 0,
                                        CHIP_H);
                sheet->add(chips[q]);
            }
            const float listY = LIST_Y + shift;
            empty = ui::label(sheet, "", theme::LABEL, PAD, listY + 24, ui::Weight::Regular, theme::textMuted());
            empty->setMaxWidth(LIST_W);
            list = new ui::ListView(FloatRect(PAD - 20, listY, LIST_W + 20 + ui::ScrollBar::WIDTH + ui::ScrollBar::GAP,
                                              layout::CONTENT_BOTTOM - listY), ROW_H, 4, this);
            sheet->add(list);
            buildPanel(sheet);
            auto *hints = new ui::HintBar();
            hints->setOwner(this);
            hints->setSize(w, layout::HINTS_H);
            hints->setPosition(PAD, layout::HINTS_Y);
            sheet->add(hints);
            this->hints = hints;
            refreshHints();
            const streamchoice::Remembered *picked = app.streamPrefs().item(itemId);
            for (size_t i = 0; i < order.size() && !download; i++) {
                const sources::StreamOption &o = options[order[i]];
                // 1.1.0: on the details page, the stream this title continues from (picked and played here)
                bool isCurrent = playing.empty() ? picked != nullptr && o.addonId == picked->addon
                                                   && streamchoice::keyOf(o) == picked->key
                                                 : streamchoice::pickKey(o) == playing;
                if (isCurrent) {
                    currentKey = streamchoice::pickKey(o);
                    break;
                }
            }
            refreshView();
            list->setFocused(true);
            list->setSelected(std::max(0, current));
            refreshPanel();
            askTitleSubtitles();
            checkNext();
            if (feed) {
                feedId = feed->listen([this](const StremioService::StreamsUpdate &next) { takeUpdate(next); });
            }
        }

        ~SourceSheet() override {
            if (feed) {
                feed->stop(feedId);   // NATIVE6: closed while add-ons may still answer: nothing reaches it any more
            }
            token.cancel();
            subtitlesToken.cancel();
            delete measure;
        }

        const char *name() const override { return "source-sheet"; }

        int count() override { return (int) shown.size() + (automatic ? 1 : 0); }

        C2DObject *createRow(float w, float h) override {
            Row r;
            r.bg = new ui::RowFrame(w, h, 20);
            r.check = ui::label(r.bg, "", theme::BODY, 20, 16, ui::Weight::SemiBold, theme::accentText());
            r.title = ui::label(r.bg, "", theme::BODY, 60, 16, ui::Weight::SemiBold);
            r.mark = ui::label(r.bg, "", theme::CAPTION, 0, 20, ui::Weight::SemiBold, theme::textMuted());
            r.mark->setAlign(ui::Align::Right, w - 20);
            r.parts = ui::label(r.bg, "", theme::LABEL, 60, 60, ui::Weight::Regular, theme::textSecondary());
            rows.push_back(r);
            return r.bg;
        }

        void bindRow(C2DObject *obj, int i, bool, bool focused) override {
            for (auto &r: rows) {
                if (r.bg != obj) {
                    continue;
                }
                const float w = r.bg->getSize().x;
                std::string title, mark;
                std::vector<std::string> parts;
                bool problem = false, recommended = false;
                if (automatic && i == 0) {
                    title = tr("source.automatic");
                    if (!order.empty()) {
                        parts.push_back(tr("source.automatic_now", {rowAt(0).picture}));
                    }
                } else {
                    const size_t rank = shown[(size_t) (i - (automatic ? 1 : 0))];   // its place in `order`
                    const sourceinfo::Row row = rowAt(rank);
                    title = row.picture;
                    parts = row.parts;
                    mark = row.mark;
                    problem = row.problem;
                    recommended = row.recommended;
                }
                r.check->setText(i == current ? "\xE2\x9C\x93" : "");
                r.mark->setText(mark);
                r.mark->setColor(problem ? theme::warning() : recommended ? theme::accentText() : theme::textMuted());
                const float markW = mark.empty() ? 0 : r.mark->width() + 24;
                r.title->setMaxWidth(w - 80 - markW);
                r.title->setText(title);
                r.title->setColor(focused ? theme::textStrong() : theme::textPrimary());
                r.parts->setText(fit(parts, w - 80));
                r.bg->setState(focused, i == current);
            }
        }

        void handleInput(const InputEvent &e) override {
            switch (e.button) {
                case PadButton::Up:
                case PadButton::Down:
                    if (inPanel) {
                        scrollPanel(e.button == PadButton::Up ? -1 : 1);
                        break;
                    }
                    list->moveSelection(e.button == PadButton::Up ? -1 : 1);
                    moved = true;
                    panelScroll = 0;
                    refreshPanel();
                    break;
                case PadButton::L2:
                case PadButton::R2: {
                    // the quality selector (NEXT3 §12); it stops at both ends
                    const sourcefilter::Quality to = sourcefilter::step(quality, e.button == PadButton::L2 ? -1 : 1);
                    if (to != quality) {
                        moved = true;
                        setQuality(to);
                    }
                    break;
                }
                case PadButton::Right:
                case PadButton::Left: {
                    const bool into = e.button == PadButton::Right;
                    if (!e.repeat && into != inPanel && (!into || panel->getVisibility() == Visibility::Visible)) {
                        inPanel = into;   // the row stays highlighted: the panel is its details
                        refreshPanel();
                        refreshHints();
                    }
                    break;
                }
                case PadButton::Cross: {
                    if (e.repeat || count() == 0) {
                        return;
                    }
                    int i = list->selected();
                    bool isAutomatic = automatic && i == 0;
                    std::string key, url;
                    if (!isAutomatic) {
                        const sources::StreamOption &o = options[order[shown[(size_t) (i - (automatic ? 1 : 0))]]];
                        key = streamchoice::pickKey(o);
                        url = o.url;
                    }
                    if (isAutomatic) {
                        app.streamPrefs().forget(itemId);   // back to the automatic choice for this title
                    }
                    auto pick = onPick;
                    app.pop();   // first: the callback opens the player
                    pick(key, url);
                    return;
                }
                case PadButton::Circle:
                    if (e.repeat) {
                        return;
                    }
                    if (inPanel) {   // the details first: back to the list
                        inPanel = false;
                        refreshPanel();
                        refreshHints();
                        break;
                    }
                    if (onCancel) {   // 1.1.0: the player's first choice: Back leaves the player too
                        auto cancel = onCancel;
                        app.pop();
                        cancel();
                        return;
                    }
                    app.pop();
                    return;
                default:
                    return;
            }
            redraw();
        }

    private:
        struct Row {
            ui::RowFrame *bg;
            ui::Label *check, *title, *mark, *parts;
        };

        struct FieldView {
            ui::Label *label, *value, *tag;
        };

        // the parts that fit, in their order, each whole: one that does not fit is left out (the details panel has it)
        std::string fit(const std::vector<std::string> &parts, float width, unsigned size = theme::LABEL) {
            std::string out;
            measure->setCharSize(size);
            measure->setMaxWidth(0);
            for (const auto &p: parts) {
                const std::string next = out.empty() ? p : out + DOT + p;
                measure->setText(next);
                if (measure->width() <= width) {
                    out = next;
                }
            }
            measure->setCharSize(theme::LABEL);
            return out;
        }

        // a release name is one long word ("Film.2022.2160p.UHD.BluRay..."): the label wraps at spaces only, so the lines
        // are broken here after '.', '_', '-' or a space, where the next character would not fit (nothing is cut)
        std::string breakRelease(const std::string &text, float width) {
            measure->setCharSize(theme::CAPTION);
            measure->setMaxWidth(0);
            std::string out, line;
            size_t breakAt = std::string::npos;   // in `line`: just after the last '.', '_', '-' or ' '
            for (size_t i = 0; i < text.size();) {
                size_t n = 1;   // one UTF-8 character
                while (i + n < text.size() && ((unsigned char) text[i + n] & 0xC0) == 0x80) n++;
                line += text.substr(i, n);
                measure->setText(line);
                if (measure->width() > width && line.size() > n) {
                    const size_t cut = breakAt != std::string::npos ? breakAt : line.size() - n;
                    out += line.substr(0, cut) + "\n";
                    line = line.substr(cut);
                    breakAt = std::string::npos;
                }
                const char c = text[i];
                if (c == '.' || c == '_' || c == '-' || c == ' ') {
                    breakAt = line.size();
                }
                i += n;
            }
            measure->setCharSize(theme::LABEL);
            return out + line;
        }

        void buildPanel(C2DObject *sheet) {
            panel = ui::box(sheet, FloatRect(PANEL_X, PANEL_Y, PANEL_W, PANEL_H), theme::surface(), theme::RADIUS);
            const float inner = PANEL_W - 2 * PANEL_PAD;
            panelBadge = ui::label(panel, "", theme::CAPTION, PANEL_PAD, PANEL_PAD, ui::Weight::SemiBold, theme::accentText());
            panelBadge->setMaxWidth(inner);
            panelTitle = ui::label(panel, "", theme::HEADING, PANEL_PAD, PANEL_PAD + 30, ui::Weight::SemiBold);
            panelTitle->setMaxWidth(inner);
            panelText = ui::label(panel, "", theme::LABEL, PANEL_PAD, 0, ui::Weight::Regular, theme::textSecondary());
            panelText->setMaxWidth(inner);
            panelText->setMaxLines(3);
            for (int k = 0; k < FIELDS; k++) {
                FieldView f;
                f.label = ui::label(panel, "", theme::CAPTION, PANEL_PAD, 0, ui::Weight::Regular, theme::textMuted());
                f.label->setMaxWidth(LABEL_W - 14);
                f.label->setMaxLines(2);
                f.value = ui::label(panel, "", theme::LABEL, PANEL_PAD + LABEL_W, 0);
                f.value->setMaxWidth(inner - LABEL_W - TAG_W);
                f.value->setMaxLines(4);
                f.tag = ui::label(panel, "", theme::CAPTION, PANEL_PAD + inner - TAG_W, 0);
                f.tag->setAlign(ui::Align::Right, TAG_W);
                fields.push_back(f);
            }
            releaseHead = ui::label(panel, tr("source.f.release"), theme::CAPTION, PANEL_PAD, 0, ui::Weight::Regular,
                                    theme::textMuted());
            releaseText = ui::label(panel, "", theme::CAPTION, PANEL_PAD, 0, ui::Weight::Regular, theme::textSecondary());
            releaseText->setMaxWidth(inner);
            releaseText->setMaxLines(12);
            // NEXT3 §12: there is more above / below (Right, then Up / Down scroll the details)
            moreUp = ui::label(panel, "\xE2\x96\xB2", theme::CAPTION, PANEL_W - PANEL_PAD - 20, 8, ui::Weight::Regular,
                               theme::textMuted());
            moreDown = ui::label(panel, "\xE2\x96\xBC", theme::CAPTION, PANEL_W - PANEL_PAD - 20, PANEL_H - 34,
                                 ui::Weight::Regular, theme::textMuted());
        }

        // the focused row's details: every field, where each comes from. Laid out in full, then moved up by the
        // scroll: what is outside the panel is hidden, never cut (NEXT3 §12: all fields reachable, the long ones wrap)
        void refreshPanel() {
            const int i = list->selected();
            const bool onAutomatic = automatic && i == 0;
            const bool any = count() > 0 && !(onAutomatic && order.empty());
            panel->setVisibility(any ? Visibility::Visible : Visibility::Hidden);
            if (!any) {
                if (inPanel) {
                    inPanel = false;
                    refreshHints();
                }
                return;
            }
            panel->setFillColor(inPanel ? theme::surfaceElevated() : theme::surface());
            // Automatic: what it does, then the stream it would play now
            const size_t rank = onAutomatic ? 0 : shown[(size_t) (i - (automatic ? 1 : 0))];
            const sourceinfo::Row row = rowAt(rank);
            const sources::StreamOption &o = options[order[rank]];
            sourceinfo::Evidence ev;
            ev.audioLanguage = tracks::normalizeLanguage(context().audioLanguage);
            ev.subtitleLanguage = subtitleLanguage();
            ev.audio = facts[rank].audio;
            ev.subtitles = facts[rank].subtitles;
            const sourceinfo::Details d = sourceinfo::detailsOf(o, context(), screens::measuredStream(app, itemId, o), ev);
            const float top = PANEL_PAD, bottom = PANEL_H - PANEL_PAD;
            // first pass: the content's height; second: placed with the scroll
            for (int pass = 0; pass < 2; pass++) {
                const float off = pass == 0 ? 0 : panelScroll;
                float y = PANEL_PAD;
                auto place = [&](ui::Label *l, float x, float at, float h) {
                    const bool in = pass == 1 && at - off >= top - 2 && at - off + h <= bottom + 2;
                    l->setVisibility(in ? Visibility::Visible : Visibility::Hidden);
                    l->setPosition(x, at - off);
                };
                panelBadge->setText(onAutomatic ? "" : row.mark);
                panelBadge->setColor(row.problem ? theme::warning() : theme::accentText());
                if (!panelBadge->getText().empty()) {
                    place(panelBadge, PANEL_PAD, y, 28);
                    y += 32;
                } else {
                    panelBadge->setVisibility(Visibility::Hidden);
                }
                panelTitle->setText(onAutomatic ? tr("source.automatic") : row.picture);
                place(panelTitle, PANEL_PAD, y, panelTitle->height());
                y += std::max(52.f, panelTitle->height() + 12);
                if (onAutomatic) {
                    panelText->setText(tr("source.automatic_desc") + "\n" + tr("source.automatic_now", {row.picture}));
                    place(panelText, PANEL_PAD, y, panelText->height());
                    y += panelText->height() + 18;
                } else {
                    panelText->setVisibility(Visibility::Hidden);
                    y += 6;
                }
                for (size_t k = 0; k < fields.size(); k++) {
                    FieldView &f = fields[k];
                    const bool on = k < d.fields.size();
                    if (!on) {
                        for (ui::Label *l: {f.label, f.value, f.tag}) {
                            l->setVisibility(Visibility::Hidden);
                        }
                        continue;
                    }
                    const sourceinfo::Field &fd = d.fields[k];
                    f.value->setText(fd.value.empty() ? fd.unknown : fd.value);
                    f.label->setText(fd.label);
                    f.value->setColor(fd.value.empty() ? theme::textMuted() : fd.warning ? theme::warning() : theme::textPrimary());
                    f.tag->setText(fd.value.empty() ? "" : sourceinfo::levelText(fd.level));
                    f.tag->setColor(levelColor(fd.level));
                    const float h = std::max(30.f, std::max(f.value->height(), f.label->height()));
                    place(f.label, PANEL_PAD, y + 3, h);
                    place(f.value, PANEL_PAD + LABEL_W, y, h);
                    place(f.tag, PANEL_PAD + PANEL_W - 2 * PANEL_PAD - TAG_W, y + 3, h);
                    y += h + 10;
                }
                const bool release = !d.release.empty();
                if (release) {
                    y += 8;
                    releaseText->setText(breakRelease(d.release, PANEL_W - 2 * PANEL_PAD));
                    place(releaseHead, PANEL_PAD, y, 30);
                    place(releaseText, PANEL_PAD, y + 30, releaseText->height());
                    if (releaseText->getVisibility() != Visibility::Visible) {
                        releaseHead->setVisibility(Visibility::Hidden);   // never a heading without its name
                    }
                    y += 30 + releaseText->height();
                } else {
                    releaseHead->setVisibility(Visibility::Hidden);
                    releaseText->setVisibility(Visibility::Hidden);
                }
                if (pass == 0) {
                    panelContent = y + PANEL_PAD;
                    panelScroll = std::max(0.f, std::min(panelScroll, panelContent - PANEL_H));
                }
            }
            moreUp->setVisibility(panelScroll > 0 ? Visibility::Visible : Visibility::Hidden);
            moreDown->setVisibility(panelScroll + PANEL_H < panelContent - 1 ? Visibility::Visible : Visibility::Hidden);
        }

        void scrollPanel(int dir) {
            const float to = std::max(0.f, std::min(panelScroll + dir * SCROLL_STEP, std::max(0.f, panelContent - PANEL_H)));
            if (to != panelScroll) {
                panelScroll = to;
                refreshPanel();
            }
        }

        void refreshHints() {
            if (inPanel) {   // Up / Down scroll the details; Left or Circle: the list
                hints->setHints({{A::Confirm, tr("common.select")}, {A::Page, tr("source.quality")},
                                 {A::Back, tr("source.hint_list")}});
            } else {
                hints->setHints({{A::Confirm, tr("common.select")}, {A::Page, tr("source.quality")},
                                 {A::Change, tr("source.hint_details")}, {A::Back, tr("common.back")}});
            }
        }

        // L2 / R2: the streams of another picture class, the first of them focused (NEXT3 §12)
        void setQuality(sourcefilter::Quality q) {
            quality = q;
            LOG_I("sources", "sheet: quality %s", sourcefilter::qualityKey(quality));   // i18n-exempt
            refreshView();
            list->setSelected(automatic && shown.empty() ? 0 : (automatic && quality == sourcefilter::Quality::All ? 0
                                                                 : (automatic ? 1 : 0)));
            panelScroll = 0;
            refreshPanel();
        }

        streamchoice::Context context() {
            streamchoice::Context c = screens::sourceContext(app, runtime, itemId);
            c.checks = &checks;
            c.titleSubtitles = titleSubsKnown ? &titleSubs : nullptr;
            return c;
        }

        sourceinfo::Row rowAt(size_t rank) {
            const sources::StreamOption &o = options[order[rank]];
            // a stream the server check found wrong is never recommended (rowOf: a problem mark wins over the badge)
            const sourceinfo::Badge badge = rank < marks.size() ? marks[rank] : sourceinfo::Badge::None;
            return sourceinfo::rowOf(o, context(), screens::measuredStream(app, itemId, o), several, badge);
        }

        // the streams this sheet lists of an update (a download: the torrents only, the download engine's sources)
        std::vector<sources::StreamOption> usable(const StremioService::StreamsUpdate &u) const {
            std::vector<sources::StreamOption> out;
            for (const auto &o: u.options) {
                if (!download || o.isTorrent()) {
                    out.push_back(o);
                }
            }
            return out;
        }

        void refreshTitle() {
            titleLabel->setText(searching ? titleText + DOT + tr("detail.sources_searching") : titleText);
        }

        // NATIVE6: another add-on answered while the sheet is open (SourceFeed): the new list, in the account's order,
        // the focused row kept focused (1.1.0: the top until the viewer moved), the stream marked as chosen kept, the checks known
        // kept (by address); the first streams not checked yet are checked
        void takeUpdate(const StremioService::StreamsUpdate &u) {
            std::vector<sources::StreamOption> next = usable(u);
            const size_t before = options.size();
            const bool wasSearching = searching;
            searching = !u.done;
            if (next.size() == before && searching == wasSearching) {
                return;   // an add-on that added nothing (its answer merged, failed or not for this title)
            }
            reorder([this, &next]() {
                options = std::move(next);
                several = false;
                for (const auto &o: options) {
                    several |= o.addonId != options[0].addonId;
                }
            });
            refreshTitle();
            LOG_I("sources", "sheet: %zu streams now (%zu before)%s", options.size(), before,   // i18n-exempt: log text
                  searching ? ", add-ons still answering" : "");
            redraw();
            checkNext();
        }

        // the order worked out again (the subtitle add-ons' answer, a check that found a stream that cannot play, a
        // new add-on's answer): the focused row stays focused. change: what changes first (NATIVE6: the streams)
        void reorder(const std::function<void()> &change = nullptr) {
            const int at = list->selected();
            const bool onAutomatic = automatic && at == 0;
            std::string key, url;
            if (!onAutomatic && at >= 0 && (size_t) (at - (automatic ? 1 : 0)) < shown.size()) {
                const sources::StreamOption &o = options[order[shown[(size_t) (at - (automatic ? 1 : 0))]]];
                key = streamchoice::pickKey(o);
                url = o.url;
            }
            if (change) {
                change();
            }
            const streamchoice::Context known = context();
            order = streamchoice::order(options, known);
            marks = sourceinfo::badges(options, order, &known);
            refreshView();
            int to = onAutomatic || key.empty() ? 0 : -1;
            for (size_t r = 0; r < shown.size() && to < 0; r++) {
                const sources::StreamOption &o = options[order[shown[r]]];
                if (streamchoice::pickKey(o) == key && o.url == url) {
                    to = (int) r + (automatic ? 1 : 0);
                }
            }
            if (!moved) {
                // 1.1.0: nothing moved by hand yet: the top of the list (or the stream marked as chosen) stays
                // focused while earlier add-ons of the account answer and their rows come in above
                to = std::max(0, current);
            }
            list->setSelected(std::max(0, std::min(to, count() - 1)));
            refreshPanel();
        }

        std::string subtitleLanguage() {
            return tracks::normalizeLanguage(context().subtitleLanguage);
        }

        // the facts of every stream (they change as servers answer and subtitles arrive), then what is shown
        void refreshView() {
            const streamchoice::Context c = context();
            facts.clear();
            for (size_t p = 0; p < order.size(); p++) {
                facts.push_back(sourcefilter::factsOf(options[order[p]], c));
            }
            shown = sourcefilter::view(facts, quality);
            current = automatic && currentKey.empty() ? 0 : -1;
            for (size_t r = 0; r < shown.size() && !currentKey.empty(); r++) {
                if (streamchoice::pickKey(options[order[shown[r]]]) == currentKey) {
                    current = (int) r + (automatic ? 1 : 0);
                }
            }
            // the selector: each class with its count, fitted to the text, in one row
            const std::vector<size_t> n = sourcefilter::counts(facts);
            float cx = PAD - ui::Chip::PAD;
            for (int q = 0; q < (int) sourcefilter::Quality::COUNT; q++) {
                chips[q]->setText(tr(sourcefilter::qualityKey((sourcefilter::Quality) q)) + "  " + std::to_string(n[(size_t) q]));
                chips[q]->setState(q == (int) quality, false);
                chips[q]->setPosition(cx, chips[q]->getPosition().y);
                cx += chips[q]->width() + CHIP_GAP;
            }
            // a class with no stream: said, and how to change it (All always lists every stream)
            empty->setText(shown.empty() && quality != sourcefilter::Quality::All
                           ? tr("source.quality_empty", {tr(sourcefilter::qualityKey(quality)), screens::keyName(A::Page)})
                           : order.empty() ? tr(searching ? "detail.sources_searching" : "source.none") : "");
            empty->setPosition(PAD, list->getPosition().y + (automatic ? ROW_H : 0) + 24);
            list->reload();
        }

        // subtitle add-ons, once for the title (not in the player): which languages exist and for which releases
        void askTitleSubtitles() {
            if (!playing.empty() || subtitleLanguage().empty() || !app.session().profile.isAddon() || order.empty()) {
                return;
            }
            // a Stremio episode id is "<show>:<season>:<episode>"
            const bool episode = std::count(itemId.begin(), itemId.end(), ':') >= 2;
            std::weak_ptr<bool> w = alive;
            subtitlesToken = app.sources().addons().subtitles(app.session().profile, stremio::contentType(episode),
                                                              itemId, stremio::VideoInfo{},
                                                              [this, w](std::vector<StremioService::AddonSubtitles> &found) {
                if (!w.lock()) {
                    return;
                }
                size_t n = 0;
                for (const auto &a: found) {
                    for (const auto &s: a.subtitles) {
                        const std::string l = tracks::normalizeLanguage(s.lang);
                        titleSubs.languages.insert(l);
                        if (!s.release.empty() && titleSubs.releases.size() < 400) {
                            titleSubs.releases.emplace_back(l, s.release);
                        }
                        n++;
                    }
                }
                titleSubsKnown = true;
                LOG_I("sources", "sheet: %zu title subtitles from %zu add-ons", n, found.size());
                reorder();   // a release match can move a stream up (the focused row stays focused)
                redraw();
            });
        }

        // one after the other; the sheet's end cancels the one running (the callback never runs then). NATIVE6: the
        // first CHECKS streams of the order as it is now (it changes as add-ons answer), each once, at most
        // 2 x CHECKS in all
        void checkNext() {
            if (!probe || checkRunning || checksStarted >= 2 * CHECKS) {
                return;   // in the player: never a second connection to a provider while a stream of it plays
            }
            size_t rank = order.size();
            for (size_t r = 0; r < std::min(CHECKS, order.size()) && rank == order.size(); r++) {
                if (checked.count(options[order[r]].url) == 0) {
                    rank = r;
                }
            }
            if (rank == order.size()) {
                return;
            }
            const sources::StreamOption o = options[order[rank]];
            checked.insert(o.url);
            checkRunning = true;
            checksStarted++;
            token = app.sources().addons().check(o, [this, url = o.url](const streamfacts::Check &c) {
                checkRunning = false;
                checks[url] = c;
                // NEXT1-FIX1 §3 (playability first): a stream found gone, refused or an add-on's status clip goes below
                // what may play at once (the focused row stays focused; "Automatic" no longer names it). Otherwise the
                // order of the rows stays: only their facts change (a filter may now match).
                if (c.state == streamfacts::Check::State::Gone || c.state == streamfacts::Check::State::Refused
                    || streamchoice::statusClipSize(c)) {
                    reorder();
                } else {
                    const int at = list->selected();
                    refreshView();
                    list->setSelected(std::min(at, std::max(0, count() - 1)));
                    refreshPanel();
                }
                redraw();
                checkNext();
            });
        }

        std::string itemId;
        std::vector<sources::StreamOption> options;
        std::vector<size_t> order;
        std::vector<sourceinfo::Badge> marks;   // 1.0.0: per position of `order`
        std::map<std::string, streamfacts::Check> checks;   // by address
        double runtime;
        std::function<void(const std::string &, const std::string &)> onPick;
        std::function<void()> onCancel;          // 1.1.0: the start sheet (nullptr elsewhere)
        std::string playing;
        bool download;
        bool automatic;
        bool probe;
        bool several = false;
        int current = -1;
        std::string currentKey;                  // the stream marked as chosen ("" = none: Automatic, a download)
        std::set<std::string> checked;           // NATIVE6: addresses checked or being checked
        bool checkRunning = false;
        size_t checksStarted = 0;
        std::shared_ptr<screens::SourceFeed> feed;   // NATIVE6: the title's streams as they arrive (nullptr: fixed)
        int feedId = 0;
        bool searching = false;                  // add-ons still answering (said beside the title)
        std::string titleText;
        ui::Label *titleLabel = nullptr;
        CancelToken token, subtitlesToken;
        ui::ListView *list = nullptr;
        ui::Label *empty = nullptr;
        ui::Chip *chips[(int) sourcefilter::Quality::COUNT] = {};
        ui::HintBar *hints = nullptr;
        bool inPanel = false;                    // the details panel has the focus (Right; Left / Circle: the list)
        bool moved = false;                      // 1.1.0: the viewer moved the focus (Up / Down / L2 / R2)
        float panelScroll = 0, panelContent = 0;
        ui::Label *moreUp = nullptr, *moreDown = nullptr;
        ui::Label *measure = nullptr;
        std::vector<Row> rows;
        RectangleShape *panel = nullptr;
        ui::Label *panelBadge = nullptr, *panelTitle = nullptr, *panelText = nullptr;
        ui::Label *releaseHead = nullptr, *releaseText = nullptr;
        std::vector<FieldView> fields;
        sourcefilter::Quality quality = sourcefilter::Quality::All;   // NEXT3 §12: All by default, every sheet
        std::vector<sourcefilter::Facts> facts;   // per position of `order`
        std::vector<size_t> shown;                // positions of `order` the quality selector shows, in that order
        sourcefilter::TitleSubtitles titleSubs;
        bool titleSubsKnown = false;
        std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    };
}

namespace screens {
    void showSourceSheet(App &app, const std::string &title, const std::string &itemId,
                         const StremioService::StreamsUpdate &u, double runtimeSeconds,
                         std::function<void(const std::string &, const std::string &)> onPick, const std::string &playing,
                         std::shared_ptr<SourceFeed> feed, std::function<void()> onCancel) {
        app.push(new SourceSheet(app, title, itemId, u, runtimeSeconds, std::move(onPick), playing, false, std::move(feed),
                                 std::move(onCancel)));
    }

    void showDownloadSourceSheet(App &app, const std::string &title, const std::string &itemId,
                                 const StremioService::StreamsUpdate &u, double runtimeSeconds,
                                 std::function<void(const sources::StreamOption &)> onPick,
                                 std::shared_ptr<SourceFeed> feed) {
        // NATIVE6: the stream picked is looked up in the list the sheet shows now (the feed's last), not the first one
        auto options = std::make_shared<std::vector<sources::StreamOption>>(u.options);
        app.push(new SourceSheet(app, title, itemId, u, runtimeSeconds,
                                 [options, feed, onPick](const std::string &key, const std::string &url) {
            for (const auto &o: feed ? feed->last().options : *options) {
                if (o.isTorrent() && streamchoice::pickKey(o) == key && o.url == url) {
                    onPick(o);   // exactly the stream picked: never another one
                    return;
                }
            }
        }, "", true, feed));
    }
}

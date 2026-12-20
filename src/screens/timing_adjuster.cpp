// The subtitle timing adjuster (screens::makeTimingAdjuster, next cycle §11.2): a small card over the playing video.
//
//   ┌───────────────────────────────────────┐
//   │ Subtitle timing                       │
//   │            +2.25 s (later)            │   the value in effect (applied at every press)
//   │ + shows the subtitles later, − earlier │
//   │ [◀▶] −/+ 0.25 s [L1 R1] 5 s [□] 0.00   │
//   │ [X] Done                              │
//   └───────────────────────────────────────┘
// Logic: playersteps::TimingAdjust (host-tested). No user-facing limit: only playersteps::DELAY_SAFETY.

#include "common.h"
#include "../app/player_steps.h"

using namespace c2d;

namespace {

    const float CARD_W = 720;
    const float PAD = 32;

    class TimingAdjusterScreen : public Screen {
    public:
        TimingAdjusterScreen(App &a, const std::string &title, double start, std::function<std::string(double)> fmt,
                             std::function<void(double)> change)
                : Screen(a, true), model(start), format(std::move(fmt)), onChange(std::move(change)) {
            const float h = PAD + 56 + 84 + 48 + 20 + 2 * layout::HINTS_H + PAD;
            const float x = std::round((theme::SCREEN_W - CARD_W) / 2);
            const float y = std::round((theme::SCREEN_H - h) / 2);
            auto *card = ui::box(this, FloatRect(x, y, CARD_W, h), theme::panel(), theme::RADIUS_LARGE);
            card->setOutlineColor(theme::divider());
            card->setOutlineThickness(1);
            auto *t = ui::label(card, title, theme::HEADING, PAD, PAD, ui::Weight::SemiBold);
            t->setMaxWidth(CARD_W - 2 * PAD);
            value = ui::label(card, "", theme::TITLE, PAD, PAD + 64, ui::Weight::SemiBold, theme::textStrong());
            value->setMaxWidth(CARD_W - 2 * PAD);
            value->setAlign(ui::Align::Center, CARD_W - 2 * PAD);
            auto *help = ui::label(card, tr("subtitle.timing_help"), theme::CAPTION, PAD, PAD + 56 + 84,
                                   ui::Weight::Regular, theme::textMuted());
            help->setMaxWidth(CARD_W - 2 * PAD);
            auto *hints = new ui::HintBar();
            hints->setOwner(this);
            hints->setSize(CARD_W - 2 * PAD, layout::HINTS_H);
            hints->setPosition(PAD, PAD + 56 + 84 + 48 + 20);
            hints->setHints({{A::Change, tr("subtitle.timing_step")}, {A::Tabs, tr("subtitle.timing_big")}});
            card->add(hints);
            auto *hints2 = new ui::HintBar();
            hints2->setOwner(this);
            hints2->setSize(CARD_W - 2 * PAD, layout::HINTS_H);
            hints2->setPosition(PAD, PAD + 56 + 84 + 48 + 20 + layout::HINTS_H);
            hints2->setHints({{A::Remove, tr("subtitle.timing_zero")}, {A::Confirm, tr("common.close")}});
            card->add(hints2);
            show();
        }

        const char *name() const override { return "timing-adjuster"; }

        void handleInput(const InputEvent &e) override {
            switch (model.apply(e.button, e.repeat, e.repeatCount)) {
                case playersteps::TimingAdjust::Result::Changed:
                    if (onChange) {
                        onChange(model.value);
                    }
                    show();
                    redraw();
                    return;
                case playersteps::TimingAdjust::Result::Done: {
                    app.pop();
                    return;
                }
                default:
                    return;
            }
        }

    private:
        void show() {
            value->setText(format ? format(model.value) : std::to_string(model.value));
        }

        playersteps::TimingAdjust model;
        std::function<std::string(double)> format;
        std::function<void(double)> onChange;
        ui::Label *value = nullptr;
    };
}

namespace screens {
    Screen *makeTimingAdjuster(App &app, const std::string &title, double seconds,
                               std::function<std::string(double)> format, std::function<void(double)> onChange) {
        return new TimingAdjusterScreen(app, title, seconds, std::move(format), std::move(onChange));
    }
}

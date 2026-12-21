// Base class for full screens and modal overlays.

#ifndef PS4IPTV_APP_SCREEN_H
#define PS4IPTV_APP_SCREEN_H

#include <functional>
#include <memory>

#include "cross2d/c2d.h"
#include "../platform/input.h"
#include "../platform/keyboard_logic.h"

class App;

class Screen : public c2d::RectangleShape {

public:

    explicit Screen(App &app, bool modal = false);

    ~Screen() override;

    virtual const char *name() const = 0;

    virtual void onEnter() {}

    virtual void onResume() {}   // top again after the screen above was closed

    virtual void onPause() {}    // another screen opened above

    virtual void onAppExit() {}  // the app is closing (every screen on the stack, top first)

    // the system's interface came over V7 (PS button: home screen, quick menu, power menu; V7 in the background) or
    // left it (every screen on the stack, top first). A close or "Turn off PS4" can follow at any moment and ends the
    // process without notice: write what must survive now (app/system_ui_pause.h)
    virtual void onSystemUi(bool over) { (void) over; }

    // §15: a section's own page on the navigation's tab row (screens::Section as int: Home, Discover, Live TV, Movies,
    // Series, Local Media); 0 = none. Sub-pages, details, players and the icon pages (Search, Favorites, Downloads,
    // Settings) return 0 (the icon pages are destinations: navSection).
    virtual int topSection() const { return 0; }

    // NEXT1-FIX1: the navigation destination this page is (screens::Section as int): the tabs' pages (topSection)
    // and the icon pages' first screens (Search, Favorites, Downloads, Settings); 0 = none. NEXT2 §5: on every such
    // page L1 / R1 open the previous / next destination before the page sees them, and a held L1 / R1 walks the
    // navigation (App::switchSection); the page's own tabs, filters and categories are L2 / R2.
    virtual int navSection() const { return topSection(); }

    // NEXT3 §11: Home only: focus the source chip (L1 / R1 reached screens::Section::Source); false: no chip
    virtual bool focusSourceChip() { return false; }

    // NEXT3 §11: Home opened as a destination itself: a chip focus left from before goes (Home is Home again)
    virtual void leaveSourceChip() {}

    // the user switched between the controller and the keyboard (actions::tracker()): hint bars redraw themselves;
    // screens with key names inside their texts (screens::keyName) set them again
    virtual void onInputDeviceChanged() {}

    virtual void handleInput(const InputEvent &event) = 0;

    // A physical keyboard key. Text entry screens take characters and editing keys and return true; anything a
    // screen does not take is turned into the matching controller button (App::onKey): arrows move, Enter is
    // Cross, Escape / Backspace are Circle, Page Up / Down are L2 / R2.
    virtual bool handleKey(const kbd::Event &event) {
        (void) event;
        return false;
    }

    // every logic frame while this screen is on top
    virtual void tick(double now) { (void) now; }

    // true while an animation needs continuous redraws
    virtual bool animating() const { return false; }

    // keeps receiving tick() while a modal screen (the choice picker) is on top of it: the video player's playback
    // supervision, progress and video frames go on behind the darkened picker
    virtual bool ticksUnderModal() const { return false; }

    bool isModal() const { return modal; }

protected:

    // wraps a job completion callback so it does nothing once this screen is gone
    template<typename F>
    std::function<void()> guarded(F f) {
        std::weak_ptr<bool> w = alive;
        return [w, f]() {
            if (w.lock()) {
                f();
            }
        };
    }

    // the same for menu / dialog choices (onChoice(index))
    template<typename F>
    std::function<void(int)> whileAlive(F f) {
        std::weak_ptr<bool> w = alive;
        return [w, f](int choice) {
            if (w.lock()) {
                f(choice);
            }
        };
    }

    // the same for multi-argument callbacks (e.g. SeerrService completions)
    template<typename F>
    auto guardedArgs(F f) {
        std::weak_ptr<bool> w = alive;
        return [w, f = std::move(f)](auto &&... args) {
            if (w.lock()) {
                f(std::forward<decltype(args)>(args)...);
            }
        };
    }

    void redraw();

    App &app;

private:

    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    bool modal;
};

#endif // PS4IPTV_APP_SCREEN_H

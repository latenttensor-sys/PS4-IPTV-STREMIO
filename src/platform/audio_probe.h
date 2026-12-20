// Used by the isolated console lab. The player uses its normal mpv/SDL path.
#pragma once

#include <functional>
#include <string>

namespace audioprobe {
    struct Result {
        bool passed = false;
        std::string detail;
    };

    bool validFormat(unsigned id);
    const char *formatName(unsigned id);   // NEXT2 §10: "float 8-channel PCM", ...
    unsigned channelsOf(unsigned id);      // the channels the format takes in
    // walk (NEXT3 §8): after the acceptance probe, every channel plays its own number of beeps (src/platform/
    // audio_walk.h); the result can only say what was sent, a listener reports what was heard
    Result run(unsigned id, const std::function<bool(const std::string &)> &trace, bool walk = false);

    // ------------------------------------------------------------------ NEXT4 §4: the lifecycle, host-testable
    // NEXT3 console: formats 5, 7, 2 and 6 stopped at sceAudioOutInit rc 0x8026000E, never reaching sceAudioOutOpen:
    // the lab initialised AudioOut once PER FORMAT in one process. 0x8026000E is ORBIS_AUDIO_OUT_ERROR_ALREADY_INIT
    // (shadPS4 src/core/libraries/audio/audioout_error.h; its sceAudioOutInit answers it for every call after the
    // first). The library is initialised once per process; "already initialised" is that state, not a failure.
    constexpr int ERROR_ALREADY_INIT = (int) 0x8026000E;
    constexpr int ERROR_NOT_INIT = (int) 0x8026000F;

    // the AudioOut calls the probe makes (the console's library, or a host test's stand-in)
    struct Api {
        std::function<int()> init;
        std::function<int(int user, int type, int index, unsigned length, unsigned rate, unsigned param)> open;
        std::function<int(int port, const void *samples)> output;   // nullptr: drain
        std::function<int(int port, void *state)> state;            // 32-byte OrbisAudioOutPostState
        std::function<int(int port)> close;
    };

    // the process's AudioOut initialisation: init() is called until it succeeds once; 0 and ALREADY_INIT both mean
    // initialised (ALREADY_INIT: something earlier in the process did it, e.g. SDL's audio)
    class InitOnce {
    public:
        enum class State { Fresh, AlreadyInitialized, Reused, Failed };
        State ensure(const std::function<int()> &init, const std::function<bool(const std::string &)> &trace);
        bool ready() const { return done; }
        int calls() const { return made; }
    private:
        bool done = false;
        int made = 0;
    };

    // one format through `api` (open, 40 silent buffers, the port state, the optional channel walk, drain, close)
    Result runWith(const Api &api, InitOnce &once, unsigned id, const std::function<bool(const std::string &)> &trace,
                   bool walk);
}

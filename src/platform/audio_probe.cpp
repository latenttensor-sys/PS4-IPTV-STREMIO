// Isolated raw AudioOut experiment. The watchdog belongs to the lab process.
#include "audio_probe.h"
#include "audio_walk.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef __PS4__
#include <orbis/AudioOut.h>
#include <orbis/Sysmodule.h>

#include "system_module.h"
#endif

namespace audioprobe {

    bool validFormat(unsigned id) {
        return id == 1 || id == 2 || (id >= 4 && id <= 7);
    }

    // NEXT2 §10: the formats by name. OpenOrbis names only 0, 1, 3, 4; 2 and 5-7 are the 8-channel PCM formats as
    // public emulator sources (shadPS4 audioout.h, GPL-2.0) name them, not confirmed on hardware. An accepted open
    // means the system's mixer took 8-channel PCM from this process; it does NOT show what reaches HDMI (LPCM 7.1 or
    // the system's own downmix), and none of them is a bitstream (Dolby / DTS passthrough is not an AudioOut format)
    const char *formatName(unsigned id) {
        switch (id) {
            case 0: return "S16 mono";
            case 1: return "S16 stereo";
            case 2: return "S16 8-channel PCM";
            case 3: return "float mono";
            case 4: return "float stereo";
            case 5: return "float 8-channel PCM";
            case 6: return "S16 8-channel PCM (standard order)";
            case 7: return "float 8-channel PCM (standard order)";
        }
        return "unknown";
    }

    unsigned channelsOf(unsigned id) {
        return id == 0 || id == 3 ? 1 : id == 1 || id == 4 ? 2 : id <= 7 ? 8 : 0;
    }

    namespace {
        template<typename... Args>
        std::string message(const char *format, Args... args) {
            char text[1024];   // NEXT3: 256 cut the result line ("needs a ")
            snprintf(text, sizeof(text), format, args...);
            return text;
        }

        // OpenOrbis' OrbisAudioOutPostState (orbis/_types/audio_out.h), mirrored so the host builds it too
        struct PortState {
            uint16_t output;
            uint8_t channel;
            uint8_t unk3[1];
            int16_t volume;
            uint16_t unk5;
            uint64_t flag;
            uint64_t unk7[2];
        };
        static_assert(sizeof(PortState) == 32, "OrbisAudioOutPostState is 32 bytes");
    }

    InitOnce::State InitOnce::ensure(const std::function<int()> &init, const std::function<bool(const std::string &)> &trace) {
        if (done) {
            trace("AudioOut already initialised in this process: sceAudioOutInit not called again");
            return State::Reused;
        }
        if (!trace("BEFORE sceAudioOutInit")) return State::Failed;
        made++;
        const int rc = init();
        trace(message("AFTER sceAudioOutInit rc=0x%08x%s", (unsigned) rc,
                      rc == ERROR_ALREADY_INIT ? " (ALREADY_INIT: initialised earlier in this process, usable)" : ""));
        if (rc == 0 || rc == ERROR_ALREADY_INIT) {
            done = true;
            return rc == 0 ? State::Fresh : State::AlreadyInitialized;
        }
        return State::Failed;
    }

    Result runWith(const Api &api, InitOnce &once, unsigned id, const std::function<bool(const std::string &)> &trace,
                   bool walk) {
        if (!validFormat(id)) return {false, "unknown AudioOut format"};
        if (once.ensure(api.init, trace) == InitOnce::State::Failed) {
            return {false, "AudioOut init failed (sceAudioOutOpen not reached)"};
        }
        constexpr int SYSTEM_USER = 0xff, PORT_MAIN = 0, SAMPLES = 256, RATE = 48000, BUFFERS = 40;
        const std::vector<uint8_t> silence(SAMPLES * 8 * 4, 0);
        if (!trace(message("BEFORE sceAudioOutOpen format=%u", id))) return {false, "could not write trace"};
        const int port = api.open(SYSTEM_USER, PORT_MAIN, 0, SAMPLES, RATE, id);
        trace(message("AFTER sceAudioOutOpen port=0x%08x", (unsigned) port));
        if (port <= 0) return {false, message("format %u (%s, %u ch in) REFUSED by sceAudioOutOpen: 0x%08x", id,
                                               formatName(id), channelsOf(id), (unsigned) port)};

        int played = 0;
        for (; played < BUFFERS; ++played) {
            if (!trace(message("BEFORE sceAudioOutOutput buffer=%d/%d", played + 1, BUFFERS))) break;
            const int sent = api.output(port, silence.data());
            trace(message("AFTER sceAudioOutOutput rc=0x%08x", (unsigned) sent));
            if (sent < 0) break;
        }
        alignas(8) std::array<uint8_t, 256> info{};
        PortState reported{};
        bool queried = false;
        if (trace("BEFORE sceAudioOutGetPortState")) {
            const int rc = api.state(port, info.data());
            trace(message("AFTER sceAudioOutGetPortState rc=0x%08x", (unsigned) rc));
            queried = rc == 0;
            if (queried) memcpy(&reported, info.data(), sizeof(reported));
        }
        // NEXT3 §8: the channel walk (k beeps on channel k), only on a port that took every silent buffer
        std::string walked = "channel walk: not played";
        if (walk && played == BUFFERS) {
            const unsigned channels = channelsOf(id);
            const bool isFloat = id == 3 || id == 4 || id == 5 || id == 7, standard = id == 6 || id == 7;
            const audiowalk::Plan plan(channels);
            trace(message("WALK BEGIN format %u: %u channels, %.1f s; channel k plays k beeps (440 Hz, LFE 60 Hz), "
                          "-20 dBFS", id, channels, plan.seconds()));
            for (unsigned c = 0; c < channels; c++) {
                trace(message("WALK channel %u = %u beep(s), presumed %s", c + 1, c + 1,
                              audiowalk::presumedName(channels, standard, c)));
            }
            std::vector<uint8_t> block((size_t) SAMPLES * channels * (isFloat ? 4 : 2));
            const size_t total = plan.totalFrames();
            size_t done = 0;
            int rc = 0;
            for (; done < total; done += SAMPLES) {
                plan.fill(isFloat, done, SAMPLES, block.data());
                rc = api.output(port, block.data());
                if (rc < 0) break;
            }
            walked = done >= total ? message("channel walk: %u channels sent (%.1f s), what was heard is the "
                                             "listener's to report", channels, plan.seconds())
                                   : message("channel walk: stopped at %.1f s, sceAudioOutOutput 0x%08x",
                                             (double) done / audiowalk::RATE, (unsigned) rc);
            trace("WALK END: " + walked);
        }
        int drained = -1;
        if (played == BUFFERS && trace("BEFORE sceAudioOutOutput(nullptr)")) {
            drained = api.output(port, nullptr);
            trace(message("AFTER sceAudioOutOutput(nullptr) rc=0x%08x", (unsigned) drained));
        }
        if (!trace("BEFORE sceAudioOutClose")) return {false, "trace unavailable, port left to process exit"};
        const int closed = api.close(port);
        trace(message("AFTER sceAudioOutClose rc=0x%08x", (unsigned) closed));
        // NEXT2 §10: what is known, named as what it is (the port state's channel count is the system's output
        // configuration for this port, not proof that 8 channels reach the TV or receiver)
        const bool accepted = played == BUFFERS && drained >= 0 && closed == 0;
        return {accepted,
                message("format %u (%s, %u ch in): %s; %d/%d buffers accepted, drain 0x%08x, close 0x%08x; port state: "
                        "%s output 0x%04x, channel field %d; NOT verified: what reaches HDMI (LPCM or the system's "
                        "downmix) - needs a receiver's display; passthrough: not an AudioOut format, not probed; %s",
                        id, formatName(id), channelsOf(id), accepted ? "OPEN ACCEPTED by the system mixer" : "not complete",
                        played, BUFFERS, (unsigned) drained, (unsigned) closed, queried ? "reported" : "unavailable,",
                        queried ? (unsigned) reported.output : 0u, queried ? (int) reported.channel : -1, walked.c_str())};
    }

#ifdef __PS4__
    Result run(unsigned id, const std::function<bool(const std::string &)> &trace, bool walk) {
        if (!validFormat(id)) return {false, "unknown AudioOut format"};
        // NEXT4 §4: the module, its symbols and the initialisation once per process (every later format reuses them)
        static bool loaded = false;
        static Api api;
        static InitOnce once;
        if (!loaded) {
            if (!trace("BEFORE sceSysmoduleLoadModuleInternal(AUDIOOUT)")) return {false, "could not write trace"};
            const int moduleResult = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_AUDIOOUT);
            trace(message("AFTER sceSysmoduleLoadModuleInternal(AUDIOOUT) rc=0x%08x", (unsigned) moduleResult));
            const int module = sysmodule::handle("libSceAudioOut");
            if (module < 0) return {false, "AudioOut module unavailable"};
            if (!trace("BEFORE resolving AudioOut symbols")) return {false, "could not write trace"};
            const auto init = sysmodule::find<decltype(&sceAudioOutInit)>(module, "sceAudioOutInit");
            const auto openPort = sysmodule::find<decltype(&sceAudioOutOpen)>(module, "sceAudioOutOpen");
            const auto output = sysmodule::find<decltype(&sceAudioOutOutput)>(module, "sceAudioOutOutput");
            const auto state = sysmodule::find<decltype(&sceAudioOutGetPortState)>(module, "sceAudioOutGetPortState");
            const auto closePort = sysmodule::find<decltype(&sceAudioOutClose)>(module, "sceAudioOutClose");
            const bool ready = init && openPort && output && state && closePort;
            trace(message("AFTER resolving AudioOut symbols, complete=%d", ready));
            if (!ready) return {false, "required AudioOut symbols unavailable"};
            api.init = [init]() { return (int) init(); };
            api.open = [openPort](int user, int type, int index, unsigned length, unsigned rate, unsigned param) {
                return (int) openPort(user, (OrbisAudioOutPort) type, index, length, rate, param);
            };
            api.output = [output](int port, const void *samples) { return (int) output(port, samples); };
            api.state = [state](int port, void *s) { return (int) state(port, s); };
            api.close = [closePort](int port) { return (int) closePort(port); };
            loaded = true;
        } else {
            trace("AudioOut module and symbols already resolved in this process");
        }
        return runWith(api, once, id, trace, walk);
    }
#else
    Result run(unsigned, const std::function<bool(const std::string &)> &, bool) {
        return {false, "native AudioOut unavailable"};
    }
#endif
}

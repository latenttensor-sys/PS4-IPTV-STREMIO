// NEXT4 §4: the audio lab's AudioOut lifecycle (src/platform/audio_probe.h) against a stand-in that answers as the
// system library does (shadPS4's model of libSceAudioOut: sceAudioOutInit succeeds once per process and answers
// ORBIS_AUDIO_OUT_ERROR_ALREADY_INIT (0x8026000E) after that; sceAudioOutOpen before an initialisation answers
// NOT_INIT). NEXT3's console run stopped four of five formats at the second sceAudioOutInit.
#include <set>
#include <string>
#include <vector>

#include "check.h"
#include "../../src/platform/audio_probe.h"
#include "../../src/platform/audio_walk.h"

namespace {
    struct FakeAudioOut {
        bool initialized = false;
        int initCalls = 0, opens = 0, closes = 0, outputs = 0, drains = 0;
        int initFailures = 0;                    // the next n inits fail with SYSTEM_RESOURCE
        bool initializedElsewhere = false;       // something else in the process initialised it (SDL audio)
        std::set<unsigned> refused;              // formats sceAudioOutOpen refuses (INVALID_FORMAT)
        std::set<int> openPorts;
        std::vector<unsigned> opened;            // the formats that reached sceAudioOutOpen
        int nextPort = 0x20000007;

        audioprobe::Api api() {
            audioprobe::Api a;
            a.init = [this]() {
                initCalls++;
                if (initFailures > 0) {
                    initFailures--;
                    return (int) 0x80260011;   // SYSTEM_RESOURCE
                }
                if (initialized || initializedElsewhere) {
                    initialized = true;
                    return audioprobe::ERROR_ALREADY_INIT;
                }
                initialized = true;
                return 0;
            };
            a.open = [this](int user, int type, int, unsigned length, unsigned rate, unsigned param) {
                if (!initialized) return audioprobe::ERROR_NOT_INIT;
                if (user != 0xff || type != 0 || length != 256 || rate != 48000) return (int) 0x80260016;
                opened.push_back(param);
                if (refused.count(param)) return (int) 0x80260007;   // INVALID_FORMAT
                opens++;
                openPorts.insert(nextPort);
                return nextPort++;
            };
            a.output = [this](int port, const void *samples) {
                if (!openPorts.count(port)) return (int) 0x80260003;   // INVALID_PORT
                if (samples == nullptr) {
                    drains++;
                } else {
                    outputs++;
                }
                return 0x100;
            };
            a.state = [this](int port, void *s) {
                if (!openPorts.count(port)) return (int) 0x80260003;
                auto *b = static_cast<uint8_t *>(s);
                b[0] = 0x83;   // output 0x0083 (what the console reported for float stereo)
                b[1] = 0;
                b[2] = 2;      // channel field
                return 0;
            };
            a.close = [this](int port) {
                if (!openPorts.erase(port)) return (int) 0x80260003;
                closes++;
                return 0;
            };
            return a;
        }
    };

    bool quiet(const std::string &) { return true; }
}

// NEXT3's lab order in one process: every format reaches sceAudioOutOpen, AudioOut is initialised once
TEST(audio_lifecycle_every_format_reaches_open_in_one_process) {
    FakeAudioOut fake;
    audioprobe::InitOnce once;
    const audioprobe::Api api = fake.api();
    std::vector<std::string> lines;
    auto trace = [&lines](const std::string &l) { lines.push_back(l); return true; };
    for (unsigned id: {4u, 5u, 7u, 2u, 6u}) {
        const audioprobe::Result r = audioprobe::runWith(api, once, id, trace, false);
        CHECK(r.passed);
        CHECK(r.detail.find("OPEN ACCEPTED") != std::string::npos);
    }
    CHECK_EQ(fake.initCalls, 1);
    CHECK_EQ(once.calls(), 1);
    CHECK((fake.opened == std::vector<unsigned>{4, 5, 7, 2, 6}));
    CHECK(fake.opens == 5 && fake.closes == 5 && fake.openPorts.empty());
    CHECK_EQ(fake.outputs, 5 * 40);
    CHECK_EQ(fake.drains, 5);
    int reused = 0;
    for (const auto &l: lines) reused += l.find("not called again") != std::string::npos;
    CHECK_EQ(reused, 4);
}

// NEXT3's bug, reproduced: an init per format answers ALREADY_INIT; that state is initialised, not a failure
TEST(audio_lifecycle_already_initialized_is_usable) {
    FakeAudioOut fake;
    fake.initializedElsewhere = true;   // e.g. SDL's audio initialised AudioOut first
    audioprobe::InitOnce once;
    std::string after;
    const audioprobe::Result r = audioprobe::runWith(fake.api(), once, 7, [&after](const std::string &l) {
        if (l.find("AFTER sceAudioOutInit") == 0) after = l;
        return true;
    }, false);
    CHECK(r.passed);
    CHECK(after.find("0x8026000e") != std::string::npos && after.find("ALREADY_INIT") != std::string::npos);
    CHECK(once.ready());
    // the NEXT3 lab's own behaviour (a fresh InitOnce per format = an init per format) is still safe now
    for (unsigned id: {5u, 2u}) {
        audioprobe::InitOnce fresh;
        CHECK(audioprobe::runWith(fake.api(), fresh, id, quiet, false).passed);
    }
    CHECK((fake.opened == std::vector<unsigned>{7, 5, 2}));
}

// a failed init is reported as such (open not reached) and tried again for the next format
TEST(audio_lifecycle_init_failure_and_refused_format) {
    FakeAudioOut fake;
    fake.initFailures = 1;
    fake.refused = {2};
    audioprobe::InitOnce once;
    const audioprobe::Api api = fake.api();
    const audioprobe::Result first = audioprobe::runWith(api, once, 4, quiet, false);
    CHECK(!first.passed && first.detail.find("init failed") != std::string::npos);
    CHECK(fake.opened.empty());
    const audioprobe::Result second = audioprobe::runWith(api, once, 4, quiet, false);
    CHECK(second.passed);
    const audioprobe::Result refused = audioprobe::runWith(api, once, 2, quiet, false);
    CHECK(!refused.passed && refused.detail.find("REFUSED by sceAudioOutOpen: 0x80260007") != std::string::npos);
    const audioprobe::Result after = audioprobe::runWith(api, once, 6, quiet, false);   // the next one still runs
    CHECK(after.passed);
    CHECK_EQ(fake.initCalls, 2);
    CHECK(fake.openPorts.empty());
    CHECK(!audioprobe::runWith(api, once, 3, quiet, false).passed);   // float mono is not in the lab's list
}

// the channel walk on an 8-channel port: the whole plan is sent, then drained and closed
TEST(audio_lifecycle_walk_sends_the_plan) {
    FakeAudioOut fake;
    audioprobe::InitOnce once;
    const audioprobe::Result r = audioprobe::runWith(fake.api(), once, 7, quiet, true);
    CHECK(r.passed && r.detail.find("8 channels sent") != std::string::npos);
    const size_t blocks = (audiowalk::Plan(8).totalFrames() + 255) / 256;
    CHECK_EQ((size_t) fake.outputs, 40 + blocks);
    CHECK(fake.drains == 1 && fake.closes == 1);
}

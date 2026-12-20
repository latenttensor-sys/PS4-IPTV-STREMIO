// V7_NATIVE (docs/v7-native/ARCHITECTURE.md section 5), the parts that are plain C++: which pictures go to V7's own
// compositor as decoded (player/colour_plan.h), the native build's first start (native/first_start.h: a copy of the other
// V7's settings and sources, the originals only read) and the HDR output setting. The picture itself: tests/native-lab,
// tests/ui-preview/compare_native.py, and the whole player in tests/native-lab/simconsole.

#include <cstdlib>
#include <string>

#include "check.h"
#include "../../src/native/first_start.h"
#include "../../src/platform/fs.h"
#include "../../src/player/colour_plan.h"
#include "../../src/storage/settings_store.h"

namespace {
    colourplan::Params film(const char *pixfmt, int w, int h, const char *gamma = "bt.1886") {
        colourplan::Params p;
        p.pixfmt = pixfmt, p.levels = "limited", p.gamma = gamma, p.light = "display", p.peak = 1;
        const bool hdr = p.gamma == "pq" || p.gamma == "hlg";
        p.matrix = hdr ? "bt.2020-ncl" : "bt.709", p.primaries = hdr ? "bt.2020" : "bt.709";
        if (p.gamma == "pq") p.peak = 1000 / 203.0;
        if (p.gamma == "hlg") p.light = "hlg";
        p.width = w, p.height = h, p.fps = 24;
        return p;
    }

    void testDirect() {
        using namespace colourplan;
        // no processing: every picture as decoded, whatever its size; the compositor does its colours
        for (const char *gamma: {"bt.1886", "pq", "hlg"}) {
            for (bool hdrOutput: {false, true}) {
                const Params p = film("yuv420p10", 3840, 2160, gamma);
                const Plan plan = nativePlan(p, false, true, hdrOutput);
                CHECK(plan.direct && !plan.fit && !plan.cpuFit && !plan.convert && !plan.gpu && !plan.reduce);
                CHECK(plan.mapFilter.empty() && plan.tagFilter.empty());
                CHECK(planOutput(plan, p));   // its own picture ends the start's wait
                CHECK(directPlan(p, hdrOutput) == plan);
            }
        }
        // NATIVE5: with the processing, still the compositor's colours (NATIVE4 sent these through v7colour's mpv-like
        // mapping, or left the processing out): only made 8-bit 4:2:0 of at most 1920x1088, the signal untouched
        for (bool hdrOutput: {false, true}) {
            for (const char *gamma: {"bt.1886", "pq", "hlg"}) {
                // 4K: halved on the graphics processor, plain (no colour step), 10 -> 8 bits
                const Plan big = nativePlan(film("yuv420p10", 3840, 2160, gamma), true, true, hdrOutput);
                CHECK(big.direct && big.fit && big.gpu && big.reduce && !big.convert && big.tagFilter.empty());
                CHECK(big.fitWidth == 1920 && big.fitHeight == 1080);
                CHECK(big.mapFilter.find(":fit=1:plain=1") != std::string::npos);
                CHECK(big.mapFilter.find(std::string("gamma=") + gamma) != std::string::npos);
                Params out = film("yuv420p", 1920, 1080, gamma);
                CHECK(planOutput(big, out));
                CHECK(!planOutput(big, film("yuv420p10", 3840, 2160, gamma)));   // the decoder's own: the wait goes on
                CHECK(!planOutput(big, film("yuv420p10", 1920, 1080, gamma)));
                // 1080p 10-bit: 8 bits on the graphics processor, plain, the same size
                const Plan hd = nativePlan(film("yuv420p10", 1920, 1080, gamma), true, true, hdrOutput);
                CHECK(hd.direct && !hd.fit && hd.gpu && hd.reduce && !hd.convert && hd.tagFilter.empty());
                CHECK(hd.mapFilter.find(":plain=1") != std::string::npos && hd.mapFilter.find("fit=1") == std::string::npos);
                CHECK(planOutput(hd, out) && !planOutput(hd, film("yuv420p10", 1920, 1080, gamma)));
                // without the graphics processor's converter: FFmpeg on the processor, still no colour step
                const Plan cpu = nativePlan(film("yuv420p10", 3840, 2160, gamma), true, false, hdrOutput);
                CHECK(cpu.cpuFit && cpu.reduce && cpu.mapFilter.empty() && cpu.tagFilter.empty());
                CHECK(cpu.convertFilter.find("format=yuv420p") != std::string::npos && cpu.convertFilter.find("colorspace") == std::string::npos);
                const Plan cpuHd = nativePlan(film("yuv420p10", 1920, 1080, gamma), true, false, hdrOutput);
                CHECK(cpuHd.convertFilter == "format=yuv420p" && cpuHd.reduce && cpuHd.mapFilter.empty() && cpuHd.tagFilter.empty());
            }
            // an 8-bit 4:2:0 picture of 1080p goes to the processing as it is, whatever its colours
            for (const char *gamma: {"bt.1886", "pq", "hlg"}) {
                const Plan p8 = nativePlan(film("yuv420p", 1920, 1080, gamma), true, true, hdrOutput);
                CHECK(p8.direct && !p8.reduce && !p8.convert && p8.mapFilter.empty() && p8.tagFilter.empty());
            }
            Params p3 = film("yuv420p", 1920, 1080);
            p3.primaries = "display-p3";
            const Plan wide = nativePlan(p3, true, true, hdrOutput);
            CHECK(wide.mapFilter.empty() && wide.kind == Kind::Mapped);   // the compositor maps its primaries
            CHECK(wide.summary.find("display-p3") != std::string::npos);
        }
        // 8-bit 4K: halved (NG28's plain fit, as before)
        CHECK(nativePlan(film("yuv420p", 3840, 2160), true, true, false).fit);
        // layouts the processing does not take: FFmpeg makes 8-bit 4:2:0 (nv12 would pass the processing untouched)
        CHECK(nativePlan(film("nv12", 1920, 1080), true, true, false).convertFilter == "format=yuv420p");
        CHECK(nativePlan(film("yuv422p10", 1920, 1080), true, true, false).convertFilter == "format=yuv420p");
        CHECK(nativePlan(Params(), true, true, false).summary == "unknown");   // nothing known yet

        // layouts the compositor does not read are converted, with their depth kept
        CHECK(!composable(film("yuv422p10", 1920, 1080)) && composable(film("nv12", 1920, 1080)) && composable(film("p010", 1920, 1080)));
        CHECK_EQ(directPlan(film("yuv422p10", 1920, 1080), false).convertFilter, std::string("format=yuv420p10"));
        CHECK_EQ(directPlan(film("yuv444p", 1920, 1080), false).convertFilter, std::string("format=yuv420p"));
        CHECK(!planOutput(directPlan(film("yuv444p", 1920, 1080), false), film("yuv444p", 1920, 1080)));   // the wait goes on
        Params rgb = film("gbrp", 1280, 720);
        rgb.matrix = "rgb", rgb.levels = "full";
        CHECK(directPlan(rgb, false).convertFilter.find("out_color_matrix=bt709") != std::string::npos);

        // what the technical information says
        CHECK(directPlan(film("yuv420p10", 3840, 1600, "pq"), true).summary.find("to HDR10 output") != std::string::npos);
        CHECK(directPlan(film("yuv420p10", 3840, 1600, "pq"), false).summary.find("tone mapped to SDR for 1000 nit, hue kept") != std::string::npos);
        Params bare = film("yuv420p10", 3840, 1600, "pq");
        bare.peak = PQ_PEAK;   // mpv's peak without metadata: the compositor assumes a 1000 nit master
        CHECK(directPlan(bare, false).summary.find("for 1000 nit (no metadata)") != std::string::npos);
        CHECK(nativePlan(film("yuv420p10", 3840, 2160, "pq"), true, true, false).summary.find("colours untouched") != std::string::npos);
    }

    std::string read(const std::string &path) {
        std::string text;
        fs::readFile(path, text, 1u << 20);
        return text;
    }

    void testFirstStart() {
        const char *base = std::getenv("PS4IPTV_TEST_TMP");
        const std::string root = fs::join(base ? base : ".", "native-first-start");
        CHECK(std::system(("rm -rf '" + root + "'").c_str()) == 0);
        const std::string from = root + "/PS4IPTV", to = root + "/V7NATIVE";
        CHECK(fs::ensureDir(root));
        CHECK(!native::firststart::import(from, to).tried && !fs::exists(to));   // no other V7: nothing made

        CHECK(fs::ensureDir(from + "/stremio") && fs::ensureDir(from + "/logs") && fs::ensureDir(from + "/downloads"));
        for (const char *name: {"settings.json", "profiles.json", "favorites.json", "stremio/account.json", "logs/log.txt",
                                "downloads/film.mkv", "hwdec_session.txt"}) {
            CHECK(fs::writeFileReplace(from + "/" + name, std::string("content of ") + name));
        }
        CHECK(fs::ensureDir(from + "/playlists") && fs::writeFileReplace(from + "/playlists/mine.m3u", "#EXTM3U"));
        CHECK(fs::writeFileReplace(from + "/history.json", "{\"playlistUrl\":\"" + from + "/playlists/mine.m3u\",\"server\":\"http://host/playlists/\"}"));
        const auto first = native::firststart::import(from, to);
        CHECK(first.tried);
        CHECK_EQ(first.copied, 6);
        CHECK_EQ(first.failed, 0);
        CHECK_EQ(read(to + "/profiles.json"), std::string("content of profiles.json"));
        CHECK_EQ(read(to + "/stremio/account.json"), std::string("content of stremio/account.json"));
        // a source that is a playlist file points at its copy, everything else is as it was
        CHECK_EQ(read(to + "/history.json"), "{\"playlistUrl\":\"" + to + "/playlists/mine.m3u\",\"server\":\"http://host/playlists/\"}");
        CHECK_EQ(read(to + "/playlists/mine.m3u"), std::string("#EXTM3U"));
        // no logs, no downloads, no crash marker of the other program
        CHECK(!fs::exists(to + "/logs/log.txt") && !fs::exists(to + "/downloads/film.mkv") && !fs::exists(to + "/hwdec_session.txt"));

        // later starts keep what this folder has; the originals are as they were
        CHECK(fs::writeFileReplace(to + "/settings.json", "changed here"));
        CHECK(!native::firststart::import(from, to).tried);
        CHECK_EQ(read(to + "/settings.json"), std::string("changed here"));
        CHECK_EQ(read(from + "/settings.json"), std::string("content of settings.json"));
        CHECK(!native::firststart::import(from, from).tried);
    }

#if V7_NATIVE   // (the setting exists in that build only: HOST_TEST_FLAGS=-DV7_NATIVE=1)
    void testSetting() {
        const char *base = std::getenv("PS4IPTV_TEST_TMP");
        const std::string dir = fs::join(base ? base : ".", "native-setting") + "/";
        CHECK(std::system(("rm -rf '" + dir + "'").c_str()) == 0);
        CHECK(fs::ensureDir(dir));
        {
            SettingsStore s(dir);
            s.load();
            CHECK(s.save());
        }
        // NATIVE5: HDR is automatic; a NATIVE3/4 settings file's choice is neither read nor written again
        std::string text;
        CHECK(fs::readFile(dir + "settings.json", text, 1 << 20));
        CHECK(text.find("hdrOutput") == std::string::npos);
        CHECK(fs::writeFileReplace(dir + "settings.json", "{\"hdrOutputMode\": 2, \"hdrOutput\": true}"));
        SettingsStore again(dir);
        again.load();
        CHECK(again.save());
        CHECK(fs::readFile(dir + "settings.json", text, 1 << 20));
        CHECK(text.find("hdrOutput") == std::string::npos);
    }
#endif
}

TEST(native_direct_plan) { testDirect(); }

TEST(native_first_start) { testFirstStart(); }

#if V7_NATIVE
TEST(native_hdr_automatic) { testSetting(); }
#endif

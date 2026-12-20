// NEXT1-FIX1 F7: what a too-large-to-halve picture (4096x2160 10-bit, the DCI step) costs on the processor in the
// console's mpv 0.34.1 + FFmpeg 5.0, untimed (as fast as it goes), with
//   decode     no filter, any format (vo null): the decoder alone
//   autoconv   mpv's own format filter to 8-bit 4:2:0 at full size: what the renderer forces on the console today
//   fit        lavfi=[scale=1920:1012:flags=bilinear,format=yuv420p] (colour_plan.h's CPU fit), graph threads auto
//   fit-tN     the same with the graph's threads given (o=[threads=N]): the console's av_cpu_count is not known
// Prints pictures and wall seconds per variant. Usage: fitbench <file> [pictures] [vd-threads]
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "libmpv/client.h"

namespace {
    double run(const char *file, const std::string &vf, int pictures, const char *vdThreads, int &shown) {
        mpv_handle *m = mpv_create();
        mpv_set_option_string(m, "vo", "null");
        mpv_set_option_string(m, "ao", "null");
        mpv_set_option_string(m, "audio", "no");
        mpv_set_option_string(m, "untimed", "yes");
        mpv_set_option_string(m, "video-sync", "audio");
        mpv_set_option_string(m, "vd-lavc-threads", vdThreads);
        mpv_set_option_string(m, "hwdec", "no");
        mpv_set_option_string(m, "frames", std::to_string(pictures).c_str());
        mpv_set_option_string(m, "terminal", "no");
        if (!vf.empty() && mpv_set_option_string(m, "vf", vf.c_str()) < 0) {
            fprintf(stderr, "vf refused: %s\n", vf.c_str());
            mpv_terminate_destroy(m);
            return -1;
        }
        if (mpv_initialize(m) < 0) {
            return -1;
        }
        const char *cmd[] = {"loadfile", file, nullptr};
        mpv_command(m, cmd);
        auto t0 = std::chrono::steady_clock::now();
        bool started = false;
        for (;;) {
            mpv_event *e = mpv_wait_event(m, 30);
            if (e->event_id == MPV_EVENT_PLAYBACK_RESTART && !started) {
                started = true;
                t0 = std::chrono::steady_clock::now();   // after opening and the first picture
            }
            if (e->event_id == MPV_EVENT_END_FILE || e->event_id == MPV_EVENT_SHUTDOWN || e->event_id == MPV_EVENT_NONE) {
                break;
            }
        }
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        int64_t drops = 0;
        mpv_get_property(m, "frame-drop-count", MPV_FORMAT_INT64, &drops);
        shown = pictures;
        mpv_terminate_destroy(m);
        return s;
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: fitbench <file> [pictures] [vd-threads]\n");
        return 2;
    }
    const int pictures = argc > 2 ? atoi(argv[2]) : 120;
    const char *vdThreads = argc > 3 ? argv[3] : "6";
    const std::string fit = "scale=w=1920:h=1012:flags=bilinear,format=yuv420p";
    const std::vector<std::pair<std::string, std::string>> variants = {
        {"decode", ""},
        {"autoconv", "format=yuv420p"},
        {"fit", "lavfi=[" + fit + "]"},
        {"fit-t1", "lavfi=graph=[" + fit + "]:o=[threads=1]"},
        {"fit-t2", "lavfi=graph=[" + fit + "]:o=[threads=2]"},
        {"fit-t4", "lavfi=graph=[" + fit + "]:o=[threads=4]"},
    };
    double base = 0;
    for (const auto &v: variants) {
        int shown = 0;
        const double s = run(argv[1], v.second, pictures, vdThreads, shown);
        if (v.first == "decode") {
            base = s;
        }
        printf("%-9s %3d pictures %7.3f s  %6.2f fps  %+7.2f ms a picture over decoding  vf=%s\n", v.first.c_str(), shown,
               s, s > 0 ? shown / s : 0.0, s > 0 && base > 0 ? (s - base) * 1000 / shown : 0.0,
               v.second.empty() ? "-" : v.second.c_str());
        fflush(stdout);
    }
    return 0;
}

// NEXT1-FIX1 F5: how a read-ahead configuration behaves on a controlled network, in the console's mpv 0.34.1 + FFmpeg
// 5.0 (host build), in real time (vo / ao null). Every 0.25 s: the position, mpv's demuxer cache (seconds and bytes
// ahead, the input rate) and whether playback waits for data; the process's resident memory.
// Prints one summary line: time to the first picture, the waits (count, total and longest seconds), the seconds and
// bytes ahead reached, resident memory (peak growth), the pictures dropped.
//   preload <url> <seconds> <label> [mpv option=value ...]
// The options are the console's Balanced film options (player/stability.cpp vodOptions, decoder queue) unless given.
// With policy=next1 / policy=fix1 the console's own adaptive buffering (player/buffer_policy.cpp, Kind::Vod, Balanced)
// runs as Playback::applyBuffering runs it, every 0.25 s (cache-secs and cache-pause-wait; fix1 also demuxer-max-bytes,
// next1 leaves the memory at the preset's 96 MiB as NEXT1 did); it starts from the preset's 30 s read-ahead.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "libmpv/client.h"
#include "player/buffer_policy.h"
#include "player/buffer_state.h"

namespace {
    long rssKiB() {
        std::ifstream f("/proc/self/status");
        std::string line;
        while (std::getline(f, line)) {
            if (line.rfind("VmRSS:", 0) == 0) {
                return atol(line.c_str() + 6);
            }
        }
        return 0;
    }

    double nodeDouble(const mpv_node &map, const char *key) {
        if (map.format != MPV_FORMAT_NODE_MAP) {
            return -1;
        }
        for (int i = 0; i < map.u.list->num; i++) {
            if (strcmp(map.u.list->keys[i], key) == 0) {
                const mpv_node &v = map.u.list->values[i];
                return v.format == MPV_FORMAT_DOUBLE ? v.u.double_ : v.format == MPV_FORMAT_INT64 ? (double) v.u.int64 : -1;
            }
        }
        return -1;
    }
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: preload <url> <seconds> <label> [option=value ...]\n");
        return 2;
    }
    const double runFor = atof(argv[2]);
    std::map<std::string, std::string> opts = {
        {"cache", "yes"}, {"cache-secs", "120"}, {"demuxer-max-bytes", "96MiB"}, {"demuxer-max-back-bytes", "18MiB"},
        {"cache-pause", "yes"}, {"cache-pause-initial", "yes"}, {"cache-pause-wait", "3"}, {"network-timeout", "15"},
        {"stream-lavf-o", "reconnect=1,reconnect_streamed=1,reconnect_on_network_error=1,reconnect_delay_max=4"},
        {"vd-queue-enable", "yes"}, {"vd-queue-max-samples", "12"}, {"vd-queue-max-bytes", "48MiB"},
        {"vd-queue-max-secs", "0.6"}, {"vd-lavc-threads", "4"}, {"hwdec", "no"}, {"vo", "null"}, {"ao", "null"},
        {"video-sync", "audio"}, {"terminal", "no"}, {"user-agent", "V7-test"}};
    std::string policy;
    for (int i = 4; i < argc; i++) {
        const char *eq = strchr(argv[i], '=');
        if (eq != nullptr && std::string(argv[i], eq - argv[i]) == "policy") {
            policy = eq + 1;
        } else if (eq != nullptr) {
            opts[std::string(argv[i], eq - argv[i])] = eq + 1;
        }
    }
    bufferpolicy::Adaptive adapt;
    if (!policy.empty()) {
        opts["cache-secs"] = "30";   // the preset's start (bufferpolicy::startOptions)
    }
    mpv_handle *m = mpv_create();
    for (const auto &o: opts) {
        if (mpv_set_option_string(m, o.first.c_str(), o.second.c_str()) < 0) {
            fprintf(stderr, "option refused: %s=%s\n", o.first.c_str(), o.second.c_str());
            return 1;
        }
    }
    if (mpv_initialize(m) < 0) {
        return 1;
    }
    const long rss0 = rssKiB();
    const char *cmd[] = {"loadfile", argv[1], nullptr};
    mpv_command(m, cmd);
    adapt.begin(bufferpolicy::Kind::Vod, StabilityPreset::Balanced, 0);
    int bytesChanges = 0;
    const auto t0 = std::chrono::steady_clock::now();
    auto since = [&t0]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    double firstPicture = -1, waitStart = -1, waitTotal = 0, waitLongest = 0, aheadMax = 0, bytesMax = 0, lastPos = 0;
    double inputSum = 0;
    int waits = 0, inputN = 0;
    long rssPeak = rss0;
    bool ended = false;
    double next = 0;
    while (!ended && since() < runFor) {
        mpv_event *e = mpv_wait_event(m, 0.05);
        if (e->event_id == MPV_EVENT_END_FILE || e->event_id == MPV_EVENT_SHUTDOWN) {
            ended = true;
        }
        if (since() < next) {
            continue;
        }
        next = since() + 0.25;
        int paused = 0;
        mpv_get_property(m, "paused-for-cache", MPV_FORMAT_FLAG, &paused);
        double pos = -1;
        if (firstPicture < 0 && !paused && mpv_get_property(m, "time-pos", MPV_FORMAT_DOUBLE, &pos) >= 0 && pos > 0.05) {
            firstPicture = since();   // playing: the position moves (the first wait for data is the start, not a wait)
        }
        const bool waiting = firstPicture >= 0 && paused;
        if (waiting && waitStart < 0) {
            waitStart = since();
            waits++;
        } else if (!waiting && waitStart >= 0) {
            const double d = since() - waitStart;
            waitTotal += d;
            waitLongest = std::max(waitLongest, d);
            waitStart = -1;
        }
        mpv_node st;
        if (mpv_get_property(m, "demuxer-cache-state", MPV_FORMAT_NODE, &st) >= 0) {
            if (!policy.empty()) {
                bufferpolicy::Sample sm;
                sm.now = since();
                mpv_get_property(m, "time-pos", MPV_FORMAT_DOUBLE, &sm.position);
                sm.started = firstPicture >= 0;
                sm.cachePaused = paused;
                bufferstate::fromNode(st, sm.cache);
                mpv_get_property(m, "video-bitrate", MPV_FORMAT_DOUBLE, &sm.videoBitrate);
                int64_t dr = 0;
                mpv_get_property(m, "frame-drop-count", MPV_FORMAT_INT64, &dr);
                sm.dropped = dr;
                const bufferpolicy::Decision d = adapt.update(sm);
                if (d.readaheadChanged) {
                    double v = d.readahead;
                    mpv_set_property(m, "cache-secs", MPV_FORMAT_DOUBLE, &v);
                }
                if (d.waitChanged) {
                    double v = d.wait;
                    mpv_set_property(m, "cache-pause-wait", MPV_FORMAT_DOUBLE, &v);
                }
                if (d.bytesChanged && policy == "fix1") {
                    const std::string b = std::to_string(d.maxBytes);
                    mpv_set_property_string(m, "demuxer-max-bytes", b.c_str());
                    bytesChanges++;
                }
            }
            aheadMax = std::max(aheadMax, nodeDouble(st, "cache-duration"));
            bytesMax = std::max(bytesMax, nodeDouble(st, "fw-bytes"));
            const double in = nodeDouble(st, "raw-input-rate");
            if (in > 0) {
                inputSum += in;
                inputN++;
            }
            mpv_free_node_contents(&st);
        }
        mpv_get_property(m, "time-pos", MPV_FORMAT_DOUBLE, &lastPos);
        rssPeak = std::max(rssPeak, rssKiB());
    }
    if (waitStart >= 0) {
        const double d = since() - waitStart;
        waitTotal += d;
        waitLongest = std::max(waitLongest, d);
    }
    int64_t drops = 0;
    mpv_get_property(m, "frame-drop-count", MPV_FORMAT_INT64, &drops);
    printf("%-34s first %5.2f s | waits %2d total %5.1f s longest %5.1f s | ahead max %5.1f s %6.1f MiB | input %5.1f "
           "Mbit/s | played to %5.1f s | RSS +%4ld MiB | drops %lld\n",
           argv[3], firstPicture, waits, waitTotal, waitLongest, aheadMax, bytesMax / 1048576.0,
           inputN > 0 ? inputSum / inputN * 8 / 1e6 : 0.0, lastPos, (rssPeak - rss0) / 1024, (long long) drops);
    if (!policy.empty()) {
        printf("    policy %s: %s; memory changes %d\n", policy.c_str(), adapt.summary().c_str(), bytesChanges);
    }
    fflush(stdout);
    mpv_terminate_destroy(m);
    return 0;
}

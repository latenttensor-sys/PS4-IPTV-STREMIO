// SPDX-License-Identifier: GPL-3.0-only
// The native lab's records: a durable log (every line written and synced before the next call: a crash leaves the
// last BEFORE line), mirrored to the USB stick, and a journal of steps (BEGIN / END) that survives a crash: a step that
// began and never ended is INTERRUPTED on the next launch and never tried again (quarantine); the others go on.
#pragma once

#include <map>
#include <string>
#include <vector>

namespace lab {

    // /data/V7NAT/<title>-runNNNNNN.log and the same name on the first USB stick that takes it
    bool start(const char *title, const char *build);

    bool log(const char *format, ...) __attribute__((format(printf, 1, 2)));

    const std::string &usbRoot();   // "" without a stick

    const std::string &logName();

    // a whole file next to the log (internal and USB); never overwrites
    bool saveFile(const std::string &name, const std::string &content);

    struct Step {
        enum State { NotRun, Begun, Done } state = NotRun;
        std::string result;   // PASS / FAIL / SKIP / INTERRUPTED ... + detail
    };

    class Journal {
    public:
        bool load(const char *title);

        Step get(const std::string &name) const;

        bool begin(const std::string &name);

        bool end(const std::string &name, const std::string &result);

        // steps that began on an earlier launch and never ended: marked INTERRUPTED (returns their names)
        std::vector<std::string> quarantine();

        const std::vector<std::string> &order() const { return seen; }

    private:
        std::string path;
        std::map<std::string, Step> steps;
        std::vector<std::string> seen;

        bool append(const std::string &line);
    };

    double now();   // seconds, process time
}

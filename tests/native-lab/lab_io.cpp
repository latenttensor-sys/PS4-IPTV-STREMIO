// SPDX-License-Identifier: GPL-3.0-only
#include "lab_io.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __PS4__
#include <orbis/libkernel.h>

#include "../../src/native/heap_ps4.h"
#else
#include <chrono>
#include <cstdlib>
#endif

namespace lab {

    void heapText(char *out, size_t size);

    namespace {
        std::string dataDir = "/data/V7NAT/", runName, usb, usbPath;
        int fd = -1, usbFd = -1;
        unsigned sequence = 0;

        bool durable(int file, const char *p, size_t n) {
            while (n > 0) {
                const ssize_t w = write(file, p, n);
                if (w <= 0) {
                    return false;
                }
                p += w;
                n -= (size_t) w;
            }
            return fsync(file) == 0;
        }

        int createNew(const char *path) { return ::open(path, O_WRONLY | O_CREAT | O_EXCL, 0666); }

        int createNew(const std::string &path) { return createNew(path.c_str()); }
    }

#ifdef __PS4__
    void heapText(char *out, size_t size) {   // no allocation
        static const char *const names[] = {"none", "system flexible memory (gde)", "direct memory", "flexible memory",
                                            "STATIC BLOCK ONLY"};
        const V7HeapState &h = v7_heap_state;
        snprintf(out, size - 1, "HEAP %s, %u MiB; direct memory of the process %u MiB; rc reserve 0x%08x system-flexible "
                 "0x%08x allocate 0x%08x map 0x%08x flexible 0x%08x refused 0x%x", names[h.source <= 4 ? h.source : 0],
                 (unsigned) (h.bytes >> 20), (unsigned) (h.directTotal >> 20), (unsigned) h.rcReserve,
                 (unsigned) h.rcSystemFlexible, (unsigned) h.rcAllocate, (unsigned) h.rcMap, (unsigned) h.rcFlexible,
                 (unsigned) h.refused);
    }
#else
    void heapText(char *out, size_t size) { snprintf(out, size, "HEAP of the PC"); }
#endif

    double now() {
#ifdef __PS4__
        return (double) sceKernelGetProcessTime() / 1e6;
#else
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
    }

    bool start(const char *title, const char *build) {
#ifndef __PS4__
        if (const char *dir = getenv("V7_NATIVE_DATA")) {
            dataDir = std::string(dir) + "/";
        }
#endif
        mkdir(dataDir.c_str(), 0777);
        // the first lines need no allocation: fixed buffers until both files are open and START is on them
        static char name[96], path[512], root[24];
        for (unsigned run = 1; run < 100000 && fd < 0; run++) {
            snprintf(name, sizeof(name), "V7-NATIVE-%s-run%06u.log", title, run);
            snprintf(path, sizeof(path), "%s%s", dataDir.c_str(), name);
            fd = createNew(path);
            if (fd < 0 && access(path, F_OK) != 0) {
                break;   // not there and not creatable: perhaps the stick works
            }
        }
        for (int i = 0; i < 8 && usbFd < 0; i++) {
            snprintf(root, sizeof(root), "/usb%d/", i);
            snprintf(path, sizeof(path), "%s%s", root, name);
            usbFd = createNew(path);
        }
        if (fd < 0 && usbFd < 0) {
            return false;
        }
        log("START V7 Native Lab %s, build %s (%s %s)", title, build, __DATE__, __TIME__);
        log("USB mirror: %s", usbFd < 0 ? "none (the log stays in /data/V7NAT: FTP)" : root);
        char heap[320];
        heapText(heap, sizeof(heap));
        log("%s", heap);
        runName = name;   // from here on the heap is used
        if (usbFd >= 0) {
            usb = root;
        }
        return true;
    }

    bool log(const char *format, ...) {
        char line[1200];
        const int prefix = snprintf(line, sizeof(line), "%05u t=%.3f ", ++sequence, now());
        va_list args;
        va_start(args, format);
        int n = vsnprintf(line + prefix, sizeof(line) - (size_t) prefix - 2, format, args);
        va_end(args);
        if (n < 0 || (size_t) n >= sizeof(line) - (size_t) prefix - 2) {
            n = (int) (sizeof(line) - (size_t) prefix - 3);
        }
        size_t length = (size_t) prefix + (size_t) n;
        line[length++] = '\n';
#ifndef __PS4__
        if (getenv("V7_NATIVE_ECHO")) {
            fwrite(line, 1, length, stdout);
        }
#endif
        bool ok = fd >= 0 && durable(fd, line, length);
        if (fd < 0 && usbFd >= 0) ok = true;   // the stick alone
        if (usbFd >= 0 && !durable(usbFd, line, length)) {
            close(usbFd);
            usbFd = -1;
        }
        return ok;
    }

    const std::string &usbRoot() { return usb; }

    const std::string &logName() { return runName; }

    bool saveFile(const std::string &name, const std::string &content) {
        bool ok = false;
        for (const std::string &dir: {dataDir, usb}) {
            if (dir.empty()) {
                continue;
            }
            const int f = createNew(dir + name);
            if (f >= 0) {
                ok = durable(f, content.data(), content.size()) || ok;
                close(f);
            }
        }
        return ok;
    }

    bool Journal::load(const char *title) {
        path = dataDir + "V7-NATIVE-" + title + "-journal.txt";
        FILE *f = fopen(path.c_str(), "r");
        if (f != nullptr) {
            static char line[32768];   // 4K results are long
            while (fgets(line, sizeof(line), f)) {
                line[strcspn(line, "\r\n")] = 0;
                const char *space = strchr(line, ' ');
                if (space == nullptr) {
                    continue;
                }
                const std::string kind(line, (size_t) (space - line)), rest(space + 1);
                const size_t sep = rest.find(' ');
                const std::string name = rest.substr(0, sep);
                if (kind == "BEGIN") {
                    if (!steps.count(name)) {
                        seen.push_back(name);
                    }
                    steps[name].state = Step::Begun;
                } else if (kind == "END") {
                    steps[name].state = Step::Done;
                    steps[name].result = sep == std::string::npos ? "" : rest.substr(sep + 1);
                }
            }
            fclose(f);
        }
        return append("LAUNCH " + runName);
    }

    Step Journal::get(const std::string &name) const {
        const auto it = steps.find(name);
        return it == steps.end() ? Step() : it->second;
    }

    bool Journal::append(const std::string &line) {
        const int f = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0666);
        if (f < 0) {
            return false;
        }
        const std::string text = line + "\n";
        const bool ok = durable(f, text.data(), text.size());
        close(f);
        return ok;
    }

    bool Journal::begin(const std::string &name) {
        if (!steps.count(name)) {
            seen.push_back(name);
        }
        steps[name].state = Step::Begun;
        log("STEP BEGIN %s", name.c_str());
        return append("BEGIN " + name);
    }

    bool Journal::end(const std::string &name, const std::string &result) {
        steps[name].state = Step::Done;
        steps[name].result = result;
        log("STEP END %s %s", name.c_str(), result.substr(0, 900).c_str());
        for (size_t at = 900; at < result.size(); at += 900) {
            log("STEP END %s ... %s", name.c_str(), result.substr(at, 900).c_str());
        }
        std::string flat = result;
        for (char &c: flat) {
            if (c == '\n' || c == '\r') c = ' ';
        }
        return append("END " + name + " " + flat);
    }

    std::vector<std::string> Journal::quarantine() {
        std::vector<std::string> out;
        for (const std::string &name: seen) {
            if (steps[name].state == Step::Begun) {
                end(name, "INTERRUPTED (the process ended inside this step on an earlier launch; not tried again)");
                out.push_back(name);
            }
        }
        return out;
    }
}

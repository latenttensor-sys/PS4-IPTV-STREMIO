/* SPDX-License-Identifier: GPL-3.0-only
 * NEXT2 §2 Hardware Lab, memory profiles (VLAB00001-00004). One binary, four package profiles (CMakeLists.txt):
 * what direct / flexible memory the system gives a process of each profile, and whether Piglet (the GL renderer V7
 * uses) starts under it. No decoder, no network, no V7 code, no user data. Logs: /data/V7LAB/ and the USB stick.
 * Log transport adapted from tests/hwdec-standalone (same project, GPL-3.0).
 *
 * NEXT4 §3 (NEXT3 console: B died at SDL_Init, C left no log at all, D died right after "USB mirror /usb0", i.e. in
 * the history export or the first system call; docs/v7-next4/NEXT3-CONSOLE-RESULTS.md §3):
 *   - a breadcrumb before main (a constructor, /data/V7LAB/V7-LAB-<title>-boot.txt): no line there = the process died
 *     before any of its own code ran (C's flexible request is read by the system at process creation);
 *   - no history export (earlier logs stay in /data/V7LAB/: FTP);
 *   - one BEFORE / AFTER line around every system call;
 *   - the memory measurement first, complete and saved on its own (MEMORY STAGE COMPLETE);
 *   - the renderer last and optional: its module is looked up and loaded step by step before SDL_Init, SDL's own log
 *     goes to the lab's log, and a run that died in it last time skips it (GRAPHICS QUARANTINED) and closes normally;
 *   - the system's app exit (sceSystemServiceLoadExec("exit")) on every path the lab controls.
 */
#include <orbis/libkernel.h>
#include <orbis/SystemService.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengles2.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifndef LAB_TITLE_ID
#error LAB_TITLE_ID
#endif
#ifndef LAB_PROFILE
#error LAB_PROFILE
#endif

static const char *data_dir = "/data/V7LAB";
static int log_fd = -1, usb_fd = -1, log_ok = 1;
static char usb_root[160], log_name[128];
static unsigned sequence;

static int durable_write(int fd, const char *p, size_t n) {
    while (n) {
        int64_t count = (int64_t) sceKernelWrite(fd, p, n);
        if (count <= 0 || (uint64_t) count > n) return 0;
        p += count;
        n -= (size_t) count;
    }
    return sceKernelFsync(fd) == 0;
}

static int lab_log(const char *format, ...) {
    char line[1024];
    int prefix = snprintf(line, sizeof(line), "%05u ", ++sequence);
    va_list args;
    va_start(args, format);
    int n = vsnprintf(line + prefix, sizeof(line) - (size_t) prefix - 2, format, args);
    va_end(args);
    if (n < 0 || (size_t) n >= sizeof(line) - (size_t) prefix - 2) n = (int) (sizeof(line) - (size_t) prefix - 3);
    size_t length = (size_t) prefix + (size_t) n;
    line[length++] = '\n';
    if (log_fd < 0 || !durable_write(log_fd, line, length)) log_ok = 0;
    if (usb_fd >= 0 && !durable_write(usb_fd, line, length)) {
        sceKernelClose(usb_fd);
        usb_fd = -1;
    }
    return log_ok;
}

static int new_file(const char *path) { return sceKernelOpen(path, O_WRONLY | O_CREAT | O_EXCL, 0666); }

static void find_usb(void) {
    for (int i = 0; i < 8; ++i) {
        char base[32], path[200];
        snprintf(base, sizeof(base), "/usb%d", i);
        snprintf(path, sizeof(path), "%s/%s", base, log_name);
        int fd = new_file(path);
        if (fd >= 0) {
            usb_fd = fd;
            strcpy(usb_root, base);
            return;
        }
    }
}

/* NEXT4: a line in /data/V7LAB/V7-LAB-<title>-boot.txt from a constructor, before main and before the log exists */
__attribute__((constructor)) static void boot_breadcrumb(void) {
    sceKernelMkdir(data_dir, 0777);
    int fd = sceKernelOpen("/data/V7LAB/V7-LAB-" LAB_TITLE_ID "-boot.txt", O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd < 0) return;
    static const char line[] = "constructor reached (before main), profile " LAB_PROFILE "\n";
    durable_write(fd, line, sizeof(line) - 1);
    sceKernelClose(fd);
}

static int start_log(void) {
    sceKernelMkdir(data_dir, 0777);
    char path[320];
    for (unsigned run = 1; run <= 100000; ++run) {
        snprintf(log_name, sizeof(log_name), "V7-LAB-%s-run%06u.log", LAB_TITLE_ID, run);
        snprintf(path, sizeof(path), "%s/%s", data_dir, log_name);
        log_fd = new_file(path);
        if (log_fd >= 0) break;
        int existing = sceKernelOpen(path, O_RDONLY, 0);
        if (existing < 0) return 0;
        sceKernelClose(existing);
    }
    if (log_fd < 0) return 0;
    find_usb();
    lab_log("START V7 Hardware Lab, memory profiles; title %s; profile %s; built %s %s", LAB_TITLE_ID, LAB_PROFILE,
            __DATE__, __TIME__);
    lab_log("USB mirror %s", usb_fd >= 0 ? usb_root : "unavailable (the internal log stays in /data/V7LAB)");
    lab_log("NEXT4: no history export (earlier logs stay in /data/V7LAB/)");
    return log_ok;
}

/* OpenOrbis declares these two as returning values; both give their results through pointers (V7's
 * src/platform/system_info.cpp, console-run since HWDEC-1-FIX1) */
typedef int32_t (*DirectFree)(off_t, off_t, size_t, off_t *, size_t *);
typedef int32_t (*FlexibleFree)(size_t *);
typedef void *(*ProcParam)(void);

static void memory_line(const char *when) {
    off_t at = 0;
    size_t largest = 0, flexible = 0;
    lab_log("BEFORE sceKernelGetDirectMemorySize (%s)", when);
    const size_t total = sceKernelGetDirectMemorySize();
    lab_log("BEFORE sceKernelAvailableDirectMemorySize");
    int rd = ((DirectFree) (void *) sceKernelAvailableDirectMemorySize)(0, (off_t) total, 0x4000, &at, &largest);
    lab_log("BEFORE sceKernelAvailableFlexibleMemorySize");
    int rf = ((FlexibleFree) (void *) sceKernelAvailableFlexibleMemorySize)(&flexible);
    lab_log("MEMORY %s: direct total %zu MiB (0x%zx); largest free direct %zu MiB (rc 0x%08x); free flexible %zu MiB "
            "(rc 0x%08x)", when, total >> 20, total, largest >> 20, (unsigned) rd, flexible >> 20, (unsigned) rf);
}

/* how much direct memory this process can really take: allocate (never map) in shrinking pieces, then release all */
enum { MAX_PIECES = 512 };
static void direct_sweep(const char *when) {
    static off_t starts[MAX_PIECES];
    static size_t sizes[MAX_PIECES];
    const size_t steps[] = {(size_t) 256 << 20, (size_t) 64 << 20, (size_t) 8 << 20, (size_t) 1 << 20, (size_t) 64 << 10};
    const size_t total = sceKernelGetDirectMemorySize();
    int pieces = 0;
    size_t got = 0;
    for (unsigned s = 0; s < sizeof(steps) / sizeof(steps[0]); ++s) {
        lab_log("SWEEP %s: BEFORE sceKernelAllocateDirectMemory pieces of %zu KiB (%zu MiB so far)", when,
                steps[s] >> 10, got >> 20);
        while (pieces < MAX_PIECES) {
            off_t start = 0;
            int rc = sceKernelAllocateDirectMemory(0, (off_t) total, steps[s], 64 << 10, 0 /* WB onion */, &start);
            if (rc != 0) break;
            starts[pieces] = start;
            sizes[pieces++] = steps[s];
            got += steps[s];
        }
    }
    lab_log("SWEEP %s: %zu MiB of direct memory allocatable in %d pieces%s", when, got >> 20, pieces,
            pieces == MAX_PIECES ? " (piece limit reached: at least this much)" : "");
    int bad = 0;
    lab_log("SWEEP %s: BEFORE sceKernelReleaseDirectMemory x%d", when, pieces);
    for (int i = 0; i < pieces; ++i) {
        if (sceKernelReleaseDirectMemory(starts[i], sizes[i]) != 0) bad++;
    }
    lab_log("SWEEP %s: AFTER release, %d pieces could not be released", when, bad);
}

static void process_param(void) {
    lab_log("BEFORE sceKernelGetProcParam");
    const uint8_t *p = (const uint8_t *) ((ProcParam) (void *) sceKernelGetProcParam)();
    if (p == NULL) {
        lab_log("PROCESS PARAM: not given");
        return;
    }
    uint64_t size;
    memcpy(&size, p, 8);
    const uint8_t *mem = NULL;
    if (size >= 0x48) memcpy(&mem, p + 0x40, 8);
    uint64_t mem_size = 0;
    const uint64_t *flex = NULL;
    if (mem) {
        memcpy(&mem_size, mem, 8);
        if (mem_size >= 0x18) memcpy(&flex, mem + 0x10, 8);
    }
    lab_log("PROCESS PARAM: size 0x%llx, magic %.4s, kernel memory param %s (size 0x%llx), flexible request %s%llu MiB",
            (unsigned long long) size, (const char *) p + 8, mem ? "present" : "absent", (unsigned long long) mem_size,
            flex ? "" : "none (system default) / ", flex ? (unsigned long long) (*flex >> 20) : 0ull);
}

static void sdl_log(void *user, int category, SDL_LogPriority priority, const char *message) {
    (void) user;
    lab_log("SDL log (category %d, priority %d): %s", category, (int) priority, message);
}

/* NEXT4: the renderer's module, step by step, before SDL does the same (SDL2's PS4 port: PS4_PigletInit loads
 * /<sandbox word>/common/lib/libScePigletv2VSH.sprx unless it is loaded, then the shader compiler module, then patches
 * the module in memory and calls scePigletSetConfigurationVSH). Which step a profile stops at is the answer. */
static void piglet_module(void) {
    OrbisKernelModule handles[256];
    size_t count = 0;
    lab_log("BEFORE sceKernelGetModuleList");
    int rc = sceKernelGetModuleList(handles, 256, &count);
    lab_log("AFTER sceKernelGetModuleList rc 0x%08x, %zu modules", (unsigned) rc, count);
    int loaded = 0;
    for (size_t i = 0; rc == 0 && i < count && i < 256; ++i) {
        OrbisKernelModuleInfo info;
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        if (sceKernelGetModuleInfo(handles[i], &info) != 0) continue;
        info.name[sizeof(info.name) - 1] = 0;
        const char *base = strrchr(info.name, '/');
        base = base ? base + 1 : info.name;
        lab_log("module 0x%x %s", (unsigned) handles[i], base);
        if (strstr(base, "Piglet")) loaded = 1;
    }
    if (loaded) {
        lab_log("PIGLET MODULE already loaded in this process");
        return;
    }
    lab_log("BEFORE sceKernelGetFsSandboxRandomWord");
    const char *word = sceKernelGetFsSandboxRandomWord();
    lab_log("AFTER sceKernelGetFsSandboxRandomWord: %s", word && *word ? "given (not logged)" : "none");
    if (!word || !*word || strlen(word) > 64 || strchr(word, '/')) return;
    char path[200];
    snprintf(path, sizeof(path), "/%s/common/lib/libScePigletv2VSH.sprx", word);
    lab_log("BEFORE access(<sandbox>/common/lib/libScePigletv2VSH.sprx)");
    int seen = access(path, F_OK);
    lab_log("AFTER access: %s", seen == 0 ? "present" : "absent or not readable");
    lab_log("BEFORE sceKernelLoadStartModule(libScePigletv2VSH.sprx)");
    int handle = (int) sceKernelLoadStartModule(path, 0, NULL, 0, NULL, NULL);
    lab_log("AFTER sceKernelLoadStartModule: 0x%08x (%s)", (unsigned) handle, handle > 0 ? "loaded" : "refused");
}

static int piglet(void) {
    SDL_LogSetOutputFunction(sdl_log, NULL);
    SDL_LogSetAllPriority(SDL_LOG_PRIORITY_VERBOSE);
    piglet_module();
    lab_log("BEFORE SDL_Init(VIDEO)");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        lab_log("PIGLET FAIL: SDL_Init: %s", SDL_GetError());
        SDL_Quit();
        return -1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    lab_log("BEFORE SDL_CreateWindow(1920x1080 OpenGL)");
    SDL_Window *window = SDL_CreateWindow("V7 Lab", 0, 0, 1920, 1080, SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN);
    if (!window) {
        lab_log("PIGLET FAIL: SDL_CreateWindow: %s", SDL_GetError());
        return -2;
    }
    lab_log("BEFORE SDL_GL_CreateContext");
    SDL_GLContext ctx = SDL_GL_CreateContext(window);
    if (!ctx) {
        lab_log("PIGLET FAIL: SDL_GL_CreateContext: %s", SDL_GetError());
        return -3;
    }
    /* one visible frame: a dark blue screen says "the GL renderer drew" */
    for (int i = 0; i < 3; ++i) {
        glClearColor(0.05f, 0.10f, 0.30f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        SDL_GL_SwapWindow(window);
    }
    const GLubyte *renderer = glGetString(GL_RENDERER), *version = glGetString(GL_VERSION);
    lab_log("PIGLET PASS: context current, 3 frames swapped; renderer \"%s\", version \"%s\", GL error 0x%x",
            renderer ? (const char *) renderer : "?", version ? (const char *) version : "?", (unsigned) glGetError());
    return 0;
}

static void leave(void) {
    lab_log("BEFORE sceSystemServiceLoadExec(exit)");
    int rc = sceSystemServiceLoadExec("exit", NULL);
    lab_log("AFTER sceSystemServiceLoadExec(exit) returned 0x%08x", (unsigned) rc);
    for (;;) sceKernelUsleep(1000 * 1000);
}

/* a marker's content: the log name of the run that wrote it ("" if there is none) */
static void marker(const char *path, char *out, size_t size) {
    out[0] = 0;
    int fd = sceKernelOpen(path, O_RDONLY, 0);
    if (fd < 0) return;
    int64_t got = (int64_t) sceKernelRead(fd, out, size - 1);
    sceKernelClose(fd);
    out[got > 0 ? (size_t) got : 0] = 0;
}

static void mark(const char *path) {
    int fd = sceKernelOpen(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        durable_write(fd, log_name, strlen(log_name));
        sceKernelClose(fd);
    }
}

int main(void) {
    if (!start_log()) leave();
    lab_log("MEMORY STAGE BEGIN (no graphics yet)");
    OrbisKernelSwVersion fw;
    memset(&fw, 0, sizeof(fw));
    fw.Size = sizeof(fw);
    lab_log("BEFORE sceKernelGetSystemSwVersion");
    int rfw = sceKernelGetSystemSwVersion(&fw);
    lab_log("AFTER sceKernelGetSystemSwVersion: 0x%08x (rc 0x%08x)", (unsigned) fw.Version, (unsigned) rfw);
    lab_log("BEFORE sceKernelIsAuthenticNeo");
    int neo = sceKernelIsAuthenticNeo();
    lab_log("BEFORE sceKernelIsNeoMode");
    int neoMode = sceKernelIsNeoMode();
    lab_log("CONSOLE: system software 0x%08x, authentic Neo (PS4 Pro) %d, Neo mode %d", (unsigned) fw.Version, neo, neoMode);
    process_param();
    memory_line("at start");
    direct_sweep("at start");
    memory_line("after the sweep");
    lab_log("MEMORY STAGE COMPLETE; profile %s", LAB_PROFILE);

    /* the renderer: last, and not again after a run that died in it */
    static const char begun[] = "/data/V7LAB/V7-LAB-" LAB_TITLE_ID "-graphics-begun.txt";
    static const char ended[] = "/data/V7LAB/V7-LAB-" LAB_TITLE_ID "-graphics-ended.txt";
    char began[160], finished[160];
    marker(begun, began, sizeof(began));
    marker(ended, finished, sizeof(finished));
    if (began[0] && strcmp(began, finished) != 0) {   /* the last run to begin the renderer never finished it */
        lab_log("GRAPHICS QUARANTINED: %s began the renderer and never finished it; not tried again", began);
        lab_log("RESULT MEMORY MEASURED, RENDERER NOT TRIED; profile %s", LAB_PROFILE);
        sceKernelUsleep(1000 * 1000);
        leave();
    }
    mark(begun);
    lab_log("GRAPHICS STAGE BEGIN (optional, last)");
    int rc = piglet();
    mark(ended);
    memory_line(rc == 0 ? "with Piglet running" : "after the Piglet failure");
    if (rc == 0) direct_sweep("with Piglet running");
    lab_log("RESULT %s; profile %s; this lab measures memory and the renderer's start only (no decoding)",
            rc == 0 ? "PIGLET STARTED" : "PIGLET DID NOT START", LAB_PROFILE);
    sceKernelUsleep(3 * 1000 * 1000);
    leave();
}

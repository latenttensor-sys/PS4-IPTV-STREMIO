/* SPDX-License-Identifier: GPL-3.0-only
 * NEXT3 §4 HDR diagnostic (VHDR00001; VHDR00002 = the same without the package's HDR attribute). A standalone
 * measurement, not a V7 change: what the system's video output answers when a process asks for BT.2020 PQ output, and
 * whether a 10-bit PQ picture is shown. No decoder, no network, no V7 code, no user data. The owner reads the TV's own
 * HDR indicator: an accepted call or a shown picture is NOT proof of HDR output (the TV must switch to HDR).
 *
 * Interfaces (facts, no code copied): sceVideoOutOpen / SetBufferAttribute / RegisterBuffers / SubmitFlip /
 * GetFlipStatus / GetResolutionStatus as OpenOrbis declares them; sceVideoOutModeSetAny_ (mode, size),
 * sceVideoOutConfigureOutputMode_ (handle, 0, mode, options, sizeof mode, sizeof options) with the mode
 * {u32 size; u8 encoding, range, colorimetry, depth; u64 refresh, resolution; u8 reserved[8]} and colorimetry 12 =
 * BT.2020 PQ, sceVideoOutGetDeviceCapabilityInfo_ (handle, {u64 capability}) with 0x80 = BT.2020 PQ, pixel format
 * 0x88740000 = A2R10G10B10 BT.2020 PQ: as the shadPS4 emulator models them (GPL-2.0-or-later, read 2026-12-16),
 * never run on a console by this project before. Calls whose arguments are not documented anywhere public
 * (sceVideoOutAddBufferHdrPrivilege, GetCurrentOutputMode_, GetHdmiMonitorInfo_) are deliberately not made.
 * Log transport: tests/hwlab-mem (same project).
 */
#include <orbis/libkernel.h>
#include <orbis/SystemService.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef LAB_TITLE_ID
#error LAB_TITLE_ID
#endif
#ifndef LAB_PROFILE
#error LAB_PROFILE
#endif

/* ---- video out (own prototypes: OpenOrbis declares the underscored ones as void(void)) ---- */
typedef struct {
    int32_t format, tmode, aspect;
    uint32_t width, height, pixelPitch;
    uint64_t reserved[2];
} BufferAttribute;
typedef struct {
    uint64_t num, ptime, stime;
    int64_t flipArg;
    uint64_t reserved[2];
    int32_t numGpuFlipPending, numFlipPending, currentBuffer;
    uint32_t reserved1;
} FlipStatus;
typedef struct {
    uint32_t width, height, paneWidth, paneHeight;
    uint64_t refreshRate;
    float screenSize;
    uint16_t flags, reserved0;
    uint32_t reserved1[3];
} ResolutionStatus;
typedef struct {
    uint32_t size;
    uint8_t encoding, range, colorimetry, depth;
    uint64_t refreshRate, resolution;
    uint8_t reserved[8];
} OutputMode;
typedef struct {
    uint64_t capability;
} DeviceCapability;
_Static_assert(sizeof(BufferAttribute) == 40, "attribute");
_Static_assert(sizeof(OutputMode) == 32, "mode");

int32_t sceVideoOutOpen(int32_t user, int32_t bus, int32_t index, const void *param);
int32_t sceVideoOutClose(int32_t handle);
void sceVideoOutSetBufferAttribute(BufferAttribute *a, uint32_t format, uint32_t tmode, uint32_t aspect, uint32_t w,
                                   uint32_t h, uint32_t pitch);
int32_t sceVideoOutRegisterBuffers(int32_t handle, int32_t start, void *const *addresses, int32_t count,
                                   const BufferAttribute *a);
int32_t sceVideoOutUnregisterBuffers(int32_t handle, int32_t group);
int32_t sceVideoOutSubmitFlip(int32_t handle, int32_t index, int32_t mode, int64_t arg);
int32_t sceVideoOutGetFlipStatus(int32_t handle, FlipStatus *s);
int32_t sceVideoOutGetResolutionStatus(int32_t handle, ResolutionStatus *s);
void sceVideoOutModeSetAny_(OutputMode *mode, uint32_t size);
int32_t sceVideoOutConfigureOutputMode_(int32_t handle, uint32_t reserved, const OutputMode *mode, const void *options,
                                        uint32_t modeSize, uint32_t optionsSize);
int32_t sceVideoOutGetDeviceCapabilityInfo_(int32_t handle, DeviceCapability *info);

#define FORMAT_SDR 0x80000000u   /* A8R8G8B8 sRGB */
#define FORMAT_PQ 0x88740000u    /* A2R10G10B10 BT.2020 PQ */
#define COLORIMETRY_PQ 12
#define CAPABILITY_PQ 0x80u
#define W 1920
#define H 1080

/* ---- log (tests/hwlab-mem) ---- */
static const char *data_dir = "/data/V7HDR";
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

/* earlier runs' logs to the stick, never replacing a file there: a run that crashed is recovered on the next start */
static void export_history(void) {
    if (usb_fd < 0) return;
    DIR *dir = opendir(data_dir);
    if (!dir) return;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        const char *name = entry->d_name;
        if (strncmp(name, "V7-HDR-", 7) || strchr(name, '/') || !strstr(name, ".log") || !strcmp(name, log_name)) continue;
        char source[320], target[320];
        snprintf(source, sizeof(source), "%s/%s", data_dir, name);
        snprintf(target, sizeof(target), "%s/%s", usb_root, name);
        int in = sceKernelOpen(source, O_RDONLY, 0);
        if (in < 0) continue;
        int out = new_file(target);
        if (out >= 0) {
            char buf[4096];
            int64_t got;
            while ((got = (int64_t) sceKernelRead(in, buf, sizeof(buf))) > 0 && durable_write(out, buf, (size_t) got)) {}
            sceKernelClose(out);
            lab_log("history: %s copied to the stick", name);
        }
        sceKernelClose(in);
    }
    closedir(dir);
}

static int start_log(void) {
    sceKernelMkdir(data_dir, 0777);
    char path[320];
    for (unsigned run = 1; run <= 100000; ++run) {
        snprintf(log_name, sizeof(log_name), "V7-HDR-%s-run%06u.log", LAB_TITLE_ID, run);
        snprintf(path, sizeof(path), "%s/%s", data_dir, log_name);
        log_fd = new_file(path);
        if (log_fd >= 0) break;
        int existing = sceKernelOpen(path, O_RDONLY, 0);
        if (existing < 0) return 0;
        sceKernelClose(existing);
    }
    if (log_fd < 0) return 0;
    find_usb();
    lab_log("START V7 HDR diagnostic; title %s; %s; built %s %s", LAB_TITLE_ID, LAB_PROFILE, __DATE__, __TIME__);
    lab_log("USB mirror %s", usb_fd >= 0 ? usb_root : "unavailable (the internal log stays in /data/V7HDR)");
    export_history();
    return log_ok;
}

/* ---- pictures: grey bars only, so a swapped channel order cannot change what is seen ---- */
/* PQ (SMPTE ST 2084) codes, 10-bit full range, of 0 / 10 / 100 / 203 / 1000 / 4000 nits (computed on the PC:
 * scripts in docs/v7-next3/HDR-RESEARCH.md; no floating-point library on the console side) */
static const uint32_t PQ_CODES[6] = {0, 307, 520, 594, 769, 923};
#define PQ_203 PQ_CODES[3]

/* stage marker: `stage` white squares along the top; bars below: SDR greys or PQ luminances */
static void paint(uint32_t *fb, int pq, int stage) {
    static const uint32_t sdr[6] = {0, 40, 110, 170, 235, 255};
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            uint32_t px;
            const int bar = x * 6 / W;
            if (y >= 60 && y < 140 && x >= 60 && (x - 60) % 160 < 100 && (x - 60) / 160 < stage) {
                px = pq ? ((uint32_t) 3 << 30) | (PQ_203 << 20) | (PQ_203 << 10) | PQ_203 : 0xFFFFFFFFu;
            } else if (y < 200) {
                px = pq ? ((uint32_t) 3 << 30) : 0xFF000000u;
            } else if (pq) {
                const uint32_t c = PQ_CODES[bar];
                px = ((uint32_t) 3 << 30) | (c << 20) | (c << 10) | c;
            } else {
                const uint32_t c = sdr[bar];
                px = 0xFF000000u | (c << 16) | (c << 8) | c;
            }
            fb[(size_t) y * W + (size_t) x] = px;
        }
    }
}

static void *frame_memory(size_t bytes) {
    off_t physical = 0;
    void *address = NULL;
    int rc = sceKernelAllocateDirectMemory(0, (off_t) sceKernelGetDirectMemorySize(), bytes, 2u << 20, 3, &physical);
    if (rc != 0) {
        lab_log("direct memory %zu bytes: rc 0x%08x", bytes, (unsigned) rc);
        return NULL;
    }
    rc = sceKernelMapDirectMemory(&address, bytes, 0x33, 0, physical, 2u << 20);
    if (rc != 0) {
        lab_log("map %zu bytes: rc 0x%08x", bytes, (unsigned) rc);
        return NULL;
    }
    return address;
}

static void resolution(int handle, const char *when) {
    ResolutionStatus r;
    memset(&r, 0, sizeof(r));
    int rc = sceVideoOutGetResolutionStatus(handle, &r);
    lab_log("RESOLUTION %s: rc 0x%08x, %ux%u (pane %ux%u), refresh code %llu, flags 0x%04x, screen %.1f in", when,
            (unsigned) rc, r.width, r.height, r.paneWidth, r.paneHeight, (unsigned long long) r.refreshRate,
            (unsigned) r.flags, (double) r.screenSize);
}

static void show(int handle, int index, int seconds, const char *what) {
    lab_log("BEFORE flip %d (%s)", index, what);
    int rc = sceVideoOutSubmitFlip(handle, index, 1, index);
    FlipStatus s;
    memset(&s, 0, sizeof(s));
    sceKernelUsleep(500 * 1000);
    int rs = sceVideoOutGetFlipStatus(handle, &s);
    lab_log("FLIP %d (%s): submit rc 0x%08x; status rc 0x%08x, flips %llu, current buffer %d, last arg %lld, "
            "pending %d", index, what, (unsigned) rc, (unsigned) rs, (unsigned long long) s.num, s.currentBuffer,
            (long long) s.flipArg, s.numFlipPending);
    sceKernelUsleep((unsigned) seconds * 1000 * 1000 - 500 * 1000);
}

int main(void) {
    if (start_log()) {
        OrbisKernelSwVersion fw;
        memset(&fw, 0, sizeof(fw));
        fw.Size = sizeof(fw);
        int rfw = sceKernelGetSystemSwVersion(&fw);
        lab_log("CONSOLE: system software 0x%08x (rc 0x%08x), authentic Neo (PS4 Pro) %d, Neo mode %d",
                (unsigned) fw.Version, (unsigned) rfw, sceKernelIsAuthenticNeo(), sceKernelIsNeoMode());
        lab_log("BEFORE sceVideoOutOpen");
        const int handle = sceVideoOutOpen(0xFF, 0, 0, NULL);
        lab_log("OPEN: handle/rc 0x%08x", (unsigned) handle);
        const char *verdict = "VIDEO OUT NOT OPENED";
        if (handle > 0) {
            resolution(handle, "at start");
            DeviceCapability cap = {0};
            lab_log("BEFORE sceVideoOutGetDeviceCapabilityInfo_");
            int rc = sceVideoOutGetDeviceCapabilityInfo_(handle, &cap);
            lab_log("CAPABILITY: rc 0x%08x, capability 0x%016llx, BT.2020 PQ bit (0x80, emulator's model) %s",
                    (unsigned) rc, (unsigned long long) cap.capability,
                    rc == 0 ? ((cap.capability & CAPABILITY_PQ) ? "SET" : "clear") : "unknown");
            const size_t bytes = (size_t) W * H * 4;   /* 8,294,400: both formats are 32 bits a pixel */
            const size_t slot = (bytes + (2u << 20) - 1) / (2u << 20) * (2u << 20);
            uint8_t *memory = frame_memory(slot * 2);
            if (memory == NULL) {
                verdict = "NO FRAME MEMORY";
            } else {
                uint32_t *sdr = (uint32_t *) memory, *pq = (uint32_t *) (memory + slot);
                BufferAttribute a;
                void *one[1];
                /* 1: SDR, the path every homebrew uses: proves the flip path before anything new */
                paint(sdr, 0, 1);
                sceVideoOutSetBufferAttribute(&a, FORMAT_SDR, 1, 0, W, H, W);
                one[0] = sdr;
                int g0 = sceVideoOutRegisterBuffers(handle, 0, one, 1, &a);
                lab_log("REGISTER SDR (A8R8G8B8 sRGB, linear) as buffer 0: rc 0x%08x", (unsigned) g0);
                if (g0 >= 0) show(handle, 0, 4, "SDR grey bars, 1 marker");
                /* 2: ask for BT.2020 PQ output */
                OutputMode mode;
                memset(&mode, 0, sizeof(mode));
                sceVideoOutModeSetAny_(&mode, sizeof(mode));
                lab_log("MODE any: size %u, encoding 0x%02x, range 0x%02x, colorimetry 0x%02x, depth 0x%02x, refresh "
                        "0x%llx, resolution 0x%llx", mode.size, mode.encoding, mode.range, mode.colorimetry, mode.depth,
                        (unsigned long long) mode.refreshRate, (unsigned long long) mode.resolution);
                mode.colorimetry = COLORIMETRY_PQ;
                lab_log("BEFORE sceVideoOutConfigureOutputMode_ (colorimetry 12 = BT.2020 PQ)");
                const int cfg = sceVideoOutConfigureOutputMode_(handle, 0, &mode, NULL, sizeof(mode), 0);
                lab_log("CONFIGURE PQ: rc 0x%08x", (unsigned) cfg);
                resolution(handle, "after asking for PQ");
                /* 3: a 10-bit PQ picture */
                paint(pq, 1, 2);
                sceVideoOutSetBufferAttribute(&a, FORMAT_PQ, 1, 0, W, H, W);
                one[0] = pq;
                int g1 = sceVideoOutRegisterBuffers(handle, 1, one, 1, &a);
                lab_log("REGISTER PQ (A2R10G10B10 BT.2020 PQ, linear) as buffer 1: rc 0x%08x", (unsigned) g1);
                if (g1 >= 0) {
                    lab_log("PQ BARS: 0 / 10 / 100 / 203 / 1000 / 4000 nits = codes %u %u %u %u %u %u", PQ_CODES[0],
                            PQ_CODES[1], PQ_CODES[2], PQ_CODES[3], PQ_CODES[4], PQ_CODES[5]);
                    show(handle, 1, 15, "PQ grey bars, 2 markers: LOOK AT THE TV'S HDR INDICATOR NOW");
                }
                /* 4: back to SDR, then leave */
                OutputMode any;
                memset(&any, 0, sizeof(any));
                sceVideoOutModeSetAny_(&any, sizeof(any));
                const int back = sceVideoOutConfigureOutputMode_(handle, 0, &any, NULL, sizeof(any), 0);
                lab_log("CONFIGURE any (back): rc 0x%08x", (unsigned) back);
                if (g0 >= 0) {
                    paint(sdr, 0, 3);
                    show(handle, 0, 3, "SDR grey bars, 3 markers");
                }
                resolution(handle, "at the end");
                if (cfg < 0) verdict = "PQ OUTPUT REFUSED BY THE SYSTEM";
                else if (g1 < 0) verdict = "PQ ACCEPTED, PQ BUFFER REFUSED";
                else verdict = "PQ ACCEPTED AND A PQ PICTURE FLIPPED (HDR output only if the TV showed its HDR sign)";
            }
            sceVideoOutClose(handle);
        }
        lab_log("RESULT %s; %s. The calls' answers are the system's; what the TV did is the owner's observation.",
                verdict, LAB_PROFILE);
        lab_log("BEFORE sceSystemServiceLoadExec(exit)");
        sceSystemServiceLoadExec("exit", NULL);
    }
    for (;;) sceKernelUsleep(1000 * 1000);
}

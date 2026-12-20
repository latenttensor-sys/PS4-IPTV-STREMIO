// SPDX-License-Identifier: GPL-3.0-only
// tests/gpu-lab/platform.h for the native lab, as tests/gpu-lab/platform_ps4.cpp's headless (recovery) build, which
// ran on this console (VGPU00001 01.06, NEXT4: 6/6): the graphics driver is looked up at run time, never linked;
// direct memory as the GPU lab maps it; every native call traced through the lab's durable log.
#include "../gpu-lab/platform.h"
#include "lab_io.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <emmintrin.h>
#include <sys/stat.h>

#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>

namespace platform {

    static std::string hex(int rc) {
        char text[16];
        snprintf(text, sizeof(text), "0x%08x", (unsigned) rc);
        return text;
    }

    bool trace(const char *format, ...) {
        char text[1000];
        va_list args;
        va_start(args, format);
        vsnprintf(text, sizeof(text), format, args);
        va_end(args);
        return lab::log("%s", text);
    }

    static constexpr size_t ALIGN = 2u << 20;
    static constexpr int WC_GARLIC = 3, WB_ONION = 0, ALL_ACCESS = 0x33;

    bool map(bool garlic, size_t bytes, Memory &memory, std::string &error) {
        bytes = (bytes + ALIGN - 1) & ~(ALIGN - 1);
        off_t physical = -1;
        int rc = sceKernelAllocateDirectMemory(0, (off_t) sceKernelGetDirectMemorySize(), bytes, ALIGN,
                                               garlic ? WC_GARLIC : WB_ONION, &physical);
        if (rc != 0) {
            error = "sceKernelAllocateDirectMemory(" + std::to_string(bytes >> 20) + " MiB): " + hex(rc);
            trace("ALLOC FAIL %s", error.c_str());
            return false;
        }
        void *address = nullptr;
        rc = sceKernelMapDirectMemory(&address, bytes, ALL_ACCESS, 0, physical, ALIGN);
        if (rc != 0 || address == nullptr) {
            error = "sceKernelMapDirectMemory: " + hex(rc);
            sceKernelReleaseDirectMemory(physical, bytes);
            trace("MAP FAIL %s", error.c_str());
            return false;
        }
        memory.data = static_cast<uint8_t *>(address);
        memory.bytes = bytes;
        memory.physical = physical;
        return true;
    }

    bool unmap(Memory &memory) {
        if (memory.data == nullptr) {
            return true;
        }
        const int rc = sceKernelMunmap(memory.data, memory.bytes);
        const int release = rc == 0 ? sceKernelReleaseDirectMemory((off_t) memory.physical, memory.bytes) : -1;
        if (rc != 0 || release != 0) {
            trace("UNMAP FAIL munmap=%s release=%s", hex(rc).c_str(), hex(release).c_str());
            return false;
        }
        memory = Memory();
        return true;
    }

    void fence() { _mm_mfence(); }

    void breadcrumb(const char *) {}

    // ---- the graphics driver -------------------------------------------------------------------------------------

    static struct {
        int32_t (*state)(uint32_t *, uint32_t);
        int32_t (*submit)(uint32_t, void **, uint32_t *, void **, uint32_t *);
        int32_t (*done)();
        int32_t (*map)(uint32_t, uint32_t, void *, uint32_t, uint32_t *);
        void (*doorbell)(uint32_t, uint32_t);
        int32_t (*unmap)(uint32_t);
    } driver = {};

    static int loadedModule(const char *name) {
        OrbisKernelModule handles[256];
        size_t count = 0;
        if (sceKernelGetModuleList(handles, 256, &count) != 0) {
            return -1;
        }
        for (size_t i = 0; i < count && i < 256; i++) {
            OrbisKernelModuleInfo info;
            memset(&info, 0, sizeof(info));
            info.size = sizeof(info);
            if (sceKernelGetModuleInfo(handles[i], &info) == 0 && strstr(info.name, name) != nullptr) {
                return (int) handles[i];
            }
        }
        return -1;
    }

    static void *find(int module, const char *name) {
        void *address = nullptr;
        if (module < 0 || sceKernelDlsym(module, name, &address) != 0 || address == nullptr) {
            return nullptr;
        }
        OrbisKernelModuleInfo info;
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        if (sceKernelGetModuleInfo(module, &info) != 0) {
            return nullptr;
        }
        for (uint32_t i = 0; i < info.segmentCount && i < 4; i++) {
            const auto start = (uintptr_t) info.segmentInfo[i].address, at = (uintptr_t) address;
            if (at >= start && at - start < info.segmentInfo[i].size && (info.segmentInfo[i].prot & 4) != 0) {
                return address;
            }
        }
        return nullptr;
    }

    template<typename F>
    static bool findInto(int module, const char *name, F &f, std::string &missing) {
        void *address = find(module, name);
        memcpy(&f, &address, sizeof(f));
        if (address == nullptr) {
            missing += (missing.empty() ? "" : ", ") + std::string(name);
        }
        return address != nullptr;
    }

    bool openDriver(std::string &info, std::string &error) {
        if (driver.done != nullptr) {
            return true;
        }
        int module = loadedModule("libSceGnmDriver");
        const bool before = module >= 0;
        if (!before) {
            const char *word = sceKernelGetFsSandboxRandomWord();
            if (word == nullptr || word[0] == 0 || strlen(word) > 64 || strchr(word, '/') != nullptr) {
                error = "no sandbox folder";
                return false;
            }
            char path[240];
            snprintf(path, sizeof(path), "/%s/common/lib/libSceGnmDriver.sprx", word);
            trace("BEFORE sceKernelLoadStartModule libSceGnmDriver");
            module = (int) sceKernelLoadStartModule(path, 0, nullptr, 0, nullptr, nullptr);
            trace("AFTER sceKernelLoadStartModule libSceGnmDriver rc=0x%08x", (unsigned) module);
            if (module < 0) {
                error = "libSceGnmDriver: " + hex(module);
                return false;
            }
        }
        std::string missing, optional;
        findInto(module, "sceGnmDrawInitDefaultHardwareState350", driver.state, missing);
        findInto(module, "sceGnmSubmitCommandBuffers", driver.submit, missing);
        findInto(module, "sceGnmSubmitDone", driver.done, missing);
        findInto(module, "sceGnmMapComputeQueue", driver.map, optional);
        findInto(module, "sceGnmDingDong", driver.doorbell, optional);
        findInto(module, "sceGnmUnmapComputeQueue", driver.unmap, optional);
        info = std::string("libSceGnmDriver ") + (before ? "was loaded" : "loaded now") + ", handle " + hex(module);
        if (!missing.empty()) {
            driver = {};
            error = info + "; missing: " + missing;
            return false;
        }
        return true;
    }

    bool hasQueueFunctions() { return driver.map && driver.doorbell && driver.unmap; }

    int defaultState(uint32_t *words, uint32_t count) { return driver.state ? driver.state(words, count) : -1; }

    int submit(const uint32_t *words, uint32_t bytes) {
        void *lists[1] = {const_cast<uint32_t *>(words)};
        uint32_t sizes[1] = {bytes};
        return driver.submit ? driver.submit(1, lists, sizes, nullptr, nullptr) : -1;
    }

    int submitDone() { return driver.done ? driver.done() : -1; }

    int mapQueue(uint32_t pipe, uint32_t queue, void *ring, uint32_t ringWords, uint32_t *readPointer) {
        return driver.map ? driver.map(pipe, queue, ring, ringWords, readPointer) : -1;
    }

    void doorbell(uint32_t queue, uint32_t nextWord) {
        if (driver.doorbell) driver.doorbell(queue, nextWord);
    }

    int unmapQueue(uint32_t queue) { return driver.unmap ? driver.unmap(queue) : -1; }

    double seconds() { return (double) sceKernelGetProcessTime() / 1e6; }

    void sleep(unsigned microseconds) { sceKernelUsleep(microseconds); }

    bool proConsole() { return sceKernelIsAuthenticNeo() != 0; }

    std::string system() {
        alignas(8) unsigned char buffer[256] = {};
        auto *v = reinterpret_cast<OrbisKernelSwVersion *>(buffer);
        v->Size = sizeof(OrbisKernelSwVersion);
        char text[64];
        if (sceKernelGetSystemSwVersion(v) == 0) {
            snprintf(text, sizeof(text), "firmware %x.%02x", (v->Version >> 24) & 0xff, (v->Version >> 16) & 0xff);
        } else {
            snprintf(text, sizeof(text), "unknown firmware");
        }
        return std::string(text) + (proConsole() ? ", PS4 Pro" : ", base PS4");
    }

    std::string dataDir() { return "/data/V7NAT/"; }

    std::vector<std::string> usbDrives() {
        std::vector<std::string> out;
        for (int i = 0; i < 8; i++) {
            const std::string path = "/usb" + std::to_string(i) + "/";
            struct stat st;
            if (stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) out.push_back(path);
        }
        return out;
    }

    bool notify(const std::string &) { return false; }

    void exitToMenu() {
        int module = loadedModule("libSceSystemService");
        if (module < 0) {
            trace("BEFORE sceSysmoduleLoadModuleInternal(SYSTEM_SERVICE)");
            const auto rc = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE);
            trace("AFTER sceSysmoduleLoadModuleInternal(SYSTEM_SERVICE) rc=0x%08x", (unsigned) rc);
            module = loadedModule("libSceSystemService");
        }
        using LoadExec = int (*)(const char *, const char *[]);
        void *address = find(module, "sceSystemServiceLoadExec");
        LoadExec loadExec = nullptr;
        memcpy(&loadExec, &address, sizeof(loadExec));
        if (loadExec && trace("BEFORE sceSystemServiceLoadExec(exit)")) {
            const int rc = loadExec("exit", nullptr);
            trace("AFTER sceSystemServiceLoadExec(exit) returned rc=0x%08x", (unsigned) rc);
            // the system ends the process a moment later. NATIVE2's VNAT00006 returned from main() instead: CE-34878-0
            for (int i = 0; rc == 0 && i < 100; i++) {
                sceKernelUsleep(100000);
            }
        }
    }

    std::string hideSplash() {
        int module = loadedModule("libSceSystemService");
        if (module < 0) {
            trace("BEFORE sceSysmoduleLoadModuleInternal(SYSTEM_SERVICE)");
            const auto rc = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE);
            trace("AFTER sceSysmoduleLoadModuleInternal(SYSTEM_SERVICE) rc=0x%08x", (unsigned) rc);
            module = loadedModule("libSceSystemService");
        }
        void *address = find(module, "sceSystemServiceHideSplashScreen");
        int32_t (*hide)() = nullptr;
        memcpy(&hide, &address, sizeof(hide));
        if (hide == nullptr) {
            return "splash screen: no sceSystemServiceHideSplashScreen";
        }
        trace("BEFORE sceSystemServiceHideSplashScreen");
        const int rc = hide();
        trace("AFTER sceSystemServiceHideSplashScreen rc=0x%08x", (unsigned) rc);
        return "splash screen hidden rc " + hex(rc);
    }

    bool openWindow(std::string &error) {
        error = "the native lab has no Piglet window";
        return false;
    }

    bool drawPicture(int, void (*)(void *), void *, std::string &error) {
        error = "no window";
        return false;
    }

    bool windowOpen() { return false; }

    // for the lab's own probes (sysmodule-free lookups)
    int labLoadedModule(const char *name) { return loadedModule(name); }

    void *labFind(int module, const char *name) { return find(module, name); }

    int labLoadFromSandbox(const char *file) {
        const char *word = sceKernelGetFsSandboxRandomWord();
        if (word == nullptr || word[0] == 0 || strlen(word) > 64 || strchr(word, '/') != nullptr) {
            return -1;
        }
        char path[240];
        snprintf(path, sizeof(path), "/%s/common/lib/%s", word, file);
        trace("BEFORE sceKernelLoadStartModule %s", file);
        const int module = (int) sceKernelLoadStartModule(path, 0, nullptr, 0, nullptr, nullptr);
        trace("AFTER sceKernelLoadStartModule %s rc=0x%08x", file, (unsigned) module);
        return module;
    }

    bool labSandboxFileExists(const char *file) {
        const char *word = sceKernelGetFsSandboxRandomWord();
        if (word == nullptr || word[0] == 0 || strlen(word) > 64 || strchr(word, '/') != nullptr) {
            return false;
        }
        char path[240];
        snprintf(path, sizeof(path), "/%s/common/lib/%s", word, file);
        struct stat st;
        return stat(path, &st) == 0;
    }
}

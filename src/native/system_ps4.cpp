// SPDX-License-Identifier: GPL-3.0-only
#include "system.h"

#ifdef __PS4__

#include <cstring>
#include <emmintrin.h>

#include <orbis/Sysmodule.h>
#include <orbis/libkernel.h>

#include "../platform/clock.h"
#include "../platform/log.h"

namespace native::system {

    namespace {
        int loadedModule(const char *name) {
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

        template<typename Function>
        bool find(int module, const char *name, Function &function) {
            void *address = nullptr;
            if (module < 0 || sceKernelDlsym(module, name, &address) != 0 || address == nullptr) {
                return false;
            }
            memcpy(&function, &address, sizeof(function));
            return true;
        }

        int32_t (*stateFunction)(uint32_t *, uint32_t) = nullptr;
        int32_t (*doneFunction)() = nullptr;
    }

    bool openDriver(std::string &error) {
        const int module = loadedModule("libSceGnmDriver");
        if (!find(module, "sceGnmDrawInitDefaultHardwareState350", stateFunction)
            || !find(module, "sceGnmSubmitDone", doneFunction)) {
            error = module < 0 ? "libSceGnmDriver is not loaded" : "libSceGnmDriver misses a function";
            return false;
        }
        return true;
    }

    int defaultState(uint32_t *words, uint32_t count) { return stateFunction != nullptr ? stateFunction(words, count) : -1; }

    int submitDone() { return doneFunction != nullptr ? doneFunction() : -1; }

    std::string hideSplashScreen() {
        int module = loadedModule("libSceSystemService");
        if (module < 0) {
            sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE);
            module = loadedModule("libSceSystemService");
        }
        int32_t (*hide)() = nullptr;
        if (!find(module, "sceSystemServiceHideSplashScreen", hide)) {
            return "no function";
        }
        return diag::format("0x%08x", (unsigned) hide());
    }

    void sleep(unsigned microseconds) { sceKernelUsleep(microseconds); }

    double seconds() { return clockx::monotonic(); }

    void fence() { _mm_mfence(); }
}

#endif

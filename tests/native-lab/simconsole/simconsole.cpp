// SPDX-License-Identifier: GPL-3.0-only
// Runs a V7 lab's real PS4 executable (the ELF that create-fself packs, x86-64, same calling convention) on the PC: its
// segments are mapped, its imports answered by small models of the console's libraries. It is NOT an emulator: it
// answers only what our labs call, strictly (a call the model does not know ends the run and names it).
//
// What it is for: the part no host unit test sees (crt, libc's heap, constructors, the order of the steps, the exact
// arguments), in the memory rules measured on the console (VLAB00001/4, NEXT4):
//   gde  768 MiB direct,  system flexible memory for the 2560 MiB heap of PacBrew's libc
//   gd   4608 MiB direct, 442 MiB flexible in all: that mapping is refused (the hypothesis of NATIVE2; --system-flexible
//        ok turns the refusal off)
// A pass here is not a console result. Facts about the libraries: shadPS4 (GPL-2.0-or-later; facts only), OpenOrbis.
//
//   simconsole <elf> --root <folder> [--category gd|gde] [--app0 <folder>] [--pad cross|circle|none] [--no-hdr]
//              [--no-usb] [--shots] [--seconds N] [--trace] [--system-flexible ok]
//              [--keys "seconds:button,..."] [--shot-at "seconds,..."]   (--player build)
//              [--refuse-direct MiB] [--refuse-flexible MiB]
//              [--gpu "usual ms,long ms,every Nth,work of others ms"]   the graphics processor works beside the program, one
//              list after the other, and takes that long (nothing is drawn); what a list reads must not change meanwhile
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <deque>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <elf.h>
#include <fcntl.h>
#include <functional>
#include <map>
#include <mutex>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <string>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <thread>
#include <ucontext.h>
#include <unistd.h>
#include <vector>

#include "../../../src/player/gpu/pm4.h"
#include "../host_compose.h"
#ifdef SIM_PLAYER   // V7 Player's native build (build.sh --player): its kernels, a controller script, sound, threads, folders
#include "../../../src/native/host_ui.h"
#include "../../../src/native/native_kernels.h"
namespace gpukernels = nativekernels;
#else
#include "kernels_gen.h"
#endif
#include <sys/syscall.h>
#include <semaphore.h>

// The program's own thread-local data lies right below the thread pointer (it is an executable: "local exec"), where this
// program's is too: simtls.cpp, linked last, keeps that place free.
extern thread_local char simProgramTls[65536];

extern "C" char __executable_start, etext;

namespace {
    std::string rootDir, app0;
    bool gd = true, hdr = true, usb = true, traceCalls = false, shots = false, systemFlexibleOk = false;
    int padButton = 0x4000;
    size_t refuseDirect = ~(size_t) 0, refuseFlexible = ~(size_t) 0;   // blocks from this size up are refused (fallback tests)
    int errors = 0;                     // what a console would refuse or what would not be seen
    const auto started = std::chrono::steady_clock::now();

    double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(); }

    void say(const char *f, ...) {
        va_list a;
        va_start(a, f);
        char t[1500];
        vsnprintf(t, sizeof(t), f, a);
        va_end(a);
        fprintf(stderr, "SIM %8.3f %s\n", now(), t);
    }

    void fault(const char *f, ...) {
        va_list a;
        va_start(a, f);
        char t[1500];
        vsnprintf(t, sizeof(t), f, a);
        va_end(a);
        errors++;
        say("ERROR %s", t);
    }

#define TRACE(...) do { if (traceCalls) say(__VA_ARGS__); } while (0)

    // ---- the program ------------------------------------------------------------------------------------------------
    uint8_t *base = nullptr;
    size_t span = 0;
    struct Symbol { uint64_t at, size; std::string name; };
    std::vector<Symbol> symbols;

    std::string where(uint64_t address) {
        if (address < (uint64_t) base || address >= (uint64_t) base + span) {
            return "outside the program";
        }
        const uint64_t at = address - (uint64_t) base;
        auto it = std::upper_bound(symbols.begin(), symbols.end(), at, [](uint64_t v, const Symbol &s) { return v < s.at; });
        char t[64];
        snprintf(t, sizeof(t), "0x%llx", (unsigned long long) at);
        if (it == symbols.begin()) return t;
        --it;
        char u[32];
        snprintf(u, sizeof(u), "+0x%llx", (unsigned long long) (at - it->at));
        return it->name + u;
    }

    [[noreturn]] void died(const char *why, uint64_t ip, uint64_t sp) {
        say("PROCESS DIED (the console shows CE-34878-0): %s at %s", why, where(ip).c_str());
        int shown = 0;
        uint64_t top = sp + 16384;   // not past the end of this stack
        pthread_attr_t attr;
        void *low = nullptr;
        size_t size = 0;
        if (pthread_getattr_np(pthread_self(), &attr) == 0 && pthread_attr_getstack(&attr, &low, &size) == 0
            && sp >= (uint64_t) low && sp < (uint64_t) low + size) top = std::min(top, (uint64_t) low + size);
        for (uint64_t p = (sp + 7) & ~7ull; p + 8 <= top && shown < 14; p += 8) {
            const uint64_t v = *(uint64_t *) p;
            if (v >= (uint64_t) base && v < (uint64_t) base + span) {
                auto w = where(v);
                if (w.rfind("0x", 0) != 0) {
                    say("    stack: %s", w.c_str());
                    shown++;
                }
            }
        }
        fflush(stderr);
        _exit(70);
    }

    void onSignal(int s, siginfo_t *info, void *c) {
        auto *u = static_cast<ucontext_t *>(c);
        char t[96];
        snprintf(t, sizeof(t), "signal %d (address %p)", s, info->si_addr);
        died(t, (uint64_t) u->uc_mcontext.gregs[REG_RIP], (uint64_t) u->uc_mcontext.gregs[REG_RSP]);
    }

    // ---- files ------------------------------------------------------------------------------------------------------
    const std::vector<std::string> moduleNames = {
            "libSceVideoOut", "libSceGnmDriver", "libSceSystemService", "libSceUserService", "libScePad", "libSceAudioOut"};

    std::string path(const char *p) {
        const std::string s(p);
        if (s.rfind("/app0/", 0) == 0) return (app0.empty() ? rootDir + "/app0" : app0) + s.substr(5);
        if (s.rfind("/usb", 0) == 0 && !usb) return rootDir + "/nothing" + s;
        if (s.rfind("/simword/common/lib/", 0) == 0) {
            for (const auto &m: moduleNames) {
                if (s == "/simword/common/lib/" + m + ".sprx") return "/dev/null";
            }
            return rootDir + "/nothing" + s;
        }
        if (s.rfind("/dev/", 0) == 0) return s;
        return rootDir + s;
    }

    int flags(int f) {   // FreeBSD's numbers
        int r = f & 3;
        if (f & 4) r |= O_NONBLOCK;
        if (f & 8) r |= O_APPEND;
        if (f & 0x200) r |= O_CREAT;
        if (f & 0x400) r |= O_TRUNC;
        if (f & 0x800) r |= O_EXCL;
        if (f & 0x20000) r |= O_DIRECTORY;
        return r;
    }

    int32_t orbis(int rc) { return rc >= 0 ? rc : (int32_t) (0x80020000u | (unsigned) errno); }

    int h_open(const char *p, int f, int mode) { const int r = open(path(p).c_str(), flags(f), mode); TRACE("open %s -> %d", p, r); return r; }
    int k_open(const char *p, int f, int mode) { return orbis(h_open(p, f, mode)); }
    int h_close(int fd) { return close(fd); }
    int k_close(int fd) { return orbis(close(fd)); }
    long h_read(int fd, void *b, size_t n) { return read(fd, b, n); }
    long k_read(int fd, void *b, size_t n) { const long r = read(fd, b, n); return r >= 0 ? r : orbis(-1); }
    long h_write(int fd, const void *b, size_t n) { return write(fd, b, n); }
    long k_write(int fd, const void *b, size_t n) { const long r = write(fd, b, n); return r >= 0 ? r : orbis(-1); }
    long h_readv(int fd, const iovec *v, int n) { return readv(fd, v, n); }
    long h_writev(int fd, const iovec *v, int n) { return writev(fd, v, n); }
    int h_fsync(int fd) { return fsync(fd); }
    int k_fsync(int fd) { return orbis(fsync(fd)); }
    long h_lseek(int fd, long at, int whence) { return lseek(fd, at, whence); }
    int h_mkdir(const char *p, int mode) { return mkdir(path(p).c_str(), mode); }
    int k_mkdir(const char *p, int mode) { return orbis(h_mkdir(p, mode)); }
    int h_access(const char *p, int mode) { return access(path(p).c_str(), mode); }
    int h_unlink(const char *p) { return unlink(path(p).c_str()); }
    int h_rename(const char *a, const char *b) { return rename(path(a).c_str(), path(b).c_str()); }
    int h_fcntl(int fd, int cmd, long v) {   // F_GETFL 3, F_SETFL 4 as here, O_NONBLOCK 4
        if (cmd == 3) { const int f = fcntl(fd, F_GETFL); return f < 0 ? f : (f & 3) | (f & O_NONBLOCK ? 4 : 0) | (f & O_APPEND ? 8 : 0); }
        if (cmd == 4) return fcntl(fd, F_SETFL, (v & 4 ? O_NONBLOCK : 0) | (v & 8 ? O_APPEND : 0));
        return 0;
    }
    int h_pollReal(pollfd *p, unsigned n, int ms) { return poll(p, n, ms); }
    int h_rmdir(const char *p) { return rmdir(path(p).c_str()); }
    int h_select(int n, void *, void *, void *, timeval *t) { if (n > 0) { errno = EBADF; return -1; } if (t) usleep((useconds_t) (t->tv_sec * 1000000 + t->tv_usec)); return 0; }
    long h_noNetwork() { errno = EACCES; return -1; }   // no socket leaves the simulation
    long h_refused() { errno = ENOSYS; return -1; }
    int h_fstatfs(int, void *b) { memset(b, 0, 64); return 0; }
    int h_mprotect(void *p, size_t n, int prot) { return mprotect(p, n, prot & 7); }
    int32_t k_mprotect(const void *p, size_t n, int prot) { return orbis(mprotect((void *) p, n, prot & 7)); }
    int k_unlink(const char *p) { return orbis(unlink(path(p).c_str())); }
    // a folder's entries: FreeBSD 9's struct dirent {uint32 fileno, uint16 reclen, uint8 type, uint8 namlen, name}
    int h_getdents(int fd, char *out, unsigned n) {
        struct Linux { uint64_t ino; int64_t off; uint16_t reclen; uint8_t type; char name[1]; };
        std::vector<char> raw(n);
        const long got = syscall(SYS_getdents64, fd, raw.data(), n);
        if (got <= 0) return (int) got;
        int used = 0;
        for (long at = 0; at < got;) {
            const auto *d = (const Linux *) (raw.data() + at);
            const size_t name = strlen(d->name), reclen = (8 + name + 1 + 3) & ~(size_t) 3;
            const uint32_t ino = (uint32_t) d->ino | 1; const uint16_t r16 = (uint16_t) reclen; const uint8_t len = (uint8_t) name, type = d->type == 10 ? 8 : d->type;   // (a link: the test's way to lend a file)
            
            memset(out + used, 0, reclen);
            memcpy(out + used, &ino, 4), memcpy(out + used + 4, &r16, 2), memcpy(out + used + 6, &type, 1), memcpy(out + used + 7, &len, 1);
            memcpy(out + used + 8, d->name, name);
            used += (int) reclen, at += d->reclen;
        }
        return used;
    }
    int h_ioctl(int, unsigned long, void *) { errno = ENOTTY; return -1; }
#ifndef SIM_PLAYER
    int h_poll(void *, unsigned, int) { return 0; }
#endif

    struct BsdStat {
        uint32_t dev, ino; uint16_t mode, nlink; uint32_t uid, gid, rdev; int64_t times[6]; int64_t size, blocks;
        uint32_t blksize, flags, gen, spare; int64_t birth[2];
    };
    static_assert(sizeof(BsdStat) == 120, "FreeBSD's struct stat");

    int convert(int rc, const struct stat &s, BsdStat *b) {
        if (rc == 0) {
            *b = BsdStat{};
            b->mode = (uint16_t) s.st_mode, b->size = s.st_size, b->blocks = s.st_blocks, b->blksize = 4096;
        }
        return rc;
    }
    int h_stat(const char *p, BsdStat *b) { struct stat s; const int r = stat(path(p).c_str(), &s); return convert(r, s, b); }
    int h_fstat(int fd, BsdStat *b) { struct stat s; const int r = fstat(fd, &s); return convert(r, s, b); }
    int *h_error() { return &errno; }

    // ---- memory -----------------------------------------------------------------------------------------------------
    const size_t MIB = 1u << 20;
    std::mutex memoryLock;
    int directFile = -1;
    size_t directTotal, flexibleFree;
    std::map<int64_t, size_t> directUsed;                       // physical start -> bytes
    struct Mapping { size_t bytes; int64_t physical; int prot; bool flexible; };
    std::map<uint64_t, Mapping> mappings;

    size_t k_directSize() { return directTotal; }

    int32_t k_allocateDirect(int64_t from, int64_t to, size_t bytes, size_t align, int type, int64_t *out) {
        std::lock_guard<std::mutex> l(memoryLock);
        if (bytes >= refuseDirect) return (int32_t) 0x80020023;
        if (bytes == 0 || bytes % 0x4000 || (align && (align % 0x4000 || align & (align - 1))) || type < 0 || type > 10) return (int32_t) 0x80020016;
        if (align == 0) align = 0x4000;
        int64_t at = from;
        for (const auto &u: directUsed) {
            at = (at + (int64_t) align - 1) & ~((int64_t) align - 1);
            if (at + (int64_t) bytes <= u.first) break;
            at = std::max(at, u.first + (int64_t) u.second);
        }
        at = (at + (int64_t) align - 1) & ~((int64_t) align - 1);
        if (at + (int64_t) bytes > std::min<int64_t>(to, (int64_t) directTotal)) return (int32_t) 0x80020023;
        directUsed[at] = bytes;
        *out = at;
        TRACE("direct memory: %zu MiB type %d at 0x%llx", bytes / MIB, type, (long long) at);
        return 0;
    }

    int32_t k_releaseDirect(int64_t at, size_t bytes) {
        std::lock_guard<std::mutex> l(memoryLock);
        auto it = directUsed.find(at);
        if (it == directUsed.end() || it->second != bytes) return (int32_t) 0x80020002;
        directUsed.erase(it);
        fallocate(directFile, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, at, (off_t) bytes);
        return 0;
    }

    int32_t k_mapDirect(void **address, size_t bytes, int prot, int mapFlags, int64_t at, size_t align) {
        std::lock_guard<std::mutex> l(memoryLock);
        bool inside = false;
        for (const auto &u: directUsed) inside |= at >= u.first && at + (int64_t) bytes <= u.first + (int64_t) u.second;
        if (!inside || bytes % 0x4000 || mapFlags != 0) { fault("sceKernelMapDirectMemory: bad arguments"); return (int32_t) 0x80020016; }
        if (align < 0x4000) align = 0x4000;
        auto *room = (uint8_t *) mmap(nullptr, bytes + align, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        auto *p = (uint8_t *) (((uint64_t) room + align - 1) & ~(align - 1));
        if (mmap(p, bytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, directFile, at) == MAP_FAILED) return (int32_t) 0x8002000c;
        mappings[(uint64_t) p] = {bytes, at, prot, false};
        *address = p;
        return 0;
    }

    int32_t k_availableDirect(int64_t, int64_t, size_t, int64_t *at, size_t *bytes) {
        std::lock_guard<std::mutex> l(memoryLock);
        int64_t last = 0; size_t best = 0; int64_t bestAt = 0;
        for (const auto &u: directUsed) {
            if (u.first - last > (int64_t) best) best = (size_t) (u.first - last), bestAt = last;
            last = u.first + (int64_t) u.second;
        }
        if ((int64_t) directTotal - last > (int64_t) best) best = directTotal - (size_t) last, bestAt = last;
        *at = bestAt, *bytes = best;
        return 0;
    }

    int32_t k_availableFlexible(size_t *bytes) { *bytes = flexibleFree; return 0; }

    int32_t k_reserve(void **address, size_t bytes, int, size_t) {
        void *p = mmap(nullptr, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (p == MAP_FAILED) return (int32_t) 0x8002000c;
        *address = p;
        return 0;
    }

    int32_t mapFlexible(void **address, size_t bytes, int mapFlags, bool system) {
        std::lock_guard<std::mutex> l(memoryLock);
        const bool free = system && (!gd || systemFlexibleOk);
        if (bytes >= refuseFlexible) return (int32_t) 0x8002000c;
        if (!free && bytes > flexibleFree) {
            say("flexible memory: %zu MiB asked%s, %zu MiB left: refused (ENOMEM)", bytes / MIB, system ? " as system memory" : "", flexibleFree / MIB);
            return (int32_t) 0x8002000c;
        }
        void *p = mmap((mapFlags & 0x10) ? *address : nullptr, bytes, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | ((mapFlags & 0x10) ? MAP_FIXED : 0), -1, 0);
        if (p == MAP_FAILED) return (int32_t) 0x8002000c;
        if (!free) flexibleFree -= bytes;
        *address = p;
        mappings[(uint64_t) p] = {bytes, -1, 3, true};
        return 0;
    }
    int32_t k_mapSystemFlexible(void **a, size_t n, int, int f, const char *) { return mapFlexible(a, n, f, true); }
    int32_t k_mapFlexible(void **a, size_t n, int, int f) { return mapFlexible(a, n, f, false); }
    int32_t k_munmap(void *p, size_t bytes) {
        std::lock_guard<std::mutex> l(memoryLock);
        auto it = mappings.find((uint64_t) p);
        if (it != mappings.end() && it->second.flexible) flexibleFree += it->second.bytes;
        if (it != mappings.end()) mappings.erase(it);
        return orbis(munmap(p, bytes));
    }
    int32_t k_releaseFlexible(void *, size_t) { return 0; }
    void *h_mmap(void *a, size_t n, int prot, int f, int fd, long at) {
        int g = (f & 1 ? MAP_SHARED : MAP_PRIVATE) | (f & 0x10 ? MAP_FIXED : 0) | (f & 0x1000 ? MAP_ANONYMOUS : 0);
        return mmap(a, n, prot & 7, g, f & 0x1000 ? -1 : fd, at);
    }
    int h_munmap(void *p, size_t n) { return munmap(p, n); }

    // whether [address, +bytes) is mapped direct memory the GPU may use
    bool gpuMemory(uint64_t address, size_t bytes) {
        std::lock_guard<std::mutex> l(memoryLock);
        auto it = mappings.upper_bound(address);
        if (it == mappings.begin()) return false;
        --it;
        return !it->second.flexible && address + bytes <= it->first + it->second.bytes && (it->second.prot & 0x30) == 0x30;
    }

    // ---- libSceLibcInternal's mspace: a first-fit heap would do; here: the host's, inside the given bounds -----------
    struct Space { uint64_t magic; uint8_t *base; size_t bytes; std::atomic<size_t> used; };
    Space *spaceOf(void *p) {   // as dlmalloc: the space is read before anything else
        auto *s = static_cast<Space *>(p);
        if (*(volatile uint64_t *) &s->magic != 0x5653504143453031ull) died("not an mspace", (uint64_t) __builtin_return_address(1), (uint64_t) __builtin_frame_address(0));
        return s;
    }
    void *m_create(const char *name, void *at, size_t bytes, unsigned f) {
        if (at == nullptr || bytes < 0x1000) return nullptr;
        auto *s = new (at) Space{0x5653504143453031ull, (uint8_t *) at, bytes, {0}};
        say("heap \"%s\": %zu MiB at %p flags %u", name, bytes / MIB, at, f);
        return s;
    }
    // best fit inside the given memory (what lies there matters: the graphics processor reads the heap); the book-keeping
    // is outside, so a program that writes past a block is not stopped by it
    struct Heap {
        std::mutex m;
        std::map<uint64_t, size_t> used, freeAt;
        std::multimap<size_t, uint64_t> freeBy;
        size_t peak = 0, now = 0;
        void addFree(uint64_t at, size_t n) { freeAt[at] = n; freeBy.insert({n, at}); }
        void dropFree(uint64_t at, size_t n) {
            freeAt.erase(at);
            for (auto r = freeBy.equal_range(n); r.first != r.second; ++r.first) if (r.first->second == at) { freeBy.erase(r.first); return; }
        }
    } heap;
    void *take(Space *s, size_t align, size_t n) {
        std::lock_guard<std::mutex> l(heap.m);
        if (heap.used.empty() && heap.freeAt.empty()) heap.addFree((uint64_t) s->base + 4096, s->bytes - 4096);
        if (align < 16) align = 16;
        if (n > s->bytes) return nullptr;
        n = (n + 31) & ~(size_t) 15;
        for (auto it = heap.freeBy.lower_bound(n); it != heap.freeBy.end(); ++it) {
            const uint64_t from = it->second, at = (from + align - 1) & ~(uint64_t) (align - 1);
            const size_t have = it->first;
            if (at - from + n > have) continue;
            heap.dropFree(from, have);
            if (at > from) heap.addFree(from, at - from);
            if (from + have > at + n) heap.addFree(at + n, from + have - at - n);
            heap.used[at] = n;
            heap.now += n, heap.peak = std::max(heap.peak, heap.now);
            return (void *) at;
        }
        say("heap: %zu bytes refused, %zu MiB in use", n, heap.now >> 20);
        return nullptr;
    }
    size_t give(void *p) {
        std::lock_guard<std::mutex> l(heap.m);
        auto it = heap.used.find((uint64_t) p);
        if (it == heap.used.end()) died("free() of something that is not allocated", (uint64_t) __builtin_return_address(0), (uint64_t) __builtin_frame_address(0));
        uint64_t at = it->first; size_t n = it->second;
        heap.used.erase(it), heap.now -= n;
        auto next = heap.freeAt.lower_bound(at);
        if (next != heap.freeAt.end() && at + n == next->first) { const size_t m = next->second; heap.dropFree(next->first, m); n += m; }
        next = heap.freeAt.lower_bound(at);
        if (next != heap.freeAt.begin() && (--next)->first + next->second == at) { const uint64_t b = next->first; const size_t m = next->second; heap.dropFree(b, m); at = b, n += m; }
        heap.addFree(at, n);
        return n;
    }
    size_t sizeOf(void *p) { std::lock_guard<std::mutex> l(heap.m); auto it = heap.used.find((uint64_t) p); return it == heap.used.end() ? 0 : it->second; }
    void *m_malloc(void *s, size_t n) { return take(spaceOf(s), 16, n); }
    void *m_memalign(void *s, size_t a, size_t n) { return take(spaceOf(s), a, n); }
    void *m_calloc(void *s, size_t c, size_t n) { void *p = take(spaceOf(s), 16, c * n); if (p) memset(p, 0, c * n); return p; }
    int m_free(void *s, void *p) { spaceOf(s); if (p) give(p); return 0; }
    void *m_realloc(void *s, void *p, size_t n) {
        void *q = take(spaceOf(s), 16, n);
        if (p && q) { memcpy(q, p, std::min(n, sizeOf(p))); give(p); }
        return q;
    }
    int m_stats(void *s, void *) { spaceOf(s); return 0; }
    void *m_destroy(void *) { return nullptr; }

    // ---- threads: the console's objects are pointers in the first 8 bytes, 0 = made at first use ---------------------
    std::mutex making;
    template<typename T, typename Init> T *made(void *slot, Init init) {
        auto *a = static_cast<std::atomic<T *> *>(slot);
        T *t = a->load(std::memory_order_acquire);
        if (t == nullptr || (uintptr_t) t == 1) {
            std::lock_guard<std::mutex> l(making);
            t = a->load();
            if (t == nullptr || (uintptr_t) t == 1) { t = new T; init(t); a->store(t, std::memory_order_release); }
        }
        return t;
    }
    pthread_mutex_t *mutexOf(void *m) { return made<pthread_mutex_t>(m, [](pthread_mutex_t *t) { pthread_mutex_init(t, nullptr); }); }
    pthread_cond_t *condOf(void *c) { return made<pthread_cond_t>(c, [](pthread_cond_t *t) { pthread_cond_init(t, nullptr); }); }
    pthread_rwlock_t *rwOf(void *c) { return made<pthread_rwlock_t>(c, [](pthread_rwlock_t *t) { pthread_rwlock_init(t, nullptr); }); }
    int t_mutexInit(void *m, const int *attr) {
        auto *t = new pthread_mutex_t;
        pthread_mutexattr_t a;
        pthread_mutexattr_init(&a);
        if (attr && *attr == 2) pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(t, &a);
        *static_cast<pthread_mutex_t **>(m) = t;
        return 0;
    }
    int t_mutexDestroy(void *) { return 0; }
    int t_mutexLock(void *m) { return pthread_mutex_lock(mutexOf(m)); }
    int t_mutexTry(void *m) { return pthread_mutex_trylock(mutexOf(m)); }
    int t_mutexUnlock(void *m) { return pthread_mutex_unlock(mutexOf(m)); }
    int t_attrInit(int *a) { *a = 1; return 0; }
    int t_attrType(int *a, int type) { *a = type; return 0; }
    int t_zero() { return 0; }
    int t_condInit(void *c, const void *) { *static_cast<void **>(c) = nullptr; condOf(c); return 0; }
    int t_condWait(void *c, void *m) { return pthread_cond_wait(condOf(c), mutexOf(m)); }
    int t_condTimed(void *c, void *m, const timespec *t) { const int r = pthread_cond_timedwait(condOf(c), mutexOf(m), t); return r == ETIMEDOUT ? 60 : r; }
    int t_condSignal(void *c) { return pthread_cond_signal(condOf(c)); }
    int t_condBroadcast(void *c) { return pthread_cond_broadcast(condOf(c)); }
    int t_rd(void *c) { return pthread_rwlock_rdlock(rwOf(c)); }
    int t_wr(void *c) { return pthread_rwlock_wrlock(rwOf(c)); }
    int t_un(void *c) { return pthread_rwlock_unlock(rwOf(c)); }
    std::recursive_mutex onceLock;
    int t_once(int *o, void (*f)()) {
        std::lock_guard<std::recursive_mutex> l(onceLock);
        if (*o == 0) { f(); *o = 1; }
        return 0;
    }
    void ownTls();
    struct Start { void *(*f)(void *); void *arg; };
    void *threadMain(void *p) {
        Start s = *static_cast<Start *>(p);
        delete static_cast<Start *>(p);
        stack_t alt{};
        alt.ss_sp = malloc(65536), alt.ss_size = 65536;
        sigaltstack(&alt, nullptr);
        ownTls();
        return s.f(s.arg);
    }
    // a thread's attributes: {stack bytes, detached} behind a pointer in the first 8 bytes, as the console's
    struct ThreadAttr { size_t stack = 1u << 20; int detached = 0; };
    int t_threadAttrInit(void *a) { *static_cast<ThreadAttr **>(a) = new ThreadAttr; return 0; }
    int t_threadAttrDestroy(void *a) { delete *static_cast<ThreadAttr **>(a); return 0; }
    int t_threadAttrStack(void *a, size_t n) { if (n < 16384) return EINVAL; (*static_cast<ThreadAttr **>(a))->stack = n; return 0; }
    int t_threadAttrDetach(void *a, int d) { (*static_cast<ThreadAttr **>(a))->detached = d; return 0; }
    int t_create(pthread_t *t, const void *a, void *(*f)(void *), void *arg) {
        const ThreadAttr w = a ? **static_cast<ThreadAttr *const *>(a) : ThreadAttr();
        pthread_attr_t h;
        pthread_attr_init(&h);
        pthread_attr_setstacksize(&h, std::max<size_t>(w.stack, 256 * 1024) + 256 * 1024);   // this program's own needs on top
        if (w.detached) pthread_attr_setdetachstate(&h, PTHREAD_CREATE_DETACHED);
        pthread_t dummy;
        const int r = pthread_create(t ? t : &dummy, &h, threadMain, new Start{f, arg});
        pthread_attr_destroy(&h);
        return r;
    }
    void t_name(pthread_t, const char *n) { char t[16]; snprintf(t, sizeof(t), "%s", n ? n : ""); if (t[0]) pthread_setname_np(pthread_self(), t); }
    int t_cpuClock(pthread_t, int *id) { *id = 14; return 0; }
    int t_getSched(pthread_t, int *policy, int *prio) { if (policy) *policy = 1; if (prio) *prio = 700; return 0; }
    int t_prioMax(int) { return 767; }
    int t_prioMin(int) { return 256; }
    int t_cancel(pthread_t) { return 0; }
    int32_t h_semInit(sem_t *q, int, unsigned v) { return sem_init(q, 0, v); }
    int t_join(pthread_t t, void **r) { return pthread_join(t, r); }
    int t_detach(pthread_t t) { return pthread_detach(t); }
    pthread_t t_self() { return pthread_self(); }
    int t_keyCreate(int *k, void (*d)(void *)) { pthread_key_t h; const int r = pthread_key_create(&h, d); *k = (int) h; return r; }
    void *t_get(int k) { return pthread_getspecific((pthread_key_t) k); }
    int t_set(int k, const void *v) { return pthread_setspecific((pthread_key_t) k, v); }
    std::atomic<uint64_t> affinity{0x7f};
    int t_affinity(void *, uint64_t *m) { *m = affinity; return 0; }
    int t_setAffinity(void *, uint64_t m) { affinity = m ? m : 0x7f; return 0; }

    thread_local std::map<uint64_t, uint8_t *> tls;
    size_t tlsBytes = 0, tlsFile = 0, tlsAlign = 8;
    const uint8_t *tlsImage = nullptr;
    void ownTls() {   // the program's initialised thread-local data, for the thread that runs this
        const size_t room = (tlsBytes + tlsAlign - 1) & ~(tlsAlign - 1);
        if (room == 0) return;
        auto *top = (uint8_t *) __builtin_thread_pointer();
        if (room > sizeof(simProgramTls) || simProgramTls + sizeof(simProgramTls) != (char *) top) { fault("the program's thread-local data has no place"); _exit(69); }
        memset(top - room, 0, room);
        memcpy(top - room, tlsImage, tlsFile);
    }
    struct TlsIndex { uint64_t module, offset; };
    void *h_tls(TlsIndex *i) {
        uint8_t *&b = tls[i->module];
        if (b == nullptr) b = (uint8_t *) calloc(1, tlsBytes + 64);
        return b + i->offset;
    }

    int h_clock(int id, timespec *t) { return clock_gettime(id == 0 || (id >= 9 && id <= 10) ? CLOCK_REALTIME : id == 14 ? CLOCK_THREAD_CPUTIME_ID : id == 1 || id == 2 || id == 15 ? CLOCK_PROCESS_CPUTIME_ID : CLOCK_MONOTONIC, t); }
    int h_nanosleep(const timespec *a, timespec *b) { return nanosleep(a, b); }
    uint64_t k_time() { return (uint64_t) (now() * 1e6); }
    int32_t k_usleep(unsigned us) { usleep(us); return 0; }
    long h_sysconf(int n) { return n == 58 || n == 57 ? 7 : n == 47 ? 16384 : -1; }
    int h_raise(int s) { died("raise / abort", (uint64_t) __builtin_return_address(0), (uint64_t) __builtin_frame_address(0)); return s; }

    // ---- video output -----------------------------------------------------------------------------------------------
    struct Attribute { int32_t format, tiling, aspect; uint32_t width, height, pitch, option, reserved; uint64_t reserved1; };
    static_assert(sizeof(Attribute) == 40, "attribute");
    struct Video {
        std::mutex m;
        bool open = false, hidden = false, pq = false;
        double hz = 60000.0 / 1001;
        uint64_t refresh = 3;
        Attribute groups[16]{};
        bool groupUsed[16]{};
        int slotGroup[16];
        void *slot[16]{};
        std::vector<std::pair<int, int64_t>> queue;
        int current = -1, shotsTaken = 0;
        int64_t arg = -1;
        uint64_t flips = 0, refused = 0, unseen = 0, flipTime = 0;
        double epoch = 0; uint64_t epochCount = 0;
        uint64_t lastTick = 0;
        uint64_t ticks() { return epochCount + (uint64_t) ((now() - epoch) * hz); }
        void advance() {   // one queued flip per vertical blank
            const uint64_t t = ticks();
            while (lastTick < t) {
                lastTick++;
                if (!queue.empty()) {
                    current = queue.front().first, arg = queue.front().second;
                    queue.erase(queue.begin());
                    flips++;
                    flipTime = (uint64_t) (now() * 1e6);
                    if (!hidden) unseen++;
                }
            }
        }
        void rate(uint64_t r) {
            const double n = r == 1 ? 24000.0 / 1001 : r == 2 ? 50 : 60000.0 / 1001;
            advance();
            epochCount = ticks(), epoch = now(), hz = n, refresh = r == 1 || r == 2 ? r : 3, lastTick = epochCount;
        }
    } video;

    void shot(const char *why) {
        std::lock_guard<std::mutex> l(video.m);
        video.advance();
        if (!shots || video.current < 0) return;
        const Attribute &a = video.groups[video.slotGroup[video.current]];
        const auto *px = static_cast<const uint32_t *>(video.slot[video.current]);
        char name[64];
        snprintf(name, sizeof(name), "/shot-%02d.ppm", ++video.shotsTaken);
        FILE *f = fopen((rootDir + name).c_str(), "wb");
        fprintf(f, "P6\n%u %u\n255\n", a.width, a.height);
        const bool ten = (uint32_t) a.format == 0x88740000u;
        std::vector<uint8_t> row(a.width * 3);
        for (uint32_t y = 0; y < a.height; y++) {
            for (uint32_t x = 0; x < a.width; x++) {
                const uint32_t w = px[y * a.pitch + x];
                row[3 * x] = (uint8_t) (ten ? w >> 22 : w >> 16), row[3 * x + 1] = (uint8_t) (ten ? w >> 12 : w >> 8), row[3 * x + 2] = (uint8_t) (ten ? w >> 2 : w);
            }
            fwrite(row.data(), 1, row.size(), f);
        }
        fclose(f);
        say("picture %s (%s, buffer %d, format 0x%08x%s)", name + 1, why, video.current, (unsigned) a.format, video.pq ? ", HDR mode" : "");
    }

    int32_t v_open(int32_t user, int32_t bus, int32_t index, const void *) {
        if (user != 0xff || bus != 0 || index != 0) { fault("sceVideoOutOpen(%d, %d, %d)", user, bus, index); return (int32_t) 0x80290001; }
        if (video.open) return (int32_t) 0x80290009;
        video.open = true;
        for (int &s: video.slotGroup) s = -1;
        video.epoch = now();
        return 1;
    }
    int32_t v_close(int32_t h) { if (h != 1 || !video.open) return (int32_t) 0x8029000b; video.open = false; return 0; }
    void v_attribute(Attribute *a, uint32_t format, uint32_t tiling, uint32_t aspect, uint32_t w, uint32_t h, uint32_t pitch) {
        *a = Attribute{};
        a->format = (int32_t) format, a->tiling = (int32_t) tiling, a->aspect = (int32_t) aspect, a->width = w, a->height = h, a->pitch = pitch;
    }
    int32_t v_register(int32_t h, int32_t first, void *const *addresses, int32_t n, const Attribute *a) {
        std::lock_guard<std::mutex> l(video.m);
        if (h != 1 || !video.open) return (int32_t) 0x8029000b;
        const auto f = (uint32_t) a->format;
        if (f != 0x80000000u && f != 0x80002200u && f != 0x88060000u && f != 0x88740000u) { fault("pixel format 0x%08x", f); return (int32_t) 0x80290003; }
        if (first < 0 || n < 1 || first + n > 16) return (int32_t) 0x8029000a;
        for (int i = 0; i < n; i++) {
            if (video.slotGroup[first + i] >= 0) return (int32_t) 0x80290010;
            if ((uint64_t) addresses[i] % 0x10000 || !gpuMemory((uint64_t) addresses[i], (size_t) a->pitch * a->height * 4)) {
                fault("display buffer %d at %p is not GPU-visible direct memory", i, addresses[i]);
                return (int32_t) 0x80290002;
            }
        }
        for (int g = 0; g < 16; g++) {
            if (!video.groupUsed[g]) {
                video.groupUsed[g] = true, video.groups[g] = *a;
                for (int i = 0; i < n; i++) video.slotGroup[first + i] = g, video.slot[first + i] = addresses[i];
                return g;
            }
        }
        return (int32_t) 0x80290007;
    }
    int32_t v_unregister(int32_t, int32_t g) {
        std::lock_guard<std::mutex> l(video.m);
        if (g < 0 || g > 15 || !video.groupUsed[g]) return (int32_t) 0x8029000a;
        video.groupUsed[g] = false;
        for (int &s: video.slotGroup) if (s == g) s = -1;
        return 0;
    }
    int32_t v_flip(int32_t h, int32_t index, int32_t mode, int64_t arg) {
        std::lock_guard<std::mutex> l(video.m);
        video.advance();
        if (h != 1 || !video.open) return (int32_t) 0x8029000b;
        if (index < -1 || index > 15 || (index >= 0 && video.slotGroup[index] < 0)) { fault("flip of unregistered buffer %d", index); return (int32_t) 0x8029000a; }
        if (mode != 1) { fault("flip mode %d", mode); return (int32_t) 0x80290001; }
        if (video.queue.size() >= 16) { video.refused++; return (int32_t) 0x80290012; }
        const bool ten = (uint32_t) video.groups[video.slotGroup[index]].format == 0x88740000u;
        if (ten != video.pq) TRACE("flip of a %s buffer in %s mode", ten ? "PQ" : "SDR", video.pq ? "PQ" : "SDR");
        video.queue.push_back({index, arg});
        return 0;
    }
    int32_t v_flipStatus(int32_t, uint8_t *out) {
        std::lock_guard<std::mutex> l(video.m);
        video.advance();
        struct { uint64_t count, time, tsc; int64_t arg; uint64_t submit, r; int32_t gc, pending, current; uint32_t r1; } s{};
        s.count = video.flips, s.time = video.flipTime, s.arg = video.arg, s.pending = (int32_t) video.queue.size(), s.current = video.current;
        memcpy(out, &s, sizeof(s));
        return 0;
    }
    int32_t v_vblank(int32_t, uint8_t *out) {
        std::lock_guard<std::mutex> l(video.m);
        video.advance();
        struct { uint64_t count, time, tsc, r; uint8_t f[8]; } s{};
        s.count = video.lastTick, s.time = (uint64_t) ((video.epoch + (double) (video.lastTick - video.epochCount) / video.hz) * 1e6);
        memcpy(out, &s, sizeof(s));
        return 0;
    }
    int32_t v_resolution(int32_t, uint8_t *out) {
        struct { int32_t fw, fh, pw, ph; uint64_t refresh; float inches; uint16_t flags, r0; uint32_t r1[3]; } s{1920, 1080, 1920, 1080, video.refresh, 50, 0, 0, {}};
        memcpy(out, &s, 44);
        return 0;
    }
    void v_any(uint8_t *mode, uint32_t size) { memset(mode, 0xff, size); memcpy(mode, &size, 4); }
    int32_t v_configure(int32_t h, uint32_t reserved, const uint8_t *mode, const void *, uint32_t size, uint32_t) {
        std::lock_guard<std::mutex> l(video.m);
        if (h != 1 || reserved != 0 || size != 32) { fault("ConfigureOutputMode arguments"); return (int32_t) 0x80290001; }
        uint64_t r; memcpy(&r, mode + 8, 8);
        if (mode[6] != 0xff && mode[6] != 12) return (int32_t) 0x80290001;
        if (r != ~0ull) return (int32_t) 0x80290016;   // the console: every request that names a rate
        if (mode[6] == 12 && !hdr) return (int32_t) 0x80290013;
        usleep(290000);   // the console: 293 ms to PQ, 280 ms back
        video.pq = mode[6] == 12;
        TRACE("output mode: %s %.3f Hz", video.pq ? "BT.2020 PQ" : "SDR", video.hz);
        return 0;
    }
    bool hdrScreen = false;   // --hdr-screen: a television that takes BT.2020 PQ
    int32_t v_capability(int32_t, uint64_t *c, uint32_t) { *c = !hdr ? 0 : hdrScreen ? 0x85 : 0x5; return 0; }   // 0x5: the console with the owner's TV (no HDR)
    int32_t v_currentMode() { return (int32_t) 0x80290018; }

    // ---- the GPU ----------------------------------------------------------------------------------------------------
    std::atomic<uint64_t> submits{0}, dispatches{0};
    std::atomic<double> lastDone{0};

    template<typename Run> void rows(uint32_t groupsX, uint32_t n, Run run) {
        std::atomic<uint32_t> next{0};
        std::vector<std::thread> team;
        for (int t = 0; t < 4; t++) {
            team.emplace_back([&] { for (uint32_t y; (y = next.fetch_add(8)) < n;) nativecl::dispatchRows(groupsX, y, std::min(8u, n - y), run); });
        }
        for (auto &t: team) t.join();
    }

#ifdef SIM_PLAYER
    template<typename Run> void uiRows(uint32_t groupsX, uint32_t first, uint32_t n, Run run) {
        for (uint32_t y = first; y < first + n; y++) for (uint32_t x = 0; x < groupsX; x++) for (uint32_t i = 0; i < 64; i++) {
            nativeui::current.groupX = x, nativeui::current.groupY = y, nativeui::current.item = i;
            run();
        }
    }
#endif

    int32_t g_state(uint32_t *w, uint32_t n) { w[0] = pm4::header(pm4::NOP, n - 1, 0); memset(w + 1, 0, (n - 1) * 4); return (int32_t) n; }
    // --gpu: what a list reads, remembered when it is sent and compared when it ends
    struct Kept { const uint8_t *at; size_t bytes, step; uint64_t sum; const char *what; };
    uint64_t sumOf(const uint8_t *p, size_t bytes, size_t step) {
        uint64_t v = 1469598103934665603ull;
        for (size_t i = 0; i + 8 <= bytes; i += step) { uint64_t w; memcpy(&w, p + i, 8); v = (v ^ w) * 1099511628211ull; v ^= v >> 31; }
        return v;
    }
    struct GpuModel {
        bool on = false;
        double usual = 1.4, spike = 0, others = 0;
        unsigned every = 0;
        struct Work { std::vector<std::vector<uint32_t>> lists; std::vector<Kept> kept; double at; bool ours; };
        std::mutex m;
        std::condition_variable news;
        std::deque<Work> queue;
        uint64_t drawn = 0, changed = 0;
        double busyUntil = 0, worst = 0;
    } gpu;
    thread_local std::vector<Kept> *keeping = nullptr;
    void keep(uint64_t at, size_t bytes, size_t step, const char *what) {
        if (keeping != nullptr && bytes >= 8) keeping->push_back({(const uint8_t *) at, bytes, step, sumOf((const uint8_t *) at, bytes, step), what});
    }
    enum class Run { Now, Look, End };   // everything at once; --gpu: what it reads, when sent; its labels, at its end

    int32_t execute(uint32_t count, void **lists, uint32_t *bytes, Run mode, bool *ours = nullptr);

    void gpuLoop() {
        for (;;) {
            GpuModel::Work w;
            {
                std::unique_lock<std::mutex> l(gpu.m);
                gpu.news.wait(l, [] { return !gpu.queue.empty(); });
                w = std::move(gpu.queue.front());
                gpu.queue.pop_front();
            }
            const bool longOne = w.ours && gpu.every > 0 && ++gpu.drawn % gpu.every == 0;
            const double end = std::max(w.at, gpu.busyUntil) + (longOne ? gpu.spike : w.ours ? gpu.usual : gpu.others) / 1000;
            while (now() < end) usleep((useconds_t) std::max(20.0, (end - now()) * 5e5));
            gpu.busyUntil = end;
            for (const Kept &k: w.kept) {
                if (sumOf(k.at, k.bytes, k.step) != k.sum && gpu.changed++ < 10) fault("the graphics processor's %s changed while it was read", k.what);
            }
            std::vector<void *> at;
            std::vector<uint32_t> bytes;
            for (auto &l: w.lists) at.push_back(l.data()), bytes.push_back((uint32_t) l.size() * 4);
            execute((uint32_t) at.size(), at.data(), bytes.data(), Run::End);
        }
    }

    int32_t g_submit(uint32_t count, void **lists, uint32_t *bytes, void **, uint32_t *) {
        submits++;
        if (!gpu.on) return execute(count, lists, bytes, Run::Now);
        GpuModel::Work w;
        bool ours = false;
        keeping = &w.kept;
        const int32_t rc = execute(count, lists, bytes, Run::Look, &ours);
        keeping = nullptr;
        if (rc != 0) return rc;
        for (uint32_t i = 0; i < count; i++) {
            const auto *from = (const uint32_t *) lists[i];
            w.lists.emplace_back(from, from + bytes[i] / 4);
            w.kept.push_back({(const uint8_t *) from, bytes[i], 8, sumOf((const uint8_t *) from, bytes[i], 8), "command list"});
        }
        w.at = now(), w.ours = ours;
        std::lock_guard<std::mutex> l(gpu.m);
        gpu.queue.push_back(std::move(w));
        gpu.news.notify_one();
        return 0;
    }

    int32_t execute(uint32_t count, void **lists, uint32_t *bytes, Run mode, bool *ours) {
        uint32_t reg[0x60] = {};
        for (uint32_t l = 0; l < count; l++) {
            if (mode != Run::End && !gpuMemory((uint64_t) lists[l], bytes[l])) { fault("a command list outside GPU memory"); return (int32_t) 0x80d11000; }
            const std::string wrong = pm4::walk((const uint32_t *) lists[l], bytes[l] / 4, [&](uint32_t op, const uint32_t *d, size_t n, uint32_t) -> std::string {
                if (op == pm4::SET_SH_REG) {
                    for (size_t i = 1; i < n; i++) if (d[0] + i - 1 >= 0x200 && d[0] + i - 1 < 0x260) reg[d[0] + i - 1 - 0x200] = d[i];
                } else if (op == pm4::DISPATCH_DIRECT) {
                    if (mode == Run::End) return "";
                    dispatches++;
                    const uint64_t code = ((uint64_t) reg[pm4::PGM_LO - 0x200] | (uint64_t) reg[pm4::PGM_LO + 1 - 0x200] << 32) << 8;
                    const gpukernels::Kernel *k = nullptr;
                    for (const auto *c: gpukernels::ALL) if (memcmp((const void *) code, gpukernels::CODE + c->start, 256) == 0) k = c;
#ifdef SIM_PLAYER
                    if (k == nullptr) { static int told = 0; if (told++ < 3) say("a GPU program that is not modelled (the app's own colour / motion work): left out"); return ""; }
                    if (k == &gpukernels::ui) {
                        const uint32_t *r = reg + (pm4::USER_DATA_0 - 0x200);
                        const uint64_t from = (uint64_t) r[k->argumentRegister] | (uint64_t) r[k->argumentRegister + 1] << 32;
                        if (!gpuMemory(from, k->argumentBytes)) return "arguments outside GPU memory";
                        gpukernels::UiArgs a; memcpy(&a, (const void *) from, sizeof(a));
                        if (!gpuMemory(a.prims, 144) || !gpuMemory(a.bins, 64) || !gpuMemory(a.out, (size_t) a.outPitch * a.outH * 4)) return "ui: a list or the layer outside GPU memory";
                        const auto *prims = (const uint32_t *) a.prims, *bins = (const uint32_t *) a.bins;
                        uint32_t count = 0;   // every texture it reads is the graphics processor's to read
                        for (uint32_t b = 0; b < a.binsX * ((a.outH + 31) / 32); b++) for (uint32_t i = 0; i < bins[2 * b + 1]; i++) count = std::max(count, bins[bins[2 * b] + i] + 1);
                        for (uint32_t i = 0; i < count; i++) {
                            const uint32_t *p = prims + i * nativeui::KERNEL_UP_WORDS;
                            if (!(p[nativeui::KERNEL_UP_FLAGS] & nativeui::KERNEL_UF_TEXTURE)) continue;
                            const uint64_t t = (uint64_t) p[nativeui::KERNEL_UP_TEXTURE] | (uint64_t) p[nativeui::KERNEL_UP_TEXTURE + 1] << 32;
                            if (!gpuMemory(t, 4)) return "ui: a texture outside GPU memory";
                        }
                        if (mode == Run::Look) {
                            *ours = true;
                            keep(from, k->argumentBytes, 8, "arguments");
                            keep(a.prims, (size_t) count * nativeui::KERNEL_UP_WORDS * 4, 8, "list of the interface");
                            keep(a.bins, (size_t) a.binsX * ((a.outH + 31) / 32) * 8, 8, "squares of the interface");
                            for (uint32_t i = 0; i < count; i++) {
                                const uint32_t *p = prims + i * nativeui::KERNEL_UP_WORDS;
                                if (!(p[nativeui::KERNEL_UP_FLAGS] & nativeui::KERNEL_UF_TEXTURE)) continue;
                                const uint32_t size = p[nativeui::KERNEL_UP_TEXTURE_SIZE];
                                keep((uint64_t) p[nativeui::KERNEL_UP_TEXTURE] | (uint64_t) p[nativeui::KERNEL_UP_TEXTURE + 1] << 32,
                                     (size_t) p[nativeui::KERNEL_UP_TEXTURE + 3] * (size >> 16) * 4, 4104, "texture or text");
                            }
                            return "";
                        }
                        std::atomic<uint32_t> next{0};
                        std::vector<std::thread> team;
                        for (int t = 0; t < 4; t++) team.emplace_back([&] { for (uint32_t y; (y = next.fetch_add(4)) < d[1];) uiRows(d[0], y, std::min(4u, d[1] - y), [&] { nativeui::ui(prims, bins, (uint32_t *) a.out, a.outPitch, a.outW, a.outH, a.binsX, a.clear); }); });
                        for (auto &t: team) t.join();
                        return "";
                    }
#endif
                    if (k == nullptr) return *(const uint32_t *) code == 0xbf810000u ? "" : "a program the simulation does not know (other kernels_gen.h?)";
                    const uint32_t *u = reg + (pm4::USER_DATA_0 - 0x200);
                    const uint64_t at = (uint64_t) u[k->argumentRegister] | (uint64_t) u[k->argumentRegister + 1] << 32;
                    if (!gpuMemory(at, k->argumentBytes)) return "arguments outside GPU memory";
                    if (k == &gpukernels::compose) {
                        gpukernels::ComposeArgs a; memcpy(&a, (const void *) at, sizeof(a));
                        if (!gpuMemory(a.luma, (size_t) a.lumaPitch * a.srcH) || !gpuMemory(a.cb, (size_t) a.chromaPitch * ((a.srcH + 1) / 2))
                            || !gpuMemory(a.cr, (size_t) a.chromaPitch * ((a.srcH + 1) / 2)) || !gpuMemory(a.table, 4096) || !gpuMemory(a.out, (size_t) a.outPitch * d[1] * 4)) return "compose: a plane outside GPU memory";
                        if (mode == Run::Look) {
                            if (ours != nullptr) *ours = true;
                            keep(at, k->argumentBytes, 8, "arguments");
                            keep(a.table, 65536, 8, "table");
                            if (a.dstW > 0) {
                                keep(a.luma, (size_t) a.lumaPitch * a.srcH, 20488, "picture");
                                keep(a.cb, (size_t) a.chromaPitch * (a.srcH / 2), 20488, "picture's colour");
                                keep(a.cr, (size_t) a.chromaPitch * (a.srcH / 2), 20488, "picture's colour");
                            }
                            std::lock_guard<std::mutex> l(video.m);
                            video.advance();
                            for (int i = 0; i < 16; i++) if (video.slotGroup[i] >= 0 && (uint64_t) video.slot[i] == a.out) {
                                bool waits = i == video.current;
                                for (const auto &q: video.queue) waits |= q.first == i;
                                if (waits) fault("drawn into the display buffer on the screen or waiting for it (%d)", i);
                            }
                            return "";
                        }
                        rows(d[0], d[1], [&] { nativecl::compose((const uint8_t *) a.luma, (const uint8_t *) a.cb, (const uint8_t *) a.cr, (const uint32_t *) a.table, (const uint32_t *) a.ui, (uint32_t *) a.out, a.fmt, a.lumaPitch, a.chromaPitch, a.srcW, a.srcH, a.stepX, a.stepY, a.dstX, a.dstY, a.dstW, a.dstH, a.outPitch, a.outW, a.outFormat, a.taps, a.uiPitch); });
                    } else {
                        gpukernels::CardArgs a; memcpy(&a, (const void *) at, sizeof(a));
                        if (!gpuMemory(a.codes, 64) || !gpuMemory(a.out, (size_t) a.outPitch * d[1] * 4)) return "card: memory";
                        rows(d[0], d[1], [&] { nativecl::card((const uint32_t *) a.codes, (uint32_t *) a.out, a.outPitch, a.outW, a.outFormat, a.stepMul, a.barMul, a.rampMul, a.bandMul, a.checkerW); });
                    }
                } else if (op == pm4::EVENT_WRITE_EOP) {
                    if (mode == Run::Look) return "";
                    const uint64_t at = (uint64_t) d[1] | (uint64_t) (d[2] & 0xffff) << 32;
                    if (!gpuMemory(at, 8)) return "a label outside GPU memory";
                    if (d[2] >> 29 == pm4::WRITE_CLOCK) *(uint64_t *) at = (uint64_t) (now() * 1e8) + 1;
                    else __atomic_store_n((uint32_t *) at, d[3], __ATOMIC_RELEASE);
                }
                return "";
            });
            if (!wrong.empty()) { fault("GPU commands: %s", wrong.c_str()); return (int32_t) 0x80d11000; }
        }
        return 0;
    }
    int32_t g_done() { lastDone = now(); return 0; }

    // ---- system -----------------------------------------------------------------------------------------------------
    [[noreturn]] void finish() {
        if (video.open) fault("the process ends with the video output open (NATIVE2 VNAT00006: CE-34878-0)");
        say("heap: at most %zu MiB in use", heap.peak >> 20);
        say("CLEAN EXIT to the menu; %llu flips (%llu behind the splash screen), %llu GPU submits, %llu dispatches, %d errors",
            (unsigned long long) video.flips, (unsigned long long) video.unseen, (unsigned long long) submits, (unsigned long long) dispatches, errors);
        if (video.unseen > 4) { fault("%llu pictures were never visible: the splash screen was still there", (unsigned long long) video.unseen); }
        fflush(stderr);
        _exit(errors ? 71 : 0);
    }
    int32_t s_hide() { std::lock_guard<std::mutex> l(video.m); video.advance(); video.hidden = true; say("splash screen hidden"); return 0; }
    int32_t s_loadExec(const char *p, const char **) { if (strcmp(p, "exit") == 0) finish(); return (int32_t) 0x80a10003; }
    void h_exit(int rc) { say("PROCESS ENDED by _exit(%d): the console shows CE-34878-0", rc); fflush(stderr); _exit(72); }
    int32_t u_init(const void *) { return 0; }
    int32_t u_user(int32_t *u) { *u = 0x10000001; return 0; }
    int32_t p_init() { return 0; }
    int32_t p_open(int32_t, int32_t, int32_t, const void *) { return 1; }
    int32_t p_read(int32_t, uint8_t *d) {
        static int polls = 0;
        static double last = -10;
        memset(d, 0, 120);
        if (now() - last > 0.5) { polls = 0; shot("question"); }   // a new question
        last = now();
        const uint32_t b = ++polls > 4 ? (uint32_t) padButton : 0;
        memcpy(d, &b, 4);
        return 0;
    }
#ifdef SIM_PLAYER
    // ---- for the player ---------------------------------------------------------------------------------------------
    struct Press { double at; uint32_t button; };
    std::vector<Press> script;
    std::vector<double> shotTimes;
    int32_t p_script(int32_t, uint8_t *d) {   // sticks at rest, connected; a button is held for 120 ms
        memset(d, 0, 120);
        d[4] = d[5] = d[6] = d[7] = 128;
        d[76] = 1;
        uint32_t b = 0;
        for (const Press &p: script) if (now() >= p.at && now() < p.at + 0.12) b |= p.button;
        memcpy(d, &b, 4);
        return 0;
    }
    int32_t p_ok() { return 0; }
    int32_t p_openOnce() { static bool open = false; if (open) return (int32_t) 0x80920004; open = true; return 1; }   // "already opened"
    int32_t u_list(int32_t *ids) { ids[0] = 0x10000001, ids[1] = ids[2] = ids[3] = -1; return 0; }
    struct Port { uint32_t grain = 0, rate = 48000; double next = 0; uint64_t buffers = 0; } port[8];
    int32_t a_open(int32_t, int32_t, int32_t, uint32_t length, uint32_t rate, uint32_t) {
        for (int i = 0; i < 8; i++) if (port[i].grain == 0) { port[i] = {length, rate, now(), 0}; say("sound output: %u frames at %u Hz", length, rate); return i + 1; }
        return (int32_t) 0x80260009;
    }
    int32_t a_close(int32_t h) { if (h < 1 || h > 8) return (int32_t) 0x80260004; say("sound output closed after %llu buffers", (unsigned long long) port[h - 1].buffers); port[h - 1].grain = 0; return 0; }
    int32_t a_output(int32_t h, const void *samples) {   // returns when the buffer before has been played
        if (h < 1 || h > 8 || port[h - 1].grain == 0) return (int32_t) 0x80260004;
        Port &p = port[h - 1];
        const double t = now();
        if (p.next > t) usleep((useconds_t) ((p.next - t) * 1e6));
        if (samples == nullptr) return 0;   // only waits for what was given before (SDL after every buffer)
        // SDL gives the next buffer a little after the one before ended: the console plays on (its sound ran at 1.00x)
        p.next = (t - p.next < 0.006 ? p.next : t) + (double) p.grain / p.rate;
        p.buffers++;
        return (int32_t) p.grain;
    }
    int32_t s_status(void *out) { memset(out, 0, 16); return 0; }
    int32_t s_param(int32_t, int32_t *v) { *v = 1; return 0; }
    int32_t k_notify(int, const uint8_t *request, size_t n, int) { say("notification: %.200s", n > 45 ? (const char *) request + 45 : ""); return 0; }
    int32_t k_debug(int, const char *) { return 0; }
    int32_t n_dns() { return (int32_t) 0x80410101; }
#endif

    struct SwVersion { uint64_t size; char text[28]; uint32_t version; };
    int32_t k_version(SwVersion *v) { strcpy(v->text, "13.020.001"); v->version = 0x13020001; return 0; }
    int32_t k_neo() { return 0; }
    const char *k_word() { return "simword"; }
    int k_cpumode() { return 0; }
    void *processParam = nullptr;       // crt1's, in .data.sce_process_param
    void *k_procParam() { return processParam; }

    struct Segment { void *at; uint32_t size; int32_t prot; };
    struct ModuleInfo { size_t size; char name[256]; Segment seg[4]; uint32_t count; uint8_t print[20]; };
    std::vector<std::pair<int, std::string>> loaded = {{0, "eboot.bin"}, {0x2001, "libkernel_sys.sprx"}, {2, "libSceLibcInternal.sprx"}, {0x12, "libSceSysmodule.sprx"}, {0x2014, "game_patch.prx"}};
    int32_t k_list(int32_t *h, size_t max, size_t *n) { size_t i = 0; for (auto &m: loaded) if (i < max) h[i++] = m.first; *n = i; return 0; }
    int32_t k_info(int32_t h, ModuleInfo *i) {
        if (i->size != sizeof(ModuleInfo)) { fault("module info size %zu", i->size); return (int32_t) 0x80020016; }
        for (auto &m: loaded) {
            if (m.first == h) {
                strcpy(i->name, m.second.c_str());
                i->count = 1;
                i->seg[0] = {&__executable_start, (uint32_t) (&etext - &__executable_start), 5};
                return 0;
            }
        }
        return (int32_t) 0x80020003;
    }
    int loadModule(const std::string &name) {
        for (auto &m: loaded) if (m.second == name + ".sprx") return m.first;
        loaded.push_back({0x20 + (int) loaded.size(), name + ".sprx"});
        return loaded.back().first;
    }
    int32_t k_load(const char *p, size_t, const void *, uint32_t, void *, int *) {
        for (const auto &m: moduleNames) if (std::string(p) == "/simword/common/lib/" + m + ".sprx") return loadModule(m);
        say("module %s: not modelled, refused", p);
        return (int32_t) 0x80020002;
    }
    int32_t s_sysmodule(uint32_t id) { say("sceSysmoduleLoadModule(0x%x): not modelled, refused", id); return (int32_t) 0x805a1000; }
    int32_t s_sysmoduleInternal(uint32_t id) {
        switch (id & 0xff) {
            case 0x10: loadModule("libSceSystemService"); return 0;
            case 0x11: loadModule("libSceUserService"); return 0;
            case 0x24: loadModule("libScePad"); return 0;
            case 0x01: loadModule("libSceAudioOut"); return 0;
            default: say("sceSysmoduleLoadModuleInternal(0x%x): not modelled, refused", id); return (int32_t) 0x805a1000;
        }
    }
    int32_t k_dlsym(int32_t h, const char *name, void **out);

    typedef void *Any;
#define F(name, fn) {name, (Any) fn}
    const std::map<std::string, std::map<std::string, Any>> modules = {
            {"libSceVideoOut.sprx", {F("sceVideoOutOpen", v_open), F("sceVideoOutClose", v_close), F("sceVideoOutSetBufferAttribute", v_attribute),
                    F("sceVideoOutRegisterBuffers", v_register), F("sceVideoOutUnregisterBuffers", v_unregister), F("sceVideoOutSubmitFlip", v_flip),
                    F("sceVideoOutGetFlipStatus", v_flipStatus), F("sceVideoOutGetVblankStatus", v_vblank), F("sceVideoOutGetResolutionStatus", v_resolution),
                    F("sceVideoOutModeSetAny_", v_any), F("sceVideoOutConfigureOutputMode_", v_configure), F("sceVideoOutGetDeviceCapabilityInfo_", v_capability), F("sceVideoOutGetCurrentOutputMode_", v_currentMode)}},
            {"libSceGnmDriver.sprx", {F("sceGnmDrawInitDefaultHardwareState350", g_state), F("sceGnmSubmitCommandBuffers", g_submit), F("sceGnmSubmitDone", g_done)}},
            {"libSceSystemService.sprx", {F("sceSystemServiceHideSplashScreen", s_hide), F("sceSystemServiceLoadExec", s_loadExec)}},
            {"libSceUserService.sprx", {F("sceUserServiceInitialize", u_init), F("sceUserServiceGetInitialUser", u_user)}},
            {"libScePad.sprx", {F("scePadInit", p_init), F("scePadOpen", p_open), F("scePadReadState", p_read)}},
            {"libkernel_sys.sprx", {F("scePthreadSelf", t_self), F("scePthreadGetaffinity", t_affinity), F("scePthreadSetaffinity", t_setAffinity), F("sceKernelGetCpumode", k_cpumode)}},
    };
    const std::map<std::string, Any> imports = {
            F("open", h_open), F("sceKernelOpen", k_open), F("close", h_close), F("sceKernelClose", k_close), F("read", h_read), F("_read", h_read),
            F("sceKernelRead", k_read), F("write", h_write), F("_write", h_write), F("sceKernelWrite", k_write), F("_readv", h_readv), F("_writev", h_writev),
            F("fsync", h_fsync), F("sceKernelFsync", k_fsync), F("lseek", h_lseek), F("mkdir", h_mkdir), F("sceKernelMkdir", k_mkdir), F("access", h_access),
            F("unlink", h_unlink), F("rename", h_rename), F("fcntl", h_fcntl), F("ioctl", h_ioctl),
#ifdef SIM_PLAYER
            F("poll", h_pollReal),
#else
            F("poll", h_poll),
#endif
             F("stat", h_stat), F("lstat", h_stat), F("fstat", h_fstat),
            F("__error", h_error), F("__tls_get_addr", h_tls), F("_exit", h_exit), F("raise", h_raise), F("mmap", h_mmap), F("munmap", h_munmap),
            F("sigaction", t_zero), F("sigprocmask", t_zero), F("signal", t_zero), F("sysconf", h_sysconf), F("clock_gettime", h_clock), F("nanosleep", h_nanosleep),
            F("sched_yield", sched_yield), F("getrusage", getrusage), F("gettimeofday", gettimeofday),
            F("pthread_mutex_init", t_mutexInit), F("pthread_mutex_destroy", t_mutexDestroy), F("pthread_mutex_lock", t_mutexLock), F("pthread_mutex_trylock", t_mutexTry),
            F("pthread_mutex_unlock", t_mutexUnlock), F("pthread_mutexattr_init", t_attrInit), F("pthread_mutexattr_settype", t_attrType), F("pthread_mutexattr_destroy", t_zero),
            F("pthread_cond_init", t_condInit), F("pthread_cond_destroy", t_zero), F("pthread_cond_wait", t_condWait), F("pthread_cond_timedwait", t_condTimed),
            F("pthread_cond_signal", t_condSignal), F("pthread_cond_broadcast", t_condBroadcast), F("pthread_rwlock_rdlock", t_rd), F("pthread_rwlock_wrlock", t_wr),
            F("pthread_rwlock_unlock", t_un), F("pthread_once", t_once), F("pthread_create", t_create), F("pthread_join", t_join), F("pthread_detach", t_detach),
            F("pthread_self", t_self), F("pthread_key_create", t_keyCreate), F("pthread_getspecific", t_get), F("pthread_setspecific", t_set),
            F("pthread_setcancelstate", t_zero), F("__pthread_cleanup_push_imp", t_zero), F("__pthread_cleanup_pop_imp", t_zero), F("pthread_sigmask", t_zero),
            F("sceKernelGetDirectMemorySize", k_directSize), F("sceKernelAllocateDirectMemory", k_allocateDirect), F("sceKernelReleaseDirectMemory", k_releaseDirect),
            F("sceKernelMapDirectMemory", k_mapDirect), F("sceKernelAvailableDirectMemorySize", k_availableDirect), F("sceKernelAvailableFlexibleMemorySize", k_availableFlexible),
            F("sceKernelReserveVirtualRange", k_reserve), F("sceKernelMapNamedSystemFlexibleMemory", k_mapSystemFlexible), F("sceKernelMapFlexibleMemory", k_mapFlexible),
            F("sceKernelMunmap", k_munmap), F("sceKernelReleaseFlexibleMemory", k_releaseFlexible),
            F("sceLibcMspaceCreate", m_create), F("sceLibcMspaceMalloc", m_malloc), F("sceLibcMspaceCalloc", m_calloc), F("sceLibcMspaceRealloc", m_realloc),
            F("sceLibcMspaceMemalign", m_memalign), F("sceLibcMspaceFree", m_free), F("sceLibcMspaceMallocStatsFast", m_stats), F("sceLibcMspaceDestroy", m_destroy),
            F("sceKernelGetProcessTime", k_time), F("sceKernelUsleep", k_usleep), F("sceKernelGetSystemSwVersion", k_version), F("sceKernelIsAuthenticNeo", k_neo), F("sceKernelIsNeoMode", k_neo),
            F("sceKernelGetFsSandboxRandomWord", k_word), F("sceKernelGetModuleList", k_list), F("sceKernelGetModuleInfo", k_info), F("sceKernelLoadStartModule", k_load),
            F("sceKernelGetProcParam", k_procParam), F("sceKernelDlsym", k_dlsym), F("sceSysmoduleLoadModule", s_sysmodule), F("sceSysmoduleLoadModuleInternal", s_sysmoduleInternal),
            F("sceSystemServiceLoadExec", s_loadExec), F("sceSystemServiceHideSplashScreen", s_hide),
#ifdef SIM_PLAYER
            F("_open", h_open), F("_fcntl", h_fcntl), F("_fstat", h_fstat), F("_ioctl", h_ioctl), F("_nanosleep", h_nanosleep), F("readv", h_readv), F("writev", h_writev),
            F("pread", pread), F("pwrite", pwrite), F("ftruncate", ftruncate), F("rmdir", h_rmdir), F("getdents", h_getdents), F("_fstatfs", h_fstatfs),
            F("sceKernelUnlink", k_unlink), F("mprotect", h_mprotect), F("sceKernelMprotect", k_mprotect), F("pipe", pipe), F("_dup2", dup2), F("getpid", getpid), F("getuid", getuid), F("geteuid", geteuid),
            F("__sys_socketex", h_noNetwork), F("accept", h_noNetwork), F("bind", h_noNetwork), F("connect", h_noNetwork), F("listen", h_noNetwork), F("getpeername", h_noNetwork), F("getsockname", h_noNetwork),
            F("getsockopt", h_noNetwork), F("setsockopt", h_noNetwork), F("recvfrom", h_noNetwork), F("recvmsg", h_noNetwork), F("sendmsg", h_noNetwork), F("sendto", h_noNetwork), F("shutdown", h_noNetwork), F("socketpair", h_noNetwork),
            F("select", h_select), F("kill", h_refused), F("_execve", h_refused), F("_wait4", h_refused), F("rfork_thread", h_refused), F("setitimer", t_zero), F("sigaddset", t_zero),
            F("pthread_attr_init", t_threadAttrInit), F("pthread_attr_destroy", t_threadAttrDestroy), F("pthread_attr_setstacksize", t_threadAttrStack), F("pthread_attr_setdetachstate", t_threadAttrDetach),
            F("pthread_condattr_init", t_zero), F("pthread_condattr_setclock", t_zero), F("pthread_condattr_destroy", t_zero), F("pthread_set_name_np", t_name), F("pthread_getcpuclockid", t_cpuClock),
            F("pthread_getschedparam", t_getSched), F("pthread_setschedparam", t_zero), F("pthread_setcanceltype", t_zero), F("pthread_cancel", t_cancel), F("sched_get_priority_max", t_prioMax), F("sched_get_priority_min", t_prioMin),
            F("sem_init", h_semInit), F("sem_destroy", sem_destroy), F("sem_getvalue", sem_getvalue), F("sem_post", sem_post), F("sem_timedwait", sem_timedwait), F("sem_trywait", sem_trywait), F("sem_wait", sem_wait),
            F("sceAudioOutInit", p_init), F("sceAudioOutOpen", a_open), F("sceAudioOutClose", a_close), F("sceAudioOutOutput", a_output),
            F("scePadInit", p_init), F("scePadOpen", p_openOnce), F("scePadClose", p_ok), F("scePadReadState", p_script), F("scePadSetLightBar", p_ok), F("scePadSetVibration", p_ok),
            F("sceUserServiceInitialize", u_init), F("sceUserServiceGetInitialUser", u_user), F("sceUserServiceGetLoginUserIdList", u_list),
            F("sceSystemServiceGetStatus", s_status), F("sceSystemServiceParamGetInt", s_param), F("sceKernelSendNotificationRequest", k_notify), F("sceKernelDebugOutText", k_debug),
            F("sceNetGetDnsInfo", n_dns), F("sceKernelStopUnloadModule", t_zero),
#endif
    };

    int32_t k_dlsym(int32_t h, const char *name, void **out) {
        for (auto &m: loaded) {
            if (m.first == h) {
                auto it = modules.find(m.second);
                if (it == modules.end() || !it->second.count(name)) { TRACE("dlsym %s: %s absent", m.second.c_str(), name); return (int32_t) 0x80020003; }
                *out = it->second.at(name);
                return 0;
            }
        }
        return (int32_t) 0x80020003;
    }

    void unknown(const char *name) { say("STOP: %s is not modelled", name); died("a call the simulation does not know", (uint64_t) __builtin_return_address(1), (uint64_t) __builtin_frame_address(0)); }

    Any trap(const char *name) {
        static uint8_t *page = (uint8_t *) mmap(nullptr, 1 << 16, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        uint8_t *p = page;
        const void *f = (const void *) unknown;
        const uint8_t code[] = {0x48, 0xbf, 0, 0, 0, 0, 0, 0, 0, 0, 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
        memcpy(p, code, sizeof(code));
        const char *n = strdup(name);
        memcpy(p + 2, &n, 8), memcpy(p + 12, &f, 8);
        page += 32;
        return p;
    }
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "simconsole <elf> --root <folder> ...\n"); return 64; }
    double seconds = 120;
    for (int i = 2; i < argc; i++) {
        const std::string a = argv[i];
        auto next = [&] { return std::string(i + 1 < argc ? argv[++i] : ""); };
        if (a == "--root") rootDir = next();
        else if (a == "--app0") app0 = next();
        else if (a == "--category") gd = next() == "gd";
        else if (a == "--pad") { const auto v = next(); padButton = v == "cross" ? 0x4000 : v == "circle" ? 0x2000 : 0; }
        else if (a == "--no-hdr") hdr = false;
        else if (a == "--refuse-direct") refuseDirect = (size_t) atoi(next().c_str()) << 20;
        else if (a == "--refuse-flexible") refuseFlexible = (size_t) atoi(next().c_str()) << 20;
        else if (a == "--no-usb") usb = false;
        else if (a == "--shots") shots = true;
        else if (a == "--hdr-screen") hdrScreen = true;
#ifdef SIM_PLAYER
        else if (a == "--keys") {
            const std::map<std::string, uint32_t> names = {{"cross", 0x4000}, {"circle", 0x2000}, {"square", 0x8000}, {"triangle", 0x1000}, {"l1", 0x400}, {"r1", 0x800},
                    {"up", 0x10}, {"right", 0x20}, {"down", 0x40}, {"left", 0x80}, {"options", 8}, {"l3", 2}, {"r3", 4}};
            const std::string v = next() + ",";
            for (size_t at = 0, end; (end = v.find(',', at)) != std::string::npos; at = end + 1) {
                const std::string one = v.substr(at, end - at);
                const size_t colon = one.find(':');
                if (colon == std::string::npos) continue;
                if (!names.count(one.substr(colon + 1))) { fprintf(stderr, "unknown button in %s\n", one.c_str()); return 64; }
                script.push_back({atof(one.c_str()), names.at(one.substr(colon + 1))});
            }
        }
        else if (a == "--shot-at") {
            const std::string v = next() + ",";
            for (size_t at = 0, end; (end = v.find(',', at)) != std::string::npos; at = end + 1) if (end > at) shotTimes.push_back(atof(v.c_str() + at));
        }
#endif
        else if (a == "--gpu") {
            gpu.on = true;
            if (sscanf(next().c_str(), "%lf,%lf,%u,%lf", &gpu.usual, &gpu.spike, &gpu.every, &gpu.others) < 1) return 64;
            std::thread(gpuLoop).detach();
        }
        else if (a == "--trace") traceCalls = true;
        else if (a == "--system-flexible") systemFlexibleOk = next() == "ok";
        else if (a == "--seconds") seconds = atof(next().c_str());
        else { fprintf(stderr, "unknown option %s\n", a.c_str()); return 64; }
    }
    if (rootDir.empty()) { fprintf(stderr, "--root is needed\n"); return 64; }
    mkdir(rootDir.c_str(), 0777), mkdir((rootDir + "/data").c_str(), 0777);
    if (usb) mkdir((rootDir + "/usb0").c_str(), 0777);
    directTotal = (gd ? 4608 : 768) * MIB;
    flexibleFree = 442 * MIB;
    directFile = memfd_create("direct", 0);
    if (directFile < 0 || ftruncate(directFile, (off_t) directTotal) != 0) return 65;

    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 66; }
    fseek(f, 0, SEEK_END);
    std::vector<uint8_t> file((size_t) ftell(f));
    rewind(f);
    if (fread(file.data(), 1, file.size(), f) != file.size()) return 66;
    fclose(f);
    const auto *eh = (const Elf64_Ehdr *) file.data();
    const auto *ph = (const Elf64_Phdr *) (file.data() + eh->e_phoff);
    const Elf64_Dyn *dynamic = nullptr;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type == PT_LOAD) span = std::max(span, (size_t) ((ph[i].p_vaddr + ph[i].p_memsz + 0x3fff) & ~0x3fffull));
        if (ph[i].p_type == PT_TLS) tlsBytes = ph[i].p_memsz, tlsFile = ph[i].p_filesz, tlsAlign = std::max<size_t>(8, ph[i].p_align), tlsImage = (const uint8_t *) ph[i].p_vaddr;
    }
    base = (uint8_t *) mmap((void *) 0x400000, span, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type == PT_LOAD) memcpy(base + ph[i].p_vaddr, file.data() + ph[i].p_offset, ph[i].p_filesz);
        if (ph[i].p_type == PT_DYNAMIC) dynamic = (const Elf64_Dyn *) (base + ph[i].p_vaddr);
    }
    tlsImage = base + (size_t) tlsImage;
    const Elf64_Sym *dynsym = nullptr;
    const char *dynstr = nullptr;
    const Elf64_Rela *rela = nullptr, *plt = nullptr;
    size_t relaBytes = 0, pltBytes = 0;
    for (const Elf64_Dyn *d = dynamic; d->d_tag != DT_NULL; d++) {
        switch (d->d_tag) {
            case DT_SYMTAB: dynsym = (const Elf64_Sym *) (base + d->d_un.d_ptr); break;
            case DT_STRTAB: dynstr = (const char *) (base + d->d_un.d_ptr); break;
            case DT_RELA: rela = (const Elf64_Rela *) (base + d->d_un.d_ptr); break;
            case DT_RELASZ: relaBytes = d->d_un.d_val; break;
            case DT_JMPREL: plt = (const Elf64_Rela *) (base + d->d_un.d_ptr); break;
            case DT_PLTRELSZ: pltBytes = d->d_un.d_val; break;
            default: break;
        }
    }
    const auto *sh = (const Elf64_Shdr *) (file.data() + eh->e_shoff);
    const char *sectionNames = (const char *) file.data() + sh[eh->e_shstrndx].sh_offset;
    for (int i = 0; i < eh->e_shnum; i++) {
        if (strcmp(sectionNames + sh[i].sh_name, ".data.sce_process_param") == 0) processParam = base + sh[i].sh_addr;
        if (sh[i].sh_type != SHT_SYMTAB) continue;
        const auto *s = (const Elf64_Sym *) (file.data() + sh[i].sh_offset);
        const char *names = (const char *) file.data() + sh[sh[i].sh_link].sh_offset;
        for (size_t k = 0; k < sh[i].sh_size / sizeof(*s); k++) {
            if (ELF64_ST_TYPE(s[k].st_info) == STT_FUNC && s[k].st_shndx != 0) symbols.push_back({s[k].st_value, s[k].st_size, names + s[k].st_name});
        }
    }
    std::sort(symbols.begin(), symbols.end(), [](const Symbol &a, const Symbol &b) { return a.at < b.at; });
    int missing = 0;
    auto resolve = [&](const char *name) -> uint64_t {
        auto it = imports.find(name);
        if (it != imports.end()) return (uint64_t) it->second;
        missing++;
        return (uint64_t) trap(name);
    };
    for (auto [r, bytes]: {std::pair<const Elf64_Rela *, size_t>{rela, relaBytes}, {plt, pltBytes}}) {
        for (size_t i = 0; r != nullptr && i < bytes / sizeof(*r); i++) {
            auto *at = (uint64_t *) (base + r[i].r_offset);
            const auto &s = dynsym[ELF64_R_SYM(r[i].r_info)];
            switch (ELF64_R_TYPE(r[i].r_info)) {
                case R_X86_64_RELATIVE: *at = (uint64_t) base + (uint64_t) r[i].r_addend; break;
                case R_X86_64_JUMP_SLOT: case R_X86_64_GLOB_DAT: case R_X86_64_64:
                    *at = (s.st_shndx ? (uint64_t) base + s.st_value : resolve(dynstr + s.st_name)) + (uint64_t) r[i].r_addend; break;
                case R_X86_64_DTPMOD64: *at = 1; break;
                case R_X86_64_DTPOFF64: *at = s.st_value + (uint64_t) r[i].r_addend; break;
                default: fprintf(stderr, "relocation type %u\n", (unsigned) ELF64_R_TYPE(r[i].r_info)); return 67;
            }
        }
    }
    stack_t alt{};
    alt.ss_sp = malloc(65536), alt.ss_size = 65536;
    sigaltstack(&alt, nullptr);
    struct sigaction sa{};
    sa.sa_sigaction = onSignal, sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int s: {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP}) sigaction(s, &sa, nullptr);
    say("%s: category %s, %zu MiB direct memory, %d functions not modelled", argv[1], gd ? "gd" : "gde", directTotal / MIB, missing);
    std::thread([seconds] { std::this_thread::sleep_for(std::chrono::duration<double>(seconds)); say("TIME OVER after %.0f s (stopped by the simulation)", seconds); fflush(stderr); _exit(73); }).detach();
#ifdef SIM_PLAYER
    if (!shotTimes.empty()) {
        shots = true;
        std::thread([] {
            for (double t: shotTimes) {
                const double left = t - now();
                if (left > 0) std::this_thread::sleep_for(std::chrono::duration<double>(left));
                char why[32]; snprintf(why, sizeof(why), "at %.1f s", t);
                shot(why);
            }
        }).detach();
    }
#endif
    static struct { int argc, pad; const char *argv[4]; } params = {1, 0, {"/app0/eboot.bin", nullptr, nullptr, nullptr}};
    ownTls();
    // the entry as the console calls it: rdi = the parameters, rsi = an exit handler; a fresh aligned stack frame
    ((void (*)(void *, void (*)(int))) (base + eh->e_entry))(&params, h_exit);
    say("the entry returned");
    return 68;
}

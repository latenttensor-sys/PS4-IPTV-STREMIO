// SPDX-License-Identifier: GPL-3.0-or-later
// NATIVE5-FIX2: the choice's programs (select.cl) of two versions on the PC's own graphics processor through OpenCL,
// on real pairs: each program's time (the device's profiling clock, the median of REPEATS runs of every picture), and
// every block compared with Selection::choose() (vector, trust and mode). The PC's GPU is not the PS4's: the times
// are for comparing the versions with each other, and with the console's own times of the first version.
//
//   nvsel <clip.yuv> <width> <height> <pairs> <step> <old select dir> <new select dir> [phases 256th, default 102,205]
//
// "old": select.cl and select_layout.h of NATIVE5-FIX1 (8 programs, 16 arguments); "new": this tree's (NATIVE5-FIX2).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#define private public   // the processor's choice after the comparison (as select_check.cpp)
#include "player/enhance/motion.h"
#undef private
#include "player/gpu/select_layout.h"
#include "cl_min.h"

using namespace enhance;

namespace {
    constexpr int REPEATS = 3;

    void check(cl_int e, const char *what) {
        if (e != CL_SUCCESS) {
            fprintf(stderr, "OpenCL: %s failed (%d)\n", what, e);
            exit(3);
        }
    }

    std::string slurp(const std::string &path) {
        std::ifstream f(path);
        std::stringstream s;
        s << f.rdbuf();
        return s.str();
    }

    struct Gpu {
        cl_device_id device = nullptr;
        cl_context context = nullptr;
        cl_command_queue queue = nullptr;
    } gpu;

    struct Program {
        std::string name;
        cl_kernel kernel = nullptr;
    };

    struct Version {
        std::string label;
        bool fix2 = false;
        std::vector<Program> programs;
        std::vector<std::vector<double>> ms;   // per program, per picture: the median
        long pictures = 0, wrong = 0;
    };

    void build(Version &v, const std::string &dir, const std::vector<std::string> &names) {
        // select.cl as the PC tests compile it (V7_HOST_CL: its own helpers for the GCN instructions), kernels as
        // OpenCL kernels of 64 items a group
        const std::string source = "#define V7_HOST_CL 1\n"
                                   "#define KERNEL __kernel __attribute__((reqd_work_group_size(64, 1, 1)))\n"
                                   "#define INLINE static inline\n"
                                   "#define GROUP_X() ((uint) get_group_id(0))\n"
                                   "#define ITEM() ((uint) get_local_id(0))\n" + slurp(dir + "/select.cl");
        const char *text = source.c_str();
        cl_int e;
        cl_program p = clCreateProgramWithSource(gpu.context, 1, &text, nullptr, &e);
        check(e, "clCreateProgramWithSource");
        const std::string options = "-cl-std=CL1.2 -I " + dir;
        if (clBuildProgram(p, 1, &gpu.device, options.c_str(), nullptr, nullptr) != CL_SUCCESS) {
            std::vector<char> log(1 << 20);
            clGetProgramBuildInfo(p, gpu.device, CL_PROGRAM_BUILD_LOG, log.size(), log.data(), nullptr);
            fprintf(stderr, "%s: build failed:\n%s\n", v.label.c_str(), log.data());
            exit(3);
        }
        for (const std::string &n: names) {
            Program q;
            q.name = n;
            q.kernel = clCreateKernel(p, n.c_str(), &e);
            check(e, n.c_str());
            v.programs.push_back(q);
        }
        v.ms.resize(v.programs.size());
    }

    cl_mem buffer(size_t bytes) {
        cl_int e;
        cl_mem m = clCreateBuffer(gpu.context, CL_MEM_READ_WRITE, std::max<size_t>(bytes, 64), nullptr, &e);
        check(e, "clCreateBuffer");
        return m;
    }

    void put(cl_mem m, const void *data, size_t bytes) {
        check(clEnqueueWriteBuffer(gpu.queue, m, CL_TRUE, 0, bytes, data, 0, nullptr, nullptr), "write");
    }

    bool readFrame(FILE *f, const Image &im) {
        for (int i = 0; i < 3; i++)
            for (int y = 0; y < im.p[i].height; y++)
                if (fread(im.p[i].row(y), 1, (size_t) im.p[i].width, f) != (size_t) im.p[i].width) return false;
        return true;
    }

    Version *versions[2];

    // one picture's choice with each version (the blocks of each kept for the comparison)
    struct Maker : PictureMaker {
        std::vector<uint32_t> blocks[2];
        int calls = 0;

        bool selects() const override { return true; }

        Made paint(const PaintJob &job, const Stop *, int &token) override {
            calls++;
            if (!job.select) return Made::No;
            for (int i = 0; i < 2; i++) run(*versions[i], job, blocks[i]);
            token = 1;
            return Made::Check;
        }

        void checked(const PaintJob &, int, bool) override {}

        static void run(Version &v, const PaintJob &job, std::vector<uint32_t> &out) {
            const Selection::GpuPair &p = job.select->pair;
            const uint32_t N = (uint32_t) (p.cols * p.rows), NA = (uint32_t) (p.actW * p.actH), rows = (uint32_t) p.rows,
                           tiles = (uint32_t) SL_TILES(p.cols), cols = (uint32_t) p.cols;
            const Plane &a = job.from.p[0], &b = job.to.p[0];
            const uint32_t width = (uint32_t) a.width, height = (uint32_t) a.height, pitch = (width + 63) & ~63u;
            std::vector<uint32_t> pair(SL_PAIR_WORDS(N, NA));
            memcpy(&pair[SL_PAIR_F(N, NA)], p.F, N * 4);
            memcpy(&pair[SL_PAIR_G(N, NA)], p.G, N * 4);
            memcpy(&pair[SL_PAIR_F0(N, NA)], p.F0, N * 4);
            memcpy(&pair[SL_PAIR_G0(N, NA)], p.G0, N * 4);
            memcpy(&pair[SL_PAIR_ACT_A(N, NA)], p.actA, NA * 4);
            memcpy(&pair[SL_PAIR_ACT_B(N, NA)], p.actB, NA * 4);
            auto *bytes = reinterpret_cast<uint8_t *>(&pair[SL_PAIR_BYTES(N, NA)]);
            memcpy(bytes + SL_PAIR_FO(N), p.FO, N);
            memcpy(bytes + SL_PAIR_GO(N), p.GO, N);
            memcpy(bytes + SL_PAIR_TOP_A(N), p.topA, N);
            memcpy(bytes + SL_PAIR_TOP_B(N), p.topB, N);
            memcpy(bytes + SL_PAIR_GRAPHIC(N), p.graphic, N);
            std::vector<uint8_t> from((size_t) pitch * height), to(from.size());
            for (uint32_t y = 0; y < height; y++) {
                memcpy(&from[(size_t) y * pitch], a.row((int) y), width);
                memcpy(&to[(size_t) y * pitch], b.row((int) y), width);
            }
            const uint32_t cells = SL_CELLS(cols, rows);
            cl_mem mFrom = buffer(from.size()), mTo = buffer(to.size()), mPair = buffer(pair.size() * 4),
                   mWork = buffer((size_t) SL_WORK_WORDS(N, rows, tiles) * 4), mBlocks = buffer((size_t) N * 8),
                   mPlaneA = buffer(SL_PL_ALL(width, height) + 16), mPlaneB = buffer(SL_PL_ALL(width, height) + 16),
                   mLand = buffer((size_t) SL_LAND_WORDS(cells) * 4);
            put(mFrom, from.data(), from.size());
            put(mTo, to.data(), to.size());
            put(mPair, pair.data(), pair.size() * 4);
            const uint32_t r01 = (uint32_t) p.reach[0] | (uint32_t) p.reach[1] << 16,
                           r23 = (uint32_t) p.reach[2] | (uint32_t) p.reach[3] << 16;
            const int phase = job.select->phase;
            const uint32_t mask = SL_PL_FROM | SL_PL_TO;
            std::vector<std::vector<double>> times(v.programs.size());
            for (int rep = 0; rep < REPEATS; rep++) {
                std::vector<cl_event> events;
                for (const Program &q: v.programs) {
                    cl_kernel k = q.kernel;
                    int i = 0;
                    clSetKernelArg(k, i++, sizeof(cl_mem), &mFrom);
                    clSetKernelArg(k, i++, sizeof(cl_mem), &mTo);
                    clSetKernelArg(k, i++, sizeof(cl_mem), &mPair);
                    clSetKernelArg(k, i++, sizeof(cl_mem), &mWork);
                    clSetKernelArg(k, i++, sizeof(cl_mem), &mBlocks);
                    for (uint32_t u: {pitch, width, height, cols, rows, (uint32_t) p.actW, (uint32_t) p.actH}) {
                        clSetKernelArg(k, i++, 4, &u);
                    }
                    clSetKernelArg(k, i++, 4, &phase);
                    for (uint32_t u: {tiles, r01, r23}) clSetKernelArg(k, i++, 4, &u);
                    if (v.fix2) {
                        clSetKernelArg(k, i++, sizeof(cl_mem), &mPlaneA);
                        clSetKernelArg(k, i++, sizeof(cl_mem), &mPlaneB);
                        clSetKernelArg(k, i++, sizeof(cl_mem), &mLand);
                        clSetKernelArg(k, i++, 4, &mask);
                    }
                    uint32_t items = N;
                    if (q.name == "selBounds") items = SL_BOUNDS_ITEMS(rows, tiles);
                    else if (q.name == "selRows") items = rows;
                    else if (q.name == "selPlanes") items = 2u * (SL_PL_STRIDE(width) / 4u) * SL_PL_ROWS(height);
                    else if (q.name == "selLandClear") items = 4u * cells;
                    else if (q.name.rfind("selLand", 0) == 0) items = 4u * N;
                    const size_t global = (items + 63) / 64 * 64, local = 64;
                    cl_event ev;
                    check(clEnqueueNDRangeKernel(gpu.queue, k, 1, nullptr, &global, &local, 0, nullptr, &ev), q.name.c_str());
                    events.push_back(ev);
                }
                check(clFinish(gpu.queue), "finish");
                for (size_t j = 0; j < events.size(); j++) {
                    cl_ulong t0 = 0, t1 = 0;
                    clGetEventProfilingInfo(events[j], CL_PROFILING_COMMAND_START, sizeof t0, &t0, nullptr);
                    clGetEventProfilingInfo(events[j], CL_PROFILING_COMMAND_END, sizeof t1, &t1, nullptr);
                    times[j].push_back((double) (t1 - t0) / 1e6);
                    clReleaseEvent(events[j]);
                }
            }
            for (size_t j = 0; j < times.size(); j++) {
                std::sort(times[j].begin(), times[j].end());
                v.ms[j].push_back(times[j][times[j].size() / 2]);
            }
            out.assign((size_t) N * 2, 0);
            check(clEnqueueReadBuffer(gpu.queue, mBlocks, CL_TRUE, 0, (size_t) N * 8, out.data(), 0, nullptr, nullptr),
                  "read blocks");
            for (cl_mem m: {mFrom, mTo, mPair, mWork, mBlocks, mPlaneA, mPlaneB, mLand}) clReleaseMemObject(m);
        }
    };
}

int main(int argc, char **argv) {
    if (argc < 8) {
        fprintf(stderr, "nvsel <clip.yuv> <width> <height> <pairs> <step> <old dir> <new dir> [phases]\n");
        return 2;
    }
    const int w = atoi(argv[2]), h = atoi(argv[3]), pairs = atoi(argv[4]), step = atoi(argv[5]);
    std::vector<int> phases = {102, 205};
    if (argc > 8) {
        phases.clear();
        for (char *t = strtok(argv[8], ","); t; t = strtok(nullptr, ",")) phases.push_back(atoi(t));
    }
    cl_platform_id platform;
    cl_uint n = 0;
    check(clGetPlatformIDs(1, &platform, &n), "platforms");
    check(clGetDeviceIDs(platform, CL_DEVICE_TYPE_GPU, 1, &gpu.device, &n), "devices");
    cl_int e;
    gpu.context = clCreateContext(nullptr, 1, &gpu.device, nullptr, nullptr, &e);
    check(e, "context");
    gpu.queue = clCreateCommandQueue(gpu.context, gpu.device, CL_QUEUE_PROFILING_ENABLE, &e);
    check(e, "queue");
    Version oldV, newV;
    oldV.label = "FIX1";
    newV.label = "FIX2";
    newV.fix2 = true;
    build(oldV, argv[6], {"selBounds", "selGather", "selRing", "selCosts", "selSweep", "selBad", "selTrust", "selRows"});
    build(newV, argv[7], {"selPlanes", "selLandClear", "selBounds", "selLand0", "selLand1", "selLand2", "selLand3",
                          "selLandFull", "selGather", "selRing", "selCosts", "selSweep", "selBad", "selTrust", "selRows"});
    versions[0] = &oldV;
    versions[1] = &newV;

    Effort effort = effortOf(Quality::High);
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    Buffer A, B, O;
    Pyramid pa, pb;
    if (!A.resize(w, h) || !B.resize(w, h) || !O.resize(w, h) || !pa.resize(w, h) || !pb.resize(w, h)) return 2;
    PairMotion motion;
    if (!motion.resize(w, h) || !readFrame(f, B.image())) return 2;
    for (int k = 0; k < pairs; k++) {
        std::swap(A, B);
        bool ok = true;
        for (int s = 0; s < step && ok; s++) ok = readFrame(f, B.image());
        if (!ok) break;
        pa.build(A.image().p[0]);
        pb.build(B.image().p[0]);
        if (!motion.analyse(A.image(), pa, B.image(), pb, effort)) continue;   // a cut
        for (int p256: phases) {
            Maker maker;
            motion.render(A.image(), B.image(), p256 / 256.0, O.image(), nullptr, &maker);
            if (maker.calls == 0 || maker.blocks[0].empty()) continue;
            const Selection &sel = motion.selection;
            const size_t N = (size_t) (sel.columns() * sel.rows());
            for (int i = 0; i < 2; i++) {
                Version &v = *versions[i];
                v.pictures++;
                for (size_t q = 0; q < N; q++) {
                    const Vector vv = sel.vectors()[q];
                    const uint32_t word = (uint32_t) (uint16_t) vv.x | (uint32_t) (uint16_t) vv.y << 16;
                    const uint32_t info = (uint32_t) sel.trust()[q] | (uint32_t) sel.modes()[q] << 8;
                    if (maker.blocks[i][2 * q] != word || maker.blocks[i][2 * q + 1] != info) v.wrong++;
                }
            }
        }
    }
    const char *clip = strrchr(argv[1], '/') ? strrchr(argv[1], '/') + 1 : argv[1];
    for (Version *v: versions) {
        double total = 0;
        std::string line;
        for (size_t j = 0; j < v->programs.size(); j++) {
            std::vector<double> &m = v->ms[j];
            double sum = 0;
            for (double x: m) sum += x;
            const double mean = m.empty() ? 0 : sum / (double) m.size();
            total += mean;
            char b[64];
            snprintf(b, sizeof b, " %s %.3f", v->programs[j].name.c_str() + 3, mean);
            line += b;
        }
        printf("%-16s %s total %.3f ms (%ld pictures, %ld blocks different):%s\n", clip, v->label.c_str(), total,
               v->pictures, v->wrong, line.c_str());
    }
    return oldV.wrong + newV.wrong != 0;
}

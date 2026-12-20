// NATIVE5-FIX1 (not product code): a console capture of the motion-real file (capture-motion-*: made pictures with the
// two sources each was drawn from) measured against reality. Every captured source must be byte for byte the PC's
// decoding of the 30 fps file (H.264 decoding is exact: this also proves which pictures they are); every made picture
// at phase 0.5 is compared with the lossless master's picture between its sources, and so are the PC's NATIVE4-engine
// picture and the plain blend of the same sources (the made picture's own bytes against the CPU engine:
// tests/v7-ng18fix5/tools/capture_twin.cpp, run by check_motion_capture.sh).
//
//   motion_truth <capture.y4m> <capture.txt> <decoded.yuv> <k0> <truth.yuv>
//       decoded.yuv: the 30 fps file's pictures k0, k0+1 ... (I420); truth.yuv: master pictures 2k+1 for the same k
//   motion_truth --make <decoded.yuv> <k0> <first k> <pairs> <out base> [wrong pair]   (a made-up capture, PC engine)
//
// Prints one line per made picture and the means: Y-PSNR, broken 8x8 blocks %, worst 64x64 area, ghost % (as
// tests/v7-native5/motion/eval.cpp measures them). Exit 1: a source that is not the decoded picture, or nothing measured.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "core/hash.h"
#include "player/enhance/motion.h"
using namespace enhance;

namespace {
    constexpr int W = 1920, H = 1080;
    constexpr size_t ONE = (size_t) W * H * 3 / 2;

    struct Entry {
        std::string kind, sha;
        unsigned long long pair = 0;
        double time = 0, phase = 0;
        int quality = 0;
        std::string bytes;
    };

    void load(const std::string &bytes, const Image &img) {
        size_t at = 0;
        for (const Plane &p: img.p)
            for (int y = 0; y < p.height; y++, at += (size_t) p.width) memcpy(p.row(y), bytes.data() + at, (size_t) p.width);
    }
    std::string i420(const Image &img) {
        std::string s;
        for (const Plane &p: img.p)
            for (int y = 0; y < p.height; y++) s.append(reinterpret_cast<const char *>(p.row(y)), (size_t) p.width);
        return s;
    }
    std::vector<std::string> readAll(const char *path) {
        std::vector<std::string> out;
        FILE *f = fopen(path, "rb");
        if (f == nullptr) return out;
        std::string one(ONE, '\0');
        while (fread(&one[0], 1, ONE, f) == ONE) out.push_back(one);
        fclose(f);
        return out;
    }

    // luma only, as eval.cpp
    struct Measure { double psnr = 0, broken = 0, area = 0, ghost = 0; };
    Measure measure(const uint8_t *o, const uint8_t *t, const uint8_t *a, const uint8_t *b) {
        Measure m;
        uint64_t s = 0;
        long ghost = 0;
        for (size_t i = 0; i < (size_t) W * H; i++) {
            const int d = o[i] - t[i];
            s += (unsigned) (d * d);
            const int bv = (a[i] + b[i] + 1) / 2;
            ghost += std::abs(bv - t[i]) >= 20 && std::abs(o[i] - bv) < std::abs(o[i] - t[i]);
        }
        m.psnr = s == 0 ? 99 : 10 * std::log10(65025.0 * W * H / (double) s);
        m.ghost = 100.0 * (double) ghost / ((double) W * H);
        const int bc = W / 8, br = H / 8;
        std::vector<int> sad((size_t) (bc * br));
        long bad = 0;
        for (int by = 0; by < br; by++) for (int bx = 0; bx < bc; bx++) {
            int d = 0;
            for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
                const size_t i = (size_t) (by * 8 + y) * W + (size_t) (bx * 8 + x);
                d += std::abs(o[i] - t[i]);
            }
            sad[(size_t) (by * bc + bx)] = d;
            bad += d >= 24 * 64;
        }
        m.broken = 100.0 * (double) bad / (bc * br);
        for (int by = 0; by + 8 <= br; by += 2) for (int bx = 0; bx + 8 <= bc; bx += 2) {
            long d = 0;
            for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) d += sad[(size_t) ((by + y) * bc + bx + x)];
            m.area = std::max(m.area, (double) d / 4096);
        }
        return m;
    }

    struct Engine {
        PairMotion m;
        Pyramid pa, pb;
        Buffer a, b, made;
        Engine() { m.resize(W, H); pa.resize(W, H); pb.resize(W, H); a.resize(W, H); b.resize(W, H); made.resize(W, H); }
        // the engine's picture of the pair at phase (its nearer source when it refuses or sees a cut)
        std::string draw(const std::string &sa, const std::string &sb, double phase, bool selection) {
            load(sa, a.image());
            load(sb, b.image());
            pa.build(a.image().p[0]);
            pb.build(b.image().p[0]);
            Effort eff = effortOf(Quality::High);
            if (!selection) eff.select = false;
            const bool scene = m.analyse(a.image(), pa, b.image(), pb, eff);
            if (!scene || !m.render(a.image(), b.image(), phase, made.image())) made.copyFrom(phase <= 0.5 ? a.image() : b.image());
            return i420(made.image());
        }
    };

    int make(int argc, char **argv) {
        if (argc < 7) return 2;
        const std::vector<std::string> dec = readAll(argv[2]);
        const int k0 = atoi(argv[3]), first = atoi(argv[4]), pairs = atoi(argv[5]), wrong = argc > 7 ? atoi(argv[7]) : -1;
        const std::string base = argv[6];
        if (first < k0 || first - k0 + pairs >= (int) dec.size()) { fprintf(stderr, "not enough decoded pictures\n"); return 1; }
        std::string y4m = "YUV4MPEG2 W1920 H1080 F60:1 Ip A1:1 C420jpeg\n", txt = "# frame  media_time_s  kind  pair  phase  quality  gpu  captured_at_s  sha256(I420)  restoration\n";
        Engine e;
        int frame = 0;
        auto add = [&](const std::string &bytes, double time, const char *kind, int pair, double phase) {
            char line[256];
            snprintf(line, sizeof(line), "%d  %.6f  %s  %d  %.6f  %d  1  0.0000  ", frame++, time, kind, pair, phase, (int) Quality::High);
            txt += line + hash::sha256Hex(bytes) + "  off\n";
            y4m += "FRAME\n" + bytes;
        };
        for (int i = 0; i < pairs; i++) {
            const int k = first + i;
            const std::string &sa = dec[(size_t) (k - k0)], &sb = dec[(size_t) (k + 1 - k0)];
            if (i == 0) add(sa, k / 30.0, "pair-source", 100 + i, 0);
            add(sb, (k + 1) / 30.0, "pair-source", 100 + i, 1);
            std::string made = e.draw(sa, sb, 0.5, true);
            if (i == wrong) made[(size_t) W * (H / 2) + W / 2] ^= 0x10;   // one pixel in the middle
            add(made, (k + 0.5) / 30.0, "made", 100 + i, 0.5);
        }
        std::ofstream(base + ".y4m", std::ios::binary) << y4m;
        std::ofstream(base + ".txt", std::ios::binary) << txt;
        return 0;
    }
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--make") == 0) return make(argc, argv);
    if (argc < 6) { fprintf(stderr, "usage: see the header\n"); return 2; }
    std::ifstream y4m(argv[1], std::ios::binary), txt(argv[2]);
    if (!y4m || !txt) { fprintf(stderr, "cannot read the capture\n"); return 1; }
    std::string head;
    std::getline(y4m, head);
    if (head.find(" W1920 ") == std::string::npos || head.find(" H1080 ") == std::string::npos) {
        fprintf(stderr, "not a 1920x1080 capture: %s\n", head.c_str());
        return 1;
    }
    const std::vector<std::string> dec = readAll(argv[3]), truth = readAll(argv[5]);
    const int k0 = atoi(argv[4]);
    if (dec.empty() || truth.empty()) { fprintf(stderr, "no decoded or real pictures\n"); return 1; }
    std::vector<Entry> all;
    for (std::string line; std::getline(txt, line);) {
        if (line.empty() || line[0] == '#') continue;
        Entry e;
        std::string frame, gpu, at;
        std::istringstream p(line);
        p >> frame >> e.time >> e.kind >> e.pair >> e.phase >> e.quality >> gpu >> at >> e.sha;
        std::string tag;
        std::getline(y4m, tag);
        e.bytes.resize(ONE);
        if (tag != "FRAME" || !y4m.read(&e.bytes[0], (std::streamsize) ONE)) { fprintf(stderr, "the Y4M ends early\n"); return 1; }
        all.push_back(std::move(e));
    }
    // every source: which decoded picture it is (exactly)
    std::map<std::pair<unsigned long long, int>, int> sourceK;
    std::map<std::pair<unsigned long long, int>, const Entry *> sources;
    int sources_ = 0, unmatched = 0;
    // NATIVE5-FIX2: shown source pictures and substitutes (a source in a made picture's place) are decoded pictures
    // too: counted and checked (NATIVE5-FIX1 said "0 sources" for a capture of only those)
    int shown = 0, shownUnmatched = 0, substitutes = 0;
    for (const Entry &e: all) {
        if (e.kind != "source" && e.kind != "substitute") continue;
        shown++;
        substitutes += e.kind == "substitute";
        bool found = false;
        for (size_t j = 0; j < dec.size() && !found; j++) found = dec[j] == e.bytes;
        if (!found) {
            printf("%s at %.6f s: NOT a decoded picture of the 30 fps file\n", e.kind.c_str(), e.time);
            shownUnmatched++;
        }
    }
    for (const Entry &e: all) {
        if (e.kind != "pair-source") continue;
        sources_++;
        const int which = (int) std::lround(e.phase);
        int found = -1;
        for (size_t j = 0; j < dec.size() && found < 0; j++) if (dec[j] == e.bytes) found = k0 + (int) j;
        if (found < 0) {
            printf("source of pair %llu (%d) at %.6f s: NOT the decoded picture of the 30 fps file\n", e.pair, which, e.time);
            unmatched++;
            continue;
        }
        sourceK[{e.pair, which}] = found;
        sources[{e.pair, which}] = &e;
    }
    auto source = [&](unsigned long long pair, int which, int &k) -> const Entry * {
        auto f = sources.find({pair, which});
        if (f == sources.end()) f = which == 0 ? sources.find({pair - 1, 1}) : sources.find({pair + 1, 0});
        if (f == sources.end()) return nullptr;
        k = which == 0 ? (sourceK.count({pair, 0}) ? sourceK[{pair, 0}] : sourceK[{pair - 1, 1}])
                       : (sourceK.count({pair, 1}) ? sourceK[{pair, 1}] : sourceK[{pair + 1, 0}]);
        return f->second;
    };
    Engine pc;
    Measure sum[3];
    int n = 0, light = 0, skipped = 0;
    printf("%-6s %-6s %-5s | %-28s | %-28s | %-7s\n", "frame", "k", "phase", "console psnr broken area ghost",
           "NATIVE4 psnr broken area ghost", "blend");
    for (size_t i = 0; i < all.size(); i++) {
        const Entry &e = all[i];
        if (e.kind != "made") continue;
        int ka = -1, kb = -1;
        const Entry *sa = source(e.pair, 0, ka), *sb = source(e.pair, 1, kb);
        if (sa == nullptr || sb == nullptr || kb != ka + 1 || std::fabs(e.phase - 0.5) > 1e-3) {
            printf("frame %zu: pair %llu phase %.6f: not measured (%s)\n", i, e.pair, e.phase,
                   sa == nullptr || sb == nullptr ? "its sources are not in the capture"
                   : kb != ka + 1 ? "its sources are not neighbours" : "not halfway: no real picture");
            skipped++;
            continue;
        }
        const int j = ka - k0;
        if (j < 0 || j >= (int) truth.size()) { printf("frame %zu: no real picture for k %d\n", i, ka); skipped++; continue; }
        light += e.quality >= 100;
        const uint8_t *t = (const uint8_t *) truth[(size_t) j].data(), *a = (const uint8_t *) sa->bytes.data(),
                      *b = (const uint8_t *) sb->bytes.data();
        const std::string n4 = pc.draw(sa->bytes, sb->bytes, 0.5, false);
        std::string blend(ONE, '\0');
        for (size_t p = 0; p < ONE; p++) blend[p] = (char) ((a[p] + b[p] + 1) / 2);
        const Measure m[3] = {measure((const uint8_t *) e.bytes.data(), t, a, b), measure((const uint8_t *) n4.data(), t, a, b),
                              measure((const uint8_t *) blend.data(), t, a, b)};
        for (int x = 0; x < 3; x++) {
            sum[x].psnr += m[x].psnr; sum[x].broken += m[x].broken; sum[x].area += m[x].area; sum[x].ghost += m[x].ghost;
        }
        n++;
        printf("%-6zu %-6d %-5.2f | %6.2f %6.2f %6.1f %5.2f%s | %6.2f %6.2f %6.1f %5.2f      | %6.2f\n", i, ka, e.phase,
               m[0].psnr, m[0].broken, m[0].area, m[0].ghost, e.quality >= 100 ? " (N4)" : "     ", m[1].psnr, m[1].broken,
               m[1].area, m[1].ghost, m[2].psnr);
    }
    if (n > 0) {
        printf("%-18s | %6.2f %6.2f %6.1f %5.2f      | %6.2f %6.2f %6.1f %5.2f      | %6.2f\n", "MEAN", sum[0].psnr / n,
               sum[0].broken / n, sum[0].area / n, sum[0].ghost / n, sum[1].psnr / n, sum[1].broken / n, sum[1].area / n,
               sum[1].ghost / n, sum[2].psnr / n);
    }
    const bool pass = unmatched == 0 && shownUnmatched == 0 && n > 0;
    printf("%s motion truth: %d pair sources (%d not the decoded picture), %d shown sources and substitutes (%d of them "
           "substitutes, %d not a decoded picture), %d made pictures measured (%d by NATIVE4's engine), %d not measured%s\n",
           pass ? "PASS" : "FAIL", sources_, unmatched, shown, substitutes, shownUnmatched, n, light, skipped,
           n == 0 ? " (no made picture: no picture-quality evidence)" : "");
    return pass ? 0 : 1;
}

// 1.0.1: see gpu_gate.h

#include "gpu_gate.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <vector>

namespace gpugate {

    namespace {
        constexpr const char *HEADER = "V7 graphics processor check 1";

        std::mutex permissionMutex;
        bool permissionSet = false, permissionOpen = false;
        std::string permissionWhy;

        bool knownFirmware(const std::string &f) {
            // "12.50": digits, one dot, two digits (sysinfo::formatFirmware)
            if (f.size() < 4 || f.size() > 5) {
                return false;
            }
            const size_t dot = f.find('.');
            if (dot == std::string::npos || dot == 0 || f.size() - dot != 3) {
                return false;
            }
            for (size_t i = 0; i < f.size(); i++) {
                if (i != dot && (f[i] < '0' || f[i] > '9')) {
                    return false;
                }
            }
            return true;
        }

        // one line of printable ASCII (the record is read back line by line)
        std::string oneLine(const std::string &s, size_t max) {
            std::string out;
            for (char ch: s) {
                if (out.size() >= max) {
                    break;
                }
                const unsigned char u = (unsigned char) ch;
                out += u >= 0x20 && u < 0x7f ? ch : ' ';
            }
            return out;
        }

        const char *resultName(Result r) {
            switch (r) {
                case Result::Passed: return "passed";
                case Result::Ended: return "ended";
                default: return "failed";
            }
        }

        bool parseCount(const std::string &v, uint64_t &out) {
            if (v.empty() || v.size() > 12) {
                return false;
            }
            uint64_t n = 0;
            for (char ch: v) {
                if (ch < '0' || ch > '9') {
                    return false;
                }
                n = n * 10 + (uint64_t) (ch - '0');
            }
            out = n;
            return true;
        }

        bool find(const std::string &s, const char *what) { return s.find(what) != std::string::npos; }
    }

    const char *problemName(Problem p) {
        switch (p) {
            case Problem::None: return "none";
            case Problem::Start: return "start";
            case Problem::Memory: return "memory";
            case Problem::Wrong: return "wrong";
            case Problem::Hang: return "hang";
            case Problem::Refused: return "refused";
            case Problem::Incomplete: return "incomplete";
            case Problem::Ended: return "ended";
            case Problem::Other: return "other";
        }
        return "other";
    }

    std::string Record::text() const {
        char counts[160];
        snprintf(counts, sizeof(counts), "drawn=%llu\nsearched=%llu\nrestored=%llu\nms=%d\n", (unsigned long long) drawn,
                 (unsigned long long) searched, (unsigned long long) restored, ms < 0 ? 0 : ms);
        std::string extra;   // NATIVE6: only what differs from an older record's meaning
        if (motion == PartResult::Failed) extra += "motion=failed\n";
        if (restoration == PartResult::Failed) extra += "restoration=failed\n";
        if (result == Result::Ended && attempts > 1) extra += "attempts=" + std::to_string(attempts > 9 ? 9 : attempts) + "\n";
        return std::string(HEADER) + "\nbuild=" + oneLine(build, 120) + "\nfirmware=" + oneLine(firmware, 16)
               + "\npro=" + (pro ? "1" : "0") + "\nresult=" + resultName(result) + "\nproblem=" + problemName(problem)
               + "\ndetail=" + oneLine(detail, DETAIL_MAX) + "\n" + counts + extra;
    }

    Record Record::parse(const std::string &text) {
        Record r, empty;
        if (text.size() > FILE_MAX) {
            return empty;
        }
        std::vector<std::string> lines;
        size_t at = 0;
        while (at < text.size()) {
            size_t end = text.find('\n', at);
            if (end == std::string::npos) {
                end = text.size();
            }
            std::string line = text.substr(at, end - at);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            lines.push_back(line);
            at = end + 1;
        }
        if (lines.empty() || lines[0] != HEADER) {
            return empty;
        }
        bool haveBuild = false, haveFirmware = false, havePro = false, haveResult = false;
        for (size_t i = 1; i < lines.size(); i++) {
            const std::string &line = lines[i];
            if (line.empty()) {
                continue;
            }
            const size_t eq = line.find('=');
            if (eq == std::string::npos) {
                return empty;
            }
            const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
            if (key == "build") {
                r.build = value;
                haveBuild = !value.empty();
            } else if (key == "firmware") {
                if (!knownFirmware(value)) return empty;
                r.firmware = value;
                haveFirmware = true;
            } else if (key == "pro") {
                if (value != "0" && value != "1") return empty;
                r.pro = value == "1";
                havePro = true;
            } else if (key == "result") {
                if (value == "passed") r.result = Result::Passed;
                else if (value == "failed") r.result = Result::Failed;
                else if (value == "ended") r.result = Result::Ended;
                else return empty;
                haveResult = true;
            } else if (key == "problem") {
                bool known = false;
                for (Problem p: {Problem::None, Problem::Start, Problem::Memory, Problem::Wrong, Problem::Hang,
                                 Problem::Refused, Problem::Incomplete, Problem::Ended, Problem::Other}) {
                    if (value == problemName(p)) {
                        r.problem = p;
                        known = true;
                    }
                }
                if (!known) return empty;
            } else if (key == "detail") {
                if (value.size() > DETAIL_MAX) return empty;
                r.detail = value;
            } else if (key == "drawn" || key == "searched" || key == "restored" || key == "ms") {
                uint64_t n = 0;
                if (!parseCount(value, n)) return empty;
                if (key == "drawn") r.drawn = n;
                else if (key == "searched") r.searched = n;
                else if (key == "restored") r.restored = n;
                else r.ms = (int) (n > 3600000 ? 3600000 : n);
            } else if (key == "motion" || key == "restoration") {   // NATIVE6
                if (value != "ok" && value != "failed") return empty;
                (key == "motion" ? r.motion : r.restoration) = value == "failed" ? PartResult::Failed : PartResult::Ok;
            } else if (key == "attempts") {   // NATIVE6
                if (value.size() != 1 || value[0] < '1' || value[0] > '9') return empty;
                r.attempts = value[0] - '0';
            } else {
                return empty;   // nothing this version does not know
            }
        }
        if (!haveBuild || !haveFirmware || !havePro || !haveResult) {
            return empty;
        }
        // a pass with something wrong, or a failure with nothing said, is not a record this app writes
        if ((r.result == Result::Passed) != (r.problem == Problem::None)) {
            return empty;
        }
        // NATIVE6: a part's failure belongs to a passed drawing; more than one attempt to an ended check
        if ((r.result != Result::Passed && (r.motion == PartResult::Failed || r.restoration == PartResult::Failed))
            || (r.result != Result::Ended && r.attempts != 1)) {
            return empty;
        }
        return r;
    }

    bool tested(const Console &c) {
#if V7_GPU_UNTESTED_EVERYWHERE
        // 1.0.1 owner engineering package only (hotfix tree, CMake PS4IPTV_GPU_UNTESTED_EVERYWHERE): the developer's
        // 13.02 console goes through the automatic check a customer's console goes through
        (void) c;
        return false;
#else
        return !c.pro && c.firmware == TESTED_FIRMWARE;
#endif
    }

    Record endedRecord(const Console &c, const std::string &build, int attempts) {
        Record r;
        if (!knownFirmware(c.firmware) || build.empty()) {
            return r;
        }
        r.attempts = attempts < 1 ? 1 : attempts > 9 ? 9 : attempts;
        r.build = build;
        r.firmware = c.firmware;
        r.pro = c.pro;
        r.result = Result::Ended;
        r.problem = Problem::Ended;
        r.detail = "the app ended during the check";
        return r;
    }

    bool adoptMarker(const std::string &markerText, const Console &c, const std::string &build, Record &out) {
        const Record marker = Record::parse(markerText);
        if (!matches(marker, c, build) || marker.result != Result::Ended) {
            return false;
        }
        out = marker;
        return true;
    }

    int nextAttempt(const Record &r, const Console &c, const std::string &build) {
        return matches(r, c, build) && r.result == Result::Ended ? std::min(r.attempts + 1, 9) : 1;
    }

    bool matches(const Record &r, const Console &c, const std::string &build) {
        return r.valid() && !build.empty() && r.build == build && r.firmware == c.firmware && r.pro == c.pro
               && knownFirmware(c.firmware);
    }

    Decision decide(const Console &c, const Record &r, const std::string &build, bool checking) {
        Decision d;
        if (tested(c)) {
            d.open = d.motion = d.restoration = true;
            d.basis = Basis::Tested;
            return d;
        }
        if (!knownFirmware(c.firmware)) {
            d.why = Why::UnknownFirmware;   // no check: its record could not be told from another console's
            return d;
        }
        d.canCheck = true;
        if (checking) {
            d.open = d.motion = d.restoration = true;
            d.basis = Basis::Checking;
            d.canCheck = false;
            return d;
        }
        if (matches(r, c, build)) {
            if (r.result == Result::Passed) {
                d.open = true;
                d.motion = r.motion == PartResult::Ok;
                d.restoration = r.restoration == PartResult::Ok;
                d.basis = Basis::OwnCheck;
                d.canCheck = false;
                d.detail = r.detail;
                return d;
            }
            d.why = r.result == Result::Ended ? Why::CheckEnded : Why::CheckFailed;
            d.problem = r.result == Result::Ended ? Problem::Ended : r.problem;
            d.detail = r.detail;
            // NATIVE6: an ended check once more by itself (AUTO_ATTEMPTS); a failed one not in this build
            d.autoCheck = r.result == Result::Ended && r.attempts < AUTO_ATTEMPTS;
            return d;
        }
        d.why = c.pro ? Why::Pro : Why::Firmware;
        d.autoCheck = true;   // NATIVE6: no result yet: the app checks by itself
        return d;
    }

    std::string describe(const Console &c, const Decision &d) {
        const std::string console = (c.pro ? "PS4 Pro" : "base PS4") + std::string(", system software ")
                                    + (c.firmware.empty() ? "unknown" : c.firmware);
        switch (d.basis) {
            case Basis::Tested:
                return "open (" + console + ": the tested console)";
            case Basis::OwnCheck:
                return "open (" + console + ": this console passed its own check"
                       + (d.motion ? "" : "; motion search on the processor") + (d.restoration ? "" : "; restoration on the processor")
                       + (d.detail.empty() ? "" : ": " + d.detail) + ")";
            case Basis::Checking:
                return "open for this console's check (" + console + ")";
            case Basis::Closed:
                break;
        }
        switch (d.why) {
            case Why::Firmware:
                return "closed (" + console + ": only " + TESTED_FIRMWARE + " was tested; "
                       + (d.autoCheck ? "the app checks it by itself" : "no check") + ")";
            case Why::Pro:
                return "closed (" + console + ": a PS4 Pro was never tested; "
                       + (d.autoCheck ? "the app checks it by itself" : "no check") + ")";
            case Why::UnknownFirmware:
                return "closed (" + console + ": the system software version is not known)";
            case Why::CheckFailed:
                return "closed (" + console + ": this console's check failed: " + problemName(d.problem)
                       + (d.detail.empty() ? "" : ", " + d.detail) + ")";
            case Why::CheckEnded:
                return "closed (" + console + ": the app ended during this console's check"
                       + (d.autoCheck ? "; checked once more by itself" : "; not again in this build") + ")";
            case Why::None:
                break;
        }
        return "closed (" + console + ")";
    }

    Problem classify(const std::string &reason) {
        if (reason.empty()) return Problem::None;
        if (find(reason, "wrong")) return Problem::Wrong;
        if (find(reason, "did not end") || find(reason, "in time")) return Problem::Hang;
        if (find(reason, "refused") || find(reason, "not accepted")) return Problem::Refused;
        if (find(reason, "bad commands")) return Problem::Other;   // the app's own commands, before they were sent
        if (find(reason, "Memory") || find(reason, "memory")) return Problem::Memory;
        if (find(reason, "driver") || find(reason, "sandbox") || find(reason, "only tested")) return Problem::Start;
        return Problem::Other;
    }

    void setPermission(bool open, const std::string &whyNot) {
        std::lock_guard<std::mutex> l(permissionMutex);
        permissionSet = true;
        permissionOpen = open;
        permissionWhy = open ? std::string() : whyNot;
    }

    bool permitted(const Console &c, Use use, std::string &whyNot) {
        if (use == Use::Output) {
            return true;   // 1.1.1: the app's own picture is not this rule's (gpu_gate.h)
        }
        return permitted(c, whyNot);
    }

    bool permitted(const Console &c, std::string &whyNot) {
        std::lock_guard<std::mutex> l(permissionMutex);
        if (!permissionSet) {
            if (tested(c)) {
                return true;
            }
            whyNot = std::string("only tested on a base PS4 with firmware ") + TESTED_FIRMWARE;   // 1.0.0's words
            return false;
        }
        if (!permissionOpen) {
            whyNot = permissionWhy.empty() ? "not allowed on this console" : permissionWhy;
        }
        return permissionOpen;
    }

    void resetPermissionForTests() {
        std::lock_guard<std::mutex> l(permissionMutex);
        permissionSet = permissionOpen = false;
        permissionWhy.clear();
    }
}

#include "startup_report.h"

#include "validation_report.h"
#include "../platform/durable_file.h"
#include "../platform/fs.h"
#include "../platform/log.h"

namespace startupreport {

    // i18n-exempt-begin: a diagnostics file in English, read by the developer

    bool wanted(const startup::Verdict &v) {
        return v.previous == startup::Previous::DiedStarting && v.sameBuild && v.failedStarts >= 1
               && v.failedStarts <= MAX_REPORTS;
    }

    std::string compose(const Facts &f, const startup::Verdict &v, const std::string &stateText,
                        const std::string &previousLog) {
        std::string s;
        s += "V7 Player startup report\n";
        s += "========================\n";
        s += "The previous start of this build stopped before V7's first screen. This file was written by the next\n";
        s += "start, before it tried again. It holds no account, address or password: the log below was redacted\n";
        s += "when it was written, and every address in it is cut to [host] here.\n\n";
        s += "build:            " + f.build + " (" + f.edition + ")\n";
        s += "system software:  " + f.firmware + "\n";
        s += "console:          " + std::string(f.pro ? "PS4 Pro" : "PS4 / PS4 Slim (not a Pro)") + "\n";
        s += "file system:      " + f.fileSystem + "\n";
        s += "stopped in stage: " + (v.stage.empty() ? std::string("?") : v.stage) + "\n";
        s += "failed starts:    " + std::to_string(v.failedStarts) + " in a row\n";
        std::string skips;
        for (const auto &k: v.skip) skips += (skips.empty() ? "" : ", ") + k;
        s += "crash guard:      " + (v.guardOff ? std::string("off (the state file cannot be written)")
                                     : skips.empty() ? std::string("nothing skipped (the stage is not optional)")
                                                     : "this start skips: " + skips) + "\n\n";
        s += "--- startup state file (logs/startup.txt) as the failed start left it ---\n";
        s += stateText.empty() ? "(none)\n" : report::maskForReport(stateText);
        if (!s.empty() && s.back() != '\n') s += '\n';
        s += "\n--- the failed start's log (logs/log.prev.txt, last part) ---\n";
        s += previousLog.empty() ? "(none: the start stopped before its log was written)\n"
                                 : report::maskForReport(report::tail(previousLog, LOG_TAIL));
        if (s.back() != '\n') s += '\n';
        return s;
    }

    std::string fileName(const std::string &build, int failedStarts) {
        std::string b;
        for (char c: build) {
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.'
                            || c == '-' || c == '_';
            b += ok ? c : '-';
        }
        return "V7-Player-Startup-Report-" + b + "-" + std::to_string(failedStarts) + ".txt";
    }

    Written write(const std::string &dataDir, const std::vector<std::string> &usbRoots, const std::string &name,
                  const std::string &text) {
        Written w;
        auto one = [&](const std::string &dir, bool local) {
            const std::string path = dir + name;
            if (fs::exists(path)) {
                (local ? w.local : (w.usb.emplace_back(), w.usb.back())) = path;
                return;
            }
            const durable::Outcome o = durable::createNew(path, text);
            if (o.ok) {
                (local ? w.local : (w.usb.emplace_back(), w.usb.back())) = path;
            } else {
                w.errors.push_back(path + ": " + o.text());
            }
        };
        const std::string reports = dataDir + "reports/";
        std::string err;
        if (fs::ensureDir(reports, &err)) {
            one(reports, true);
        } else {
            w.errors.push_back(reports + ": " + err);
        }
        for (const std::string &root: usbRoots) one(root, false);
        return w;
    }

    void run(const std::string &dataDir, const startup::Tracker &tracker, const std::string &stateTextBefore,
             const Facts &facts, const std::vector<std::string> &usbRoots) {
        const startup::Verdict &v = tracker.verdict();
        if (!wanted(v)) return;
        std::string previousLog;
        fs::readFile(dataDir + "logs/log.prev.txt", previousLog, 8u * 1024 * 1024);
        const std::string text = compose(facts, v, stateTextBefore, previousLog);
        const Written w = write(dataDir, usbRoots, fileName(facts.build, v.failedStarts), text);
        LOG_W("startup", "startup report %d of %d written: console %s, %zu USB drive(s) of %zu",
              v.failedStarts, MAX_REPORTS, w.local.empty() ? "no" : "yes", w.usb.size(), usbRoots.size());
        for (const std::string &e: w.errors) LOG_W("startup", "startup report not written: %s", e.c_str());
    }

    // i18n-exempt-end
}

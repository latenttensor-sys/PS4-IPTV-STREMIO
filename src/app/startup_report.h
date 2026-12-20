// next cycle P10 (§19): a startup report for consoles where V7 does not open (the firmware 12.50 report).
//
// When the previous start of this build stopped before its first frame, the next start writes one plain text file,
// before the stage that failed runs again:
//   <data>reports/V7-Player-Startup-Report-<build>-<n>.txt    always (GoldHEN FTP: /user/data/PS4IPTV/reports/)
//   <usb root>V7-Player-Startup-Report-<build>-<n>.txt         on every USB drive plugged in (an app that never opens
//                                                               cannot be asked for its Diagnostics export)
// n = the failed starts in a row; at most MAX_REPORTS per build, so a console that keeps failing does not fill a drive.
// Only new files are created (durable::createNew): nothing on the drive is replaced or removed.
//
// What is in it: the build, the system software version, base or Pro, which file system paths the app can see
// (booleans), the startup state file and the last part of the previous start's log. No user data: the log is redacted
// when it is written (platform/redact.h) and every URL is cut to "scheme://[host]" here (report::maskForReport);
// file names below a USB drive are masked by the log itself. Nothing is sent anywhere.

#ifndef PS4IPTV_APP_STARTUP_REPORT_H
#define PS4IPTV_APP_STARTUP_REPORT_H

#include <string>
#include <vector>

#include "../platform/startup_state.h"

namespace startupreport {

    constexpr int MAX_REPORTS = 3;
    constexpr size_t LOG_TAIL = 96 * 1024;

    struct Facts {
        std::string build;          // "1.0.0-NEXT1-..."
        std::string edition;        // "Lite", "Premium"
        std::string firmware;       // "12.50", "unknown"
        bool pro = false;
        std::string fileSystem;     // sysinfo::fileSystemView()
    };

    // whether this start writes a report: the previous start of THIS build died before its first frame, and fewer
    // than MAX_REPORTS were written for it
    bool wanted(const startup::Verdict &v);

    // the report's text. stateText: the startup state file as the previous start left it; previousLog: its log
    // (log.prev.txt), cut to its last LOG_TAIL bytes and masked here.
    std::string compose(const Facts &f, const startup::Verdict &v, const std::string &stateText,
                        const std::string &previousLog);

    // "V7-Player-Startup-Report-<build>-<n>.txt" (the build's characters outside [A-Za-z0-9._-] become '-')
    std::string fileName(const std::string &build, int failedStarts);

    struct Written {
        std::string local;               // the console's copy ("" when it could not be written)
        std::vector<std::string> usb;    // the drives' copies
        std::vector<std::string> errors; // one line per copy that failed
    };

    // writes the report to <dataDir>reports/ and to each USB root (each ends with '/'). An existing file of the same
    // name is left as it is (counted as written: an earlier start of the same count made it).
    Written write(const std::string &dataDir, const std::vector<std::string> &usbRoots, const std::string &name,
                  const std::string &text);

    // main.cpp, right after the startup tracker read the previous state: the whole step (reads the files, writes the
    // copies, logs the outcome). Never throws; a failure is logged and the start goes on.
    void run(const std::string &dataDir, const startup::Tracker &tracker, const std::string &stateTextBefore,
             const Facts &facts, const std::vector<std::string> &usbRoots);
}

#endif // PS4IPTV_APP_STARTUP_REPORT_H

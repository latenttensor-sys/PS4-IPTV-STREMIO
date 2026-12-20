// next cycle P10 (§19): the startup report written after a start that never reached its first screen
// (src/app/startup_report.h).
#include "check.h"

#include <cstdlib>
#include <string>

#include "app/startup_report.h"
#include "platform/fs.h"

using namespace startupreport;

namespace {
    startup::Verdict died(int failed, bool same = true) {
        startup::Verdict v;
        v.previous = startup::Previous::DiedStarting;
        v.stage = "renderer";
        v.sameBuild = same;
        v.failedStarts = failed;
        return v;
    }
}

TEST(startup_report_only_after_a_failed_start_of_this_build) {
    CHECK(wanted(died(1)) && wanted(died(MAX_REPORTS)));
    CHECK(!wanted(died(MAX_REPORTS + 1)));   // a console that keeps failing does not fill a drive
    CHECK(!wanted(died(1, false)));          // a new build: its first start is not a failure of its own
    startup::Verdict v;
    for (auto p: {startup::Previous::None, startup::Previous::Exited, startup::Previous::Closed,
                  startup::Previous::Unreadable}) {
        v.previous = p;
        v.failedStarts = 1;
        v.sameBuild = true;
        CHECK(!wanted(v));
    }
    CHECK(fileName("1.0.0-NEXT1-abc", 2) == "V7-Player-Startup-Report-1.0.0-NEXT1-abc-2.txt");
    CHECK(fileName("a/b\\c d", 1) == "V7-Player-Startup-Report-a-b-c-d-1.txt");
}

TEST(startup_report_holds_no_address) {
    Facts f{"1.0.0-NEXT1-abc", "Premium", "12.50", false, "/data yes, /mnt no"};
    startup::Verdict v = died(2);
    v.skip.insert("player");
    const std::string log = "I app starting\n"
                            "I iptv loading http://secret-provider.example.com:8080/player_api.php?username=[...]\n"
                            "I net https://cdn.private.example.org/live/x.m3u8 opened\n"
                            "I startup stage: renderer\n";
    const std::string text = compose(f, v, "build=1.0.0-NEXT1-abc\nphase=starting\nstage=renderer\n", log);
    CHECK(text.find("system software:  12.50") != std::string::npos);
    CHECK(text.find("PS4 / PS4 Slim (not a Pro)") != std::string::npos);
    CHECK(text.find("stopped in stage: renderer") != std::string::npos);
    CHECK(text.find("this start skips: player") != std::string::npos);
    CHECK(text.find("stage=renderer") != std::string::npos);
    CHECK(text.find("I startup stage: renderer") != std::string::npos);
    CHECK(text.find("secret-provider") == std::string::npos);
    CHECK(text.find("private.example.org") == std::string::npos);
    CHECK(text.find("http://[host]") != std::string::npos);
    // a long log: only its last part, from the start of a line
    std::string big;
    for (int i = 0; i < 20000; i++) big += "I line " + std::to_string(i) + " of a long log\n";
    const std::string cut = compose(f, died(1), "", big);
    CHECK(cut.size() < LOG_TAIL + 4096);
    CHECK(cut.find("I line 19999 of a long log") != std::string::npos);
    CHECK(cut.find("I line 0 of") == std::string::npos);
    CHECK(compose(f, died(1), "", "").find("(none: the start stopped before its log was written)") != std::string::npos);
}

TEST(startup_report_written_to_console_and_drives_never_replacing) {
    const char *tmp = std::getenv("PS4IPTV_TEST_TMP");
    CHECK(tmp != nullptr);
    if (tmp == nullptr) return;
    const std::string base = std::string(tmp) + "/startup-report/";
    const std::string data = base + "data/", usbA = base + "usb0/", usbB = base + "usb1/", gone = base + "usb7/";
    CHECK(fs::ensureDir(data) && fs::ensureDir(usbA) && fs::ensureDir(usbB));
    const std::string name = fileName("b", 1);
    CHECK(fs::writeFileAtomic(usbB + name, "the user's own file"));   // already there: left as it is
    Written w = write(data, {usbA, usbB, gone}, name, "report text\n");
    CHECK(w.local == data + "reports/" + name);
    CHECK(w.usb.size() == 2);
    CHECK(w.errors.size() == 1);   // the drive that is not there
    std::string got;
    CHECK(fs::readFile(data + "reports/" + name, got, 1024) && got == "report text\n");
    CHECK(fs::readFile(usbA + name, got, 1024) && got == "report text\n");
    CHECK(fs::readFile(usbB + name, got, 1024) && got == "the user's own file");
    CHECK(!fs::exists(usbA + name + ".partial"));
    // the same start count again (e.g. the console was switched off while writing): nothing new, nothing replaced
    w = write(data, {usbA}, name, "other text\n");
    CHECK(w.errors.empty() && fs::readFile(usbA + name, got, 1024) && got == "report text\n");
}

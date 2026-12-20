// 1.0.1: where the graphics processor may be opened (src/player/gpu/gpu_gate.h): 1.0.0's rule by default, a console's
// own check as the only way to widen it, every record tied to exactly one console, system software and build.

#include "check.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../../src/player/gpu/gpu_gate.h"

using namespace gpugate;

namespace {
    const std::string BUILD = "R101-0123456789ab-premium";

    Record passedRecord(const std::string &firmware, bool pro, const std::string &build = BUILD) {
        Record r;
        r.build = build;
        r.firmware = firmware;
        r.pro = pro;
        r.result = Result::Passed;
        r.problem = Problem::None;
        r.drawn = 24;
        r.searched = 8;
        r.restored = 6;
        r.ms = 2150;
        return r;
    }
}

// The customer case and its neighbours: only the tested console opens by itself; every other firmware and the Pro
// stay closed with the reason and the offer of a check; an unreadable version gets no check.
TEST(gpugate_closed_everywhere_but_the_tested_console_by_default) {
    const Record none;
    struct Case { const char *firmware; bool pro; bool open; Why why; bool canCheck; };
    const std::vector<Case> cases = {
            {"13.02", false, true, Why::None, false},             // the developer's console (1.0.0: tested)
            {"12.50", false, false, Why::Firmware, true},         // the customer's PS4 Slim
            {"12.52", false, false, Why::Firmware, true},         // the community report
            {"12.02", false, false, Why::Firmware, true},
            {"11.00", false, false, Why::Firmware, true},
            {"9.00", false, false, Why::Firmware, true},
            {"13.00", false, false, Why::Firmware, true},
            {"13.04", false, false, Why::Firmware, true},
            {"13.50", false, false, Why::Firmware, true},
            {"13.52", false, false, Why::Firmware, true},
            {"13.02", true, false, Why::Pro, true},               // PS4 Pro: never tested, even on 13.02
            {"12.50", true, false, Why::Pro, true},
            {"unknown", false, false, Why::UnknownFirmware, false},
            {"", false, false, Why::UnknownFirmware, false},
            {"host", false, false, Why::UnknownFirmware, false},
            {"1302", false, false, Why::UnknownFirmware, false},
            {"13.2", false, false, Why::UnknownFirmware, false},
    };
    for (const Case &c: cases) {
        const Decision d = decide({c.firmware, c.pro}, none, BUILD, false);
        CHECK(d.open == c.open);
        CHECK(d.why == c.why);
        CHECK(d.canCheck == c.canCheck);
        CHECK(d.basis == (c.open ? Basis::Tested : Basis::Closed));
        CHECK(!describe({c.firmware, c.pro}, d).empty());
    }
    CHECK(describe({"12.50", false}, decide({"12.50", false}, none, BUILD, false)).find("only 13.02 was tested")
          != std::string::npos);
}

TEST(gpugate_opens_only_on_this_consoles_own_passed_check) {
    const Console slim{"12.50", false};
    const Decision d = decide(slim, passedRecord("12.50", false), BUILD, false);
    CHECK(d.open && d.basis == Basis::OwnCheck && !d.canCheck && d.why == Why::None);
    CHECK(describe(slim, d).find("passed its own check") != std::string::npos);
    // never another console's, system software's, model's or build's record
    CHECK(!decide(slim, passedRecord("12.52", false), BUILD, false).open);
    CHECK(!decide(slim, passedRecord("12.50", true), BUILD, false).open);
    CHECK(!decide(slim, passedRecord("12.50", false, "R100-a36092f657bd-premium"), BUILD, false).open);
    CHECK(!decide(slim, passedRecord("12.50", false, "R101-0123456789ab-lite"), BUILD, false).open);
    CHECK(!decide(slim, passedRecord("12.50", false), "", false).open);
    // after a system update the old record is ignored: closed and the check offered again
    const Decision updated = decide({"13.04", false}, passedRecord("12.50", false), BUILD, false);
    CHECK(!updated.open && updated.why == Why::Firmware && updated.canCheck);
    // a Pro that passed its own check
    const Decision pro = decide({"12.50", true}, passedRecord("12.50", true), BUILD, false);
    CHECK(pro.open && pro.basis == Basis::OwnCheck);
    // the tested console needs no record and ignores one
    Record failed = passedRecord("13.02", false);
    failed.result = Result::Failed;
    failed.problem = Problem::Wrong;
    CHECK(decide({"13.02", false}, failed, BUILD, false).basis == Basis::Tested);
}

TEST(gpugate_a_failed_or_ended_check_keeps_it_off_and_can_be_repeated) {
    const Console slim{"12.52", false};
    Record failed = passedRecord("12.52", false);
    failed.result = Result::Failed;
    failed.problem = Problem::Wrong;
    failed.detail = "drawing: a wrong pixel: plane 0, 5 x 40 is 137, not 136";
    Decision d = decide(slim, failed, BUILD, false);
    CHECK(!d.open && d.why == Why::CheckFailed && d.problem == Problem::Wrong && d.canCheck);
    CHECK(d.detail == failed.detail);
    CHECK(describe(slim, d).find("check failed") != std::string::npos);
    Record ended = passedRecord("12.52", false);
    ended.result = Result::Ended;
    ended.problem = Problem::Ended;
    d = decide(slim, ended, BUILD, false);
    CHECK(!d.open && d.why == Why::CheckEnded && d.problem == Problem::Ended && d.canCheck);
    // while the viewer's check runs the graphics processor may be opened for it, and no second check starts
    d = decide(slim, ended, BUILD, true);
    CHECK(d.open && d.basis == Basis::Checking && !d.canCheck);
    // ... but never for an unreadable version (its record could not be told apart)
    CHECK(!decide({"unknown", false}, Record(), BUILD, true).open);
}

TEST(gpugate_record_round_trip_and_refuses_anything_malformed) {
    Record r = passedRecord("12.50", false);
    const Record back = Record::parse(r.text());
    CHECK(back.valid() && back.build == r.build && back.firmware == "12.50" && !back.pro);
    CHECK(back.result == Result::Passed && back.problem == Problem::None && back.drawn == 24 && back.searched == 8);
    CHECK(back.restored == 6 && back.ms == 2150);
    Record f = r;
    f.result = Result::Failed;
    f.problem = Problem::Hang;
    f.detail = std::string("work did not end in time\nresult=passed\x01") + std::string(400, 'x');
    const Record fb = Record::parse(f.text());
    CHECK(fb.valid() && fb.result == Result::Failed && fb.problem == Problem::Hang);   // no line injected
    CHECK(fb.detail.size() <= Record::DETAIL_MAX && fb.detail.find('\n') == std::string::npos);
    CHECK(fb.detail.rfind("work did not end in time result=passed ", 0) == 0);
    const std::string good = r.text();
    auto replaced = [&](const std::string &from, const std::string &to) {
        std::string t = good;
        const size_t at = t.find(from);
        CHECK(at != std::string::npos);
        if (at != std::string::npos) t.replace(at, from.size(), to);
        return Record::parse(t);
    };
    CHECK(!Record::parse("").valid());
    CHECK(!Record::parse("V7 graphics processor check 2\n" + good.substr(good.find('\n') + 1)).valid());
    CHECK(!replaced("result=passed", "result=maybe").valid());
    CHECK(!replaced("result=passed", "result=failed").valid());     // a failure must say what failed
    CHECK(!replaced("problem=none", "problem=wrong").valid());      // a pass cannot carry a problem
    CHECK(!replaced("firmware=12.50", "firmware=12.5x").valid());
    CHECK(!replaced("firmware=12.50", "firmware=").valid());
    CHECK(!replaced("pro=0", "pro=yes").valid());
    CHECK(!replaced("drawn=24", "drawn=-1").valid());
    CHECK(!replaced("drawn=24", "drawn=24\nopen=1").valid());        // nothing unknown
    CHECK(!replaced("build=" + BUILD, "build=").valid());
    CHECK(!replaced("drawn=24", "drawn").valid());
    CHECK(!Record::parse(good + std::string(Record::FILE_MAX, ' ')).valid());
    std::string crlf;   // CRLF lines are read as well
    for (char ch: good) {
        if (ch == '\n') crlf += '\r';
        crlf += ch;
    }
    CHECK(Record::parse(crlf).valid());
}

TEST(gpugate_classifies_the_painters_reasons) {
    CHECK(classify("") == Problem::None);
    CHECK(classify("drawing: a wrong pixel: plane 0, 5 x 40 is 137, not 136") == Problem::Wrong);
    CHECK(classify("motion search: a wrong vector: 3 x 4") == Problem::Wrong);
    CHECK(classify("work did not end in time") == Problem::Hang);
    CHECK(classify("earlier work did not end: start the console again") == Problem::Hang);
    CHECK(classify("the driver refused a command (0x80d11000)") == Problem::Refused);
    CHECK(classify("sceKernelAllocateDirectMemory: 0x80020023") == Problem::Memory);
    CHECK(classify("the driver was not loaded: 0x80020002") == Problem::Start);
    CHECK(classify("no sandbox folder") == Problem::Start);
    CHECK(classify("bad commands: arguments outside of the memory") == Problem::Other);   // the app's own commands
    CHECK(classify("something else") == Problem::Other);
    for (Problem p: {Problem::None, Problem::Start, Problem::Memory, Problem::Wrong, Problem::Hang, Problem::Refused,
                     Problem::Incomplete, Problem::Ended, Problem::Other}) {
        CHECK(std::string(problemName(p)).size() > 2);
    }
}

// what device_ps4.cpp asks at every open
TEST(gpugate_permission_is_1_0_0s_rule_until_the_app_decides) {
    resetPermissionForTests();
    std::string why;
    CHECK(permitted({"13.02", false}, why));
    CHECK(!permitted({"12.50", false}, why) && why == "only tested on a base PS4 with firmware 13.02");
    CHECK(!permitted({"13.02", true}, why));
    setPermission(true, "");
    why.clear();
    CHECK(permitted({"12.50", false}, why) && why.empty());
    setPermission(false, "graphics processor closed (base PS4, system software 12.50: only 13.02 was tested)");
    CHECK(!permitted({"13.02", false}, why) && why.find("only 13.02 was tested") != std::string::npos);
    setPermission(false, "");
    CHECK(!permitted({"12.50", false}, why) && !why.empty());
    resetPermissionForTests();
    CHECK(permitted({"13.02", false}, why));
}

// 1.1.1 (issue #5): the app's own picture (V7_NATIVE) is never this rule's: before the app decides, on any system
// software and model, and after a failed check. The processing keeps the rule.
TEST(gpugate_the_picture_opens_on_every_console_the_processing_keeps_its_rule) {
    std::string why;
    const Console consoles[] = {{"9.60", false}, {"12.50", false}, {"13.02", true}, {"11.00", true}, {"unknown", false},
                                {"", true}, {"13.02", false}};
    resetPermissionForTests();   // the start: the native screen opens before App decides anything
    for (const Console &c: consoles) {
        why.clear();
        CHECK(permitted(c, Use::Output, why) && why.empty());
    }
    CHECK(!permitted({"9.60", false}, Use::Processing, why) && why == "only tested on a base PS4 with firmware 13.02");
    CHECK(!permitted({"13.02", true}, Use::Processing, why));
    CHECK(permitted({"13.02", false}, Use::Processing, why));
    setPermission(false, "graphics processor closed: this console's check failed");
    for (const Console &c: consoles) {
        why.clear();
        CHECK(permitted(c, Use::Output, why) && why.empty());
        CHECK(!permitted(c, Use::Processing, why) && why.find("check failed") != std::string::npos);
        CHECK(!permitted(c, why));
    }
    setPermission(true, "");
    CHECK(permitted({"9.60", false}, Use::Processing, why) && permitted({"9.60", false}, Use::Output, why));
    resetPermissionForTests();
}

// 1.1.1: the native screen opens the driver for the picture, never through the processing's open() (issue #5)
TEST(gpugate_native_screen_opens_the_driver_for_its_picture) {
    const char *dir = std::getenv("PS4IPTV_SOURCE_DIR");
    if (dir == nullptr || dir[0] == 0) {
        std::printf("  (skipped: PS4IPTV_SOURCE_DIR not set)\n");
        return;
    }
    std::ifstream f(std::string(dir) + "/native/screen.cpp", std::ios::binary);
    CHECK(f.good());
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(text.find("s.device->openOutput(info, error)") != std::string::npos);
    CHECK(text.find("s.device->open(") == std::string::npos);
    std::ifstream d(std::string(dir) + "/player/gpu/device_ps4.cpp", std::ios::binary);
    const std::string device((std::istreambuf_iterator<char>(d)), std::istreambuf_iterator<char>());
    CHECK(device.find("openFor(gpugate::Use::Processing, info, error)") != std::string::npos);
    CHECK(device.find("openFor(gpugate::Use::Output, info, error)") != std::string::npos);
}

// the check's marker: written before it starts, read at the next start
TEST(gpugate_a_marker_left_by_a_check_becomes_its_result) {
    const Console slim{"12.50", false};
    const Record ended = endedRecord(slim, BUILD);
    CHECK(ended.valid() && ended.result == Result::Ended && ended.problem == Problem::Ended && matches(ended, slim, BUILD));
    CHECK(!endedRecord({"unknown", false}, BUILD).valid() && !endedRecord(slim, "").valid());
    Record out = passedRecord("12.50", false);   // a pass of an earlier check is replaced by the crash
    CHECK(adoptMarker(ended.text(), slim, BUILD, out) && out.result == Result::Ended);
    const Decision d = decide(slim, out, BUILD, false);
    CHECK(!d.open && d.why == Why::CheckEnded && d.canCheck);   // off, and the viewer may try once more
    // another build's, console's or model's marker, a damaged one, or a finished record: nothing adopted
    Record kept = passedRecord("12.50", false);
    CHECK(!adoptMarker(endedRecord(slim, "R101-other-premium").text(), slim, BUILD, kept));
    CHECK(!adoptMarker(endedRecord({"12.52", false}, BUILD).text(), slim, BUILD, kept));
    CHECK(!adoptMarker(endedRecord({"12.50", true}, BUILD).text(), slim, BUILD, kept));
    CHECK(!adoptMarker("garbage", slim, BUILD, kept));
    CHECK(!adoptMarker(passedRecord("12.50", false).text(), slim, BUILD, kept));
    CHECK(kept.result == Result::Passed);
}

TEST(gpugate_checks_by_itself_once_and_an_ended_check_once_more_native6) {
    // NATIVE6: no setting: a console with no result checks by itself; a check during which the app ended runs once
    // more (AUTO_ATTEMPTS), a failed one is not repeated in this build; the tested console never checks
    const Console slim{"12.50", false};
    CHECK(!decide({"13.02", false}, Record(), BUILD, false).autoCheck);
    CHECK(!decide({"unknown", false}, Record(), BUILD, false).autoCheck);
    Decision d = decide(slim, Record(), BUILD, false);
    CHECK(!d.open && d.autoCheck && d.why == Why::Firmware);
    CHECK(describe(slim, d).find("checks it by itself") != std::string::npos);
    CHECK(decide({"12.50", true}, Record(), BUILD, false).autoCheck);   // a PS4 Pro as well
    // the first attempt ends the app: its marker is the record; checked once more
    CHECK(nextAttempt(Record(), slim, BUILD) == 1);
    Record ended = endedRecord(slim, BUILD, nextAttempt(Record(), slim, BUILD));
    CHECK(ended.attempts == 1 && Record::parse(ended.text()).attempts == 1);
    d = decide(slim, Record::parse(ended.text()), BUILD, false);
    CHECK(!d.open && d.why == Why::CheckEnded && d.autoCheck);
    // the second ends it too: off in this build, never a third attempt by itself
    CHECK(nextAttempt(ended, slim, BUILD) == 2);
    const Record again = endedRecord(slim, BUILD, nextAttempt(ended, slim, BUILD));
    const Record back = Record::parse(again.text());
    CHECK(back.valid() && back.attempts == 2);
    d = decide(slim, back, BUILD, false);
    CHECK(!d.open && d.why == Why::CheckEnded && !d.autoCheck);
    CHECK(describe(slim, d).find("not again in this build") != std::string::npos);
    // a failed check: not repeated by itself
    Record failed = passedRecord("12.50", false);
    failed.result = Result::Failed;
    failed.problem = Problem::Wrong;
    CHECK(!decide(slim, failed, BUILD, false).autoCheck);
    // a passed one: open, nothing more
    CHECK(!decide(slim, passedRecord("12.50", false), BUILD, false).autoCheck);
    // another build or system software starts over (one new automatic check)
    CHECK(decide(slim, back, "R102-0123456789ab-premium", false).autoCheck);
    CHECK(decide({"12.52", false}, back, BUILD, false).autoCheck);
    CHECK(nextAttempt(back, slim, "R102-0123456789ab-premium") == 1);
}

TEST(gpugate_each_part_on_its_own_native6) {
    // NATIVE6: a passed drawing keeps the graphics processor open; a motion search or restoration that failed on its
    // own runs on the processor
    const Console slim{"12.50", false};
    Record r = passedRecord("12.50", false);
    Decision d = decide(slim, r, BUILD, false);
    CHECK(d.open && d.motion && d.restoration);
    r.motion = PartResult::Failed;
    r.detail = "motion search: a wrong vector";
    const Record back = Record::parse(r.text());
    CHECK(back.valid() && back.motion == PartResult::Failed && back.restoration == PartResult::Ok);
    d = decide(slim, back, BUILD, false);
    CHECK(d.open && !d.motion && d.restoration && !d.autoCheck);
    CHECK(describe(slim, d).find("motion search on the processor") != std::string::npos);
    r.motion = PartResult::Ok;
    r.restoration = PartResult::Failed;
    d = decide(slim, Record::parse(r.text()), BUILD, false);
    CHECK(d.open && d.motion && !d.restoration);
    // the tested console and a running check: every part
    d = decide({"13.02", false}, Record(), BUILD, false);
    CHECK(d.motion && d.restoration);
    d = decide(slim, Record(), BUILD, true);
    CHECK(d.open && d.motion && d.restoration);
    // closed: no part
    d = decide(slim, Record(), BUILD, false);
    CHECK(!d.motion && !d.restoration);
    // a record that is not this app's: a failed part of a failed check, attempts of a passed one, nonsense values
    Record bad = passedRecord("12.50", false);
    bad.result = Result::Failed;
    bad.problem = Problem::Wrong;
    CHECK(!Record::parse(bad.text() + "motion=failed\n").valid());
    CHECK(!Record::parse(passedRecord("12.50", false).text() + "attempts=2\n").valid());
    CHECK(!Record::parse(passedRecord("12.50", false).text() + "motion=maybe\n").valid());
    CHECK(!Record::parse(endedRecord(slim, BUILD).text() + "attempts=0\n").valid());
    // an older (1.0.1) record has neither key: every part Ok, one attempt
    const Record older = Record::parse(passedRecord("12.50", false).text());
    CHECK(older.valid() && older.motion == PartResult::Ok && older.restoration == PartResult::Ok && older.attempts == 1);
}

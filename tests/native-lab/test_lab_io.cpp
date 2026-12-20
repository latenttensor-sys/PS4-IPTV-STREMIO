// SPDX-License-Identifier: GPL-3.0-only
// The PC test of the native lab's journal: a step that began and never ended (the process died inside it) is
// INTERRUPTED on the next launch and never runs again; finished steps keep their results; logs never overwrite.
//   V7_NATIVE_DATA=<empty folder> ./test_lab_io
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

#include "lab_io.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

int main() {
    // launch 1 (a child process): a passes, b begins and the process dies
    const pid_t child = fork();
    if (child == 0) {
        lab::start("TEST00001", "test");
        lab::Journal j;
        j.load("TEST00001");
        j.begin("a");
        j.end("a", "PASS one");
        j.begin("b");
        _exit(7);   // as a crash: no end for b
    }
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 7);
    // launch 2
    CHECK(lab::start("TEST00001", "test"));
    CHECK(lab::logName() == "V7-NATIVE-TEST00001-run000002.log");
    lab::Journal j;
    CHECK(j.load("TEST00001"));
    CHECK(j.get("a").state == lab::Step::Done && j.get("a").result == "PASS one");
    CHECK(j.get("b").state == lab::Step::Begun);
    const auto q = j.quarantine();
    CHECK(q.size() == 1 && q[0] == "b");
    CHECK(j.get("b").state == lab::Step::Done && j.get("b").result.rfind("INTERRUPTED", 0) == 0);
    CHECK(j.get("c").state == lab::Step::NotRun);
    j.begin("c");
    j.end("c", "SKIP multi\nline");
    // launch 3 reads all of it back
    lab::Journal k;
    CHECK(k.load("TEST00001"));
    CHECK(k.quarantine().empty());
    CHECK(k.get("b").result.rfind("INTERRUPTED", 0) == 0);
    CHECK(k.get("c").result == "SKIP multi line");
    CHECK(k.order().size() == 3 && k.order()[0] == "a" && k.order()[2] == "c");
    CHECK(lab::saveFile("x.txt", "one"));
    CHECK(!lab::saveFile("x.txt", "two"));   // never overwrites
    printf("%s, %d failures\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}

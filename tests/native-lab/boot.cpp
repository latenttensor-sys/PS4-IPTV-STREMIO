// SPDX-License-Identifier: GPL-3.0-only
// The first code of the lab that runs: one line that the process executes its own code, then the heap, then a line that
// says which memory the heap got. NATIVE1 left no file at all because its first allocation came before its first line.
// A plain constructor in the FIRST source file of CMakeLists.txt: .init_array keeps the link order, and PacBrew's
// link.x leaves constructors with a priority (.init_array.NNN) out of the table: they never run.
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>

#include "../../src/native/heap_ps4.h"

namespace lab {
    void heapText(char *out, size_t size);   // lab_io.cpp; no allocation
}

namespace {
    __attribute__((constructor)) void boot() {
        mkdir("/data/V7NAT", 0777);
        const int f = open("/data/V7NAT/V7-NATIVE-" LAB_TITLE "-boot.txt", O_WRONLY | O_CREAT | O_APPEND, 0666);
        static const char line[] = "BOOT " LAB_TITLE " " LAB_BUILD ": running, no allocation yet\n";
        if (f >= 0 && write(f, line, sizeof(line) - 1) > 0) {
            fsync(f);
        }
        malloc_init();
        if (f >= 0) {
            static char text[400];
            lab::heapText(text, sizeof(text) - 1);
            strcat(text, "\n");
            if (write(f, text, strlen(text)) > 0) {
                fsync(f);
            }
            close(f);
        }
    }
}

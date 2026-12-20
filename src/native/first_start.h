// SPDX-License-Identifier: GPL-3.0-only
// The native build is a test title beside the working V7 Player and keeps its data in its own folder, so that nothing it
// writes reaches the other one's. Its first start copies the other one's settings, sources and lists there (on the
// console, nothing leaves it); the original files are only read.
#ifndef V7_NATIVE_FIRST_START_H
#define V7_NATIVE_FIRST_START_H

#include <string>

namespace native::firststart {

    struct Result {
        bool tried = false;   // false: this folder has settings or sources already, or the other one does not exist
        int copied = 0, failed = 0;
    };

    Result import(const std::string &from, const std::string &to);
}

#endif

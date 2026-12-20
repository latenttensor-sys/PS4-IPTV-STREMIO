// SPDX-License-Identifier: GPL-3.0-only
// V7 native video path: what it needs from the system beside the graphics processor's device (player/gpu/device.h) and
// the video output (video_out.h). system_ps4.cpp: the console, looked up at run time. The PC simulation of the console
// (tests/native-lab/simconsole) answers the same calls.
#ifndef V7_NATIVE_SYSTEM_H
#define V7_NATIVE_SYSTEM_H

#include <cstdint>
#include <string>

namespace native::system {

    // libSceGnmDriver's two other functions, after gpu::Device::open() loaded it. error: what is missing
    bool openDriver(std::string &error);

    int defaultState(uint32_t *words, uint32_t count);   // the driver's own start state: how many words, or an error

    int submitDone();                                    // "this picture is done": expected regularly by the system

    std::string hideSplashScreen();                      // an app that shows its own pictures has to; for the log

    void sleep(unsigned microseconds);

    double seconds();                                    // real time

    void fence();
}

#endif

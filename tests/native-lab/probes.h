// SPDX-License-Identifier: GPL-3.0-only
// The native lab's research probes (probes.cpp explains each). Every function returns its step's result line.
#pragma once

#include <string>

namespace lab {
    std::string sonyModules();
    std::string sonyActivation();
    std::string sonyHevcQuery();
    std::string vdecswQuery();
    std::string pigletSteps();
    std::string pigletConfigure(int variant);   // 0 as SDL, 1 small, 2 flexible flags
    std::string pigletEgl();
}

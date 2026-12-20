// NATIVE5-FIX1: check_crash.sh links termination.cpp alone (its crash hooks); since NG13-FIX3 termination.cpp flushes the
// log writer (diag::flush, platform/log.cpp) at an exit boundary. The log itself is not what this test checks: nothing
// to flush here.
#include "platform/log.h"
namespace diag { void flush() {} }

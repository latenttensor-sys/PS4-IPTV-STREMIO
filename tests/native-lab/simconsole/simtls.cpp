// SPDX-License-Identifier: GPL-3.0-only
// Linked last: the top of this program's thread-local data, where the simulated program has its own (simconsole.cpp).
alignas(64) thread_local char simProgramTls[65536];

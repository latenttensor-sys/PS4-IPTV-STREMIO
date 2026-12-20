/* SPDX-License-Identifier: GPL-3.0-only
 * NEXT4 §2: the HEVC lab without SDL or Piglet. NEXT3's console run ended in CE-34878-0 because suite 1's ui.c
 * could not open its shader files (ui_v.bin / ui_f.bin were not packaged) and the runner then left with _Exit(98):
 * the decoder was never reached. The lab's jobs need no picture on screen (whole-picture checks and decode speed run
 * on the CPU's copy), so nothing graphical is opened at all: no system renderer, no 512 MiB of Piglet memory, no
 * shader files. The TV shows the system's black screen while the lab runs; the logs are the result. */
#include "ui.h"
#include <stddef.h>

uint64_t ui_confirmed_flips(void) { return UINT64_MAX; }
uint64_t ui_graphics_memory(void) { return UINT64_MAX; }
int ui_open(void) { return 0; }
int ui_poll(void) { return 0; }
int ui_status(const char *title, const char *body, const char *footer) {
    (void)title; (void)body; (void)footer;
    return 0;
}
/* no render job is in the lab's plan; one asked for anyway is refused (reported as a skipped format, not a pass) */
int ui_video_open(unsigned w, unsigned h, int mode, int check) {
    (void)w; (void)h; (void)mode; (void)check;
    return -1;
}
int ui_video_frame(const uint8_t *nv, unsigned pitch, unsigned rows, const uint8_t *i420, int mode) {
    (void)nv; (void)pitch; (void)rows; (void)i420; (void)mode;
    return -1;
}
int ui_video_compare(const uint8_t *nv, unsigned pitch, unsigned rows) {
    (void)nv; (void)pitch; (void)rows;
    return -1;
}
void ui_video_close(void) {}
int ui_close(void) { return 0; }
const char *ui_extensions(void) { return "headless lab (NEXT4): no SDL, no Piglet, no GL context"; }

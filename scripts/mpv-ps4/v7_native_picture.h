/* SPDX-License-Identifier: GPL-3.0-or-later
 * V7 native video path: what mpv's render API hands to the player instead of drawing (vo_libmpv-native.patch and
 * vo_v7native.c in libmpv, src/player/pplay/video_texture.cpp in the player).
 *
 *   mpv_render_context_create: MPV_RENDER_PARAM_API_TYPE = V7_NATIVE_API_TYPE
 *   mpv_render_context_render: MPV_RENDER_PARAM_SW_SIZE (int[2], the screen) and MPV_RENDER_PARAM_SW_POINTER
 *                              (struct v7_native_picture *, filled in)
 *
 * The picture's planes and the text stay valid until the next render call, or until the context is freed.
 */
#ifndef V7_NATIVE_PICTURE_H
#define V7_NATIVE_PICTURE_H

#include <stdint.h>

#define V7_NATIVE_API_TYPE "v7native"

enum { V7_NATIVE_YUV420P = 0, V7_NATIVE_YUV420P10 = 1, V7_NATIVE_NV12 = 2, V7_NATIVE_P010 = 3 };
enum { V7_NATIVE_MATRIX_601 = 0, V7_NATIVE_MATRIX_709 = 1, V7_NATIVE_MATRIX_2020 = 2 };
enum { V7_NATIVE_SDR = 0, V7_NATIVE_PQ = 1, V7_NATIVE_HLG = 2 };

struct v7_native_picture {
    int valid;                      /* a picture: everything below counts */
    int format;                     /* V7_NATIVE_YUV420P ... */
    const uint8_t *plane[3];        /* the first pixel that is shown */
    int stride[3];                  /* bytes */
    int width, height;              /* the part that is shown */
    int x, y, w, h;                 /* where on the screen */
    int matrix, full_range, transfer, bt2020;   /* bt2020: the primaries */
    double peak_nits;               /* 0: not known */
    uint64_t serial;                /* another one for every other picture */
    int source_width, source_height;   /* all of it, for the log */

    const uint32_t *text;           /* premultiplied B G R A; NULL: none */
    int text_stride;                /* bytes */
    int text_x, text_y, text_w, text_h;
    uint32_t text_serial;           /* another one when its pixels changed */

    /* NATIVE5: the source's primaries as chromaticities (x, y of red, green, blue, white), mpv's own table for its
     * reading of the file (P3, BT.601, BT.470M, ... included); all 0: not given (bt2020 says which) */
    float primaries[8];
};

#endif

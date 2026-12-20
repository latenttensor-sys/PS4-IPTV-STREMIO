/* SPDX-License-Identifier: GPL-3.0-or-later
 * V7 native video path: a render backend of mpv's render API that draws nothing. mpv keeps deciding which picture is
 * shown when (its timing, dropping and redrawing are vo_libmpv.c's, unchanged); this hands the decoded picture to the
 * player where the decoder left it, with its colours described, and mpv's subtitles and messages as one transparent
 * picture. Included at the end of vo_libmpv.c (vo_libmpv-native.patch), in mpv's own style (LGPL-2.1-or-later code).
 */
#include <libavutil/pixfmt.h>

#include "sub/draw_bmp.h"
#include "sub/osd.h"
#include "video/csputils.h"
#include "video/fmt-conversion.h"
#include "v7_native_picture.h"

/* The player sends a picture to the graphics processor and goes on: this many stay referenced, the one given last and
 * those before it (src/player/pplay/video_texture.cpp waits before it lets an older one go). */
#define V7_HELD 4

struct v7_priv {
    struct osd_state *osd;
    struct mp_draw_sub_cache *text;
    struct mp_image_params params;
    struct mp_rect src, dst;
    struct mp_osd_res osd_res;
    struct mp_image *held[V7_HELD];   /* the planes the player shows; [0]: the one given last */
    uint64_t held_id, serial;
    uint32_t text_serial;
    bool text_shown;
};

static int v7_format(int imgfmt)
{
    if (imgfmt == IMGFMT_420P)
        return V7_NATIVE_YUV420P;
    if (imgfmt == IMGFMT_NV12)
        return V7_NATIVE_NV12;
    if (imgfmt == IMGFMT_P010)
        return V7_NATIVE_P010;
    if (imgfmt == pixfmt2imgfmt(AV_PIX_FMT_YUV420P10))
        return V7_NATIVE_YUV420P10;
    return -1;
}

static int v7_init(struct render_backend *ctx, mpv_render_param *params)
{
    char *api = get_mpv_render_param(params, MPV_RENDER_PARAM_API_TYPE, NULL);
    if (!api)
        return MPV_ERROR_INVALID_PARAMETER;
    if (strcmp(api, V7_NATIVE_API_TYPE) != 0)
        return MPV_ERROR_NOT_IMPLEMENTED;
    struct v7_priv *p = talloc_zero(NULL, struct v7_priv);
    ctx->priv = p;
    p->text = mp_draw_sub_alloc(p, ctx->global);
    return 0;
}

static bool v7_check_format(struct render_backend *ctx, int imgfmt)
{
    return v7_format(imgfmt) >= 0;
}

static int v7_set_parameter(struct render_backend *ctx, mpv_render_param param)
{
    return MPV_ERROR_NOT_IMPLEMENTED;
}

static void v7_reconfig(struct render_backend *ctx, struct mp_image_params *params)
{
    struct v7_priv *p = ctx->priv;
    p->params = *params;
    p->held_id = 0;
}

static void v7_reset(struct render_backend *ctx)
{
}

static void v7_update_external(struct render_backend *ctx, struct vo *vo)
{
    struct v7_priv *p = ctx->priv;
    p->osd = vo ? vo->osd : NULL;
}

static void v7_resize(struct render_backend *ctx, struct mp_rect *src,
                      struct mp_rect *dst, struct mp_osd_res *osd)
{
    struct v7_priv *p = ctx->priv;
    p->src = *src;
    p->dst = *dst;
    p->osd_res = *osd;
}

static int v7_get_target_size(struct render_backend *ctx, mpv_render_param *params,
                              int *out_w, int *out_h)
{
    int *size = get_mpv_render_param(params, MPV_RENDER_PARAM_SW_SIZE, NULL);
    if (!size)
        return MPV_ERROR_INVALID_PARAMETER;
    *out_w = size[0];
    *out_h = size[1];
    return 0;
}

static void v7_describe(struct v7_native_picture *out, const struct mp_image_params *params)
{
    struct mp_image_params c = *params;
    mp_image_params_guess_csp(&c);
    out->matrix = c.color.space == MP_CSP_BT_2020_NC || c.color.space == MP_CSP_BT_2020_C ? V7_NATIVE_MATRIX_2020
                : c.color.space == MP_CSP_BT_709 ? V7_NATIVE_MATRIX_709 : V7_NATIVE_MATRIX_601;
    out->full_range = c.color.levels == MP_CSP_LEVELS_PC;
    out->transfer = c.color.gamma == MP_CSP_TRC_PQ ? V7_NATIVE_PQ
                  : c.color.gamma == MP_CSP_TRC_HLG ? V7_NATIVE_HLG : V7_NATIVE_SDR;
    out->bt2020 = c.color.primaries == MP_CSP_PRIM_BT_2020;
    /* NATIVE5: every primaries mpv knows, as its own chromaticities (NATIVE4 drew all but BT.2020 as BT.709) */
    const struct mp_csp_primaries pr = mp_get_csp_primaries(c.color.primaries);
    const struct mp_csp_col_xy xy[4] = {pr.red, pr.green, pr.blue, pr.white};
    for (int i = 0; i < 4; i++) {
        out->primaries[2 * i] = xy[i].x;
        out->primaries[2 * i + 1] = xy[i].y;
    }
    /* without metadata mpv says the most PQ can carry (10000 nit): that is "not known" */
    const double peak = c.color.sig_peak * MP_REF_WHITE;
    out->peak_nits = peak > 0 && peak < 9999 ? peak : 0;
}

static void v7_text(struct v7_priv *p, double pts, struct v7_native_picture *out)
{
    if (!p->osd || p->osd_res.w < 1 || p->osd_res.h < 1)
        return;
    struct sub_bitmap_list *list = osd_render(p->osd, p->osd_res, pts, 0, mp_draw_sub_formats);
    struct mp_rect act = {0}, mod = {0};
    int num_act = 0, num_mod = 0;
    /* also without any: the cache has to see that the last ones are gone */
    struct mp_image *image = mp_draw_sub_overlay(p->text, list, &act, 1, &num_act, &mod, 1, &num_mod);
    talloc_free(list);
    if (num_mod > 0)
        p->text_serial++;
    if (!image || num_act < 1 || act.x1 <= act.x0 || act.y1 <= act.y0)
        return;
    out->text = (const uint32_t *) (image->planes[0] + act.y0 * (ptrdiff_t) image->stride[0]) + act.x0;
    out->text_stride = image->stride[0];
    out->text_x = act.x0;
    out->text_y = act.y0;
    out->text_w = act.x1 - act.x0;
    out->text_h = act.y1 - act.y0;
    out->text_serial = p->text_serial;
}

static int v7_render(struct render_backend *ctx, mpv_render_param *params,
                     struct vo_frame *frame)
{
    struct v7_priv *p = ctx->priv;
    struct v7_native_picture *out = get_mpv_render_param(params, MPV_RENDER_PARAM_SW_POINTER, NULL);
    if (!out)
        return MPV_ERROR_INVALID_PARAMETER;
    memset(out, 0, sizeof(*out));

    struct mp_image *image = frame->current;
    if (!image) {
        p->held_id = 0;   /* (the ones held may still be read: they go as the next ones come) */
        return 0;
    }
    if (!p->held[0] || p->held_id != frame->frame_id || p->held[0]->planes[0] != image->planes[0]) {
        struct mp_image *next = mp_image_new_ref(image);
        if (!next)
            return MPV_ERROR_NOMEM;
        talloc_free(p->held[V7_HELD - 1]);
        for (int n = V7_HELD - 1; n > 0; n--)
            p->held[n] = p->held[n - 1];
        p->held[0] = next;
        p->held_id = frame->frame_id;
        p->serial++;
    }
    image = p->held[0];

    const int format = v7_format(image->imgfmt);
    struct mp_rect src = p->src, dst = p->dst;
    src.x0 = MPCLAMP(src.x0, 0, image->w);
    src.y0 = MPCLAMP(src.y0, 0, image->h);
    src.x1 = MPCLAMP(src.x1, src.x0, image->w);
    src.y1 = MPCLAMP(src.y1, src.y0, image->h);
    src.x0 &= ~1;   /* 4:2:0 */
    src.y0 &= ~1;
    if (format < 0 || src.x1 - src.x0 < 2 || src.y1 - src.y0 < 2 || dst.x1 <= dst.x0 || dst.y1 <= dst.y0 ||
        dst.x0 < 0 || dst.y0 < 0)
        return MPV_ERROR_UNSUPPORTED;
    const bool wide = format == V7_NATIVE_YUV420P10 || format == V7_NATIVE_P010;
    const bool pairs = format == V7_NATIVE_NV12 || format == V7_NATIVE_P010;
    out->valid = 1;
    out->format = format;
    for (int n = 0; n < (pairs ? 2 : 3); n++) {
        const int x = n == 0 ? src.x0 : pairs ? src.x0 : src.x0 / 2, y = n == 0 ? src.y0 : src.y0 / 2;
        if (!image->planes[n] || image->stride[n] <= 0)
            return MPV_ERROR_UNSUPPORTED;
        out->plane[n] = image->planes[n] + y * (ptrdiff_t) image->stride[n] + x * (wide ? 2 : 1);
        out->stride[n] = image->stride[n];
    }
    out->width = src.x1 - src.x0;
    out->height = src.y1 - src.y0;
    out->x = dst.x0;
    out->y = dst.y0;
    out->w = dst.x1 - dst.x0;
    out->h = dst.y1 - dst.y0;
    out->source_width = image->w;
    out->source_height = image->h;
    out->serial = p->serial;
    v7_describe(out, &image->params);
    v7_text(p, image->pts, out);
    return 0;
}

static void v7_destroy(struct render_backend *ctx)
{
    struct v7_priv *p = ctx->priv;
    for (int n = 0; p && n < V7_HELD; n++)
        TA_FREEP(&p->held[n]);   /* the rest goes with priv */
}

static const struct render_backend_fns render_backend_v7 = {
    .init = v7_init,
    .check_format = v7_check_format,
    .set_parameter = v7_set_parameter,
    .reconfig = v7_reconfig,
    .reset = v7_reset,
    .update_external = v7_update_external,
    .resize = v7_resize,
    .get_target_size = v7_get_target_size,
    .render = v7_render,
    .destroy = v7_destroy,
};

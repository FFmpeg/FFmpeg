/*
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include <stdbool.h>

#include "libswscale/format.h"
#include "libswscale/lut3d.h"
#include "libswscale/ops.h"
#include "libswscale/swscale.h"
#include "libswscale/swscale_internal.h"

#include "libavutil/error.h"
#include "libavutil/macros.h"
#include "libavutil/pixdesc.h"
#include "libavutil/pixfmt.h"
#include "libavutil/refstruct.h"

#define DUMMY_SIZE 16

typedef enum SwsEnumFlags {
    /* Extra sizes to check */
    ENUM_SCALE_NONE     = 1 << 0, /* normal resolution */
    ENUM_SCALE_VERT     = 1 << 1, /* vertically scaled */
    ENUM_SCALE_HORZ     = 1 << 2, /* horizontally scaled */
    ENUM_SCALE_BOTH     = ENUM_SCALE_VERT | ENUM_SCALE_HORZ,
    ENUM_SCALE_ALL      = ENUM_SCALE_NONE | ENUM_SCALE_BOTH,

    /* Colorspace metadata to vary */
    ENUM_COLOR_RANGE    = 1 << 3, /* enum AVColorRange */
    ENUM_COLOR_SPACE    = 1 << 4, /* enum AVColorSpace */
    ENUM_COLOR_ALL      = ENUM_COLOR_RANGE | ENUM_COLOR_SPACE,

    /* Extra options to vary */
    ENUM_LUT3D          = 1 << 5, /* also with static and dynamic 3DLUTs */
    ENUM_ROUNDING       = 1 << 6, /* with and without SWS_ACCURATE_RND */
    ENUM_DITHER         = 1 << 7, /* with every SwsDither */
    ENUM_SCALER         = 1 << 8, /* with every SwsScaler */
} SwsEnumFlags;

struct EnumFmtPriv {
    SwsContext *ctx;
    const SwsLut3D *lut3d;
    SwsEnumFlags flags;
    int (*cb)(SwsContext *ctx, void *opaque, int threadnr, SwsOpList *ops);
    void *opaque;

    /* for slice threading */
    const enum AVPixelFormat *srcs, *dsts;
    int nb_src, nb_dst;
};

static int enum_ops_size(const struct EnumFmtPriv *s, int threadnr,
                         SwsFormat src, SwsFormat dst)
{
    int ret = 0;
    SwsOpList *ops = NULL;
    bool incomplete = ff_infer_colors(&src.color, &dst.color);
    src.width = src.height = DUMMY_SIZE;

    static const struct {
        SwsEnumFlags flags;
        int width, height;
    } dst_sizes[] = {
        { ENUM_SCALE_NONE, DUMMY_SIZE,     DUMMY_SIZE     },
        { ENUM_SCALE_VERT, DUMMY_SIZE,     DUMMY_SIZE * 2 },
        { ENUM_SCALE_HORZ, DUMMY_SIZE * 2, DUMMY_SIZE     },
        { ENUM_SCALE_BOTH, DUMMY_SIZE * 2, DUMMY_SIZE * 2 },
    };

    SwsEnumFlags flags = s->flags & ENUM_SCALE_ALL;
    if (!flags)
        flags = ENUM_SCALE_NONE;

    for (int i = 0; i < FF_ARRAY_ELEMS(dst_sizes); i++) {
        if (~flags & dst_sizes[i].flags)
            continue;
        dst.width  = dst_sizes[i].width;
        dst.height = dst_sizes[i].height;

        ret = ff_sws_op_list_generate(s->ctx, &src, &dst, s->lut3d, &ops, &incomplete);
        if (ret == AVERROR(ENOTSUP))
            return 0; /* silently skip unsupported formats */
        else if (ret < 0)
            return ret;

        ret = ff_sws_op_list_optimize(ops);
        if (ret < 0)
            goto fail;

        ret = s->cb(s->ctx, s->opaque, threadnr, ops);
        if (ret < 0)
            goto fail;

        ff_sws_op_list_free(&ops);
    }

fail:
    ff_sws_op_list_free(&ops);
    return ret;
}

static bool fmt_is_yuv(const SwsFormat *fmt)
{
    return fmt->csp != AVCOL_SPC_RGB && fmt->desc->nb_components >= 3 &&
           !(fmt->desc->flags & AV_PIX_FMT_FLAG_XYZ);
}

static bool fmt_has_range(const SwsFormat *fmt)
{
    return fmt_is_yuv(fmt) && !(fmt->desc->flags & AV_PIX_FMT_FLAG_FLOAT);
}

static int enum_ops_range(const struct EnumFmtPriv *s, int threadnr,
                          SwsFormat src, SwsFormat dst)
{
    const bool enum_range = s->flags & ENUM_COLOR_RANGE;
    const bool enum_src   = enum_range && fmt_has_range(&src);
    const bool enum_dst   = enum_range && fmt_has_range(&dst);

    for (int src_r = 0; src_r < 1 + enum_src; src_r++) {
        for (int dst_r = 0; dst_r < 1 + enum_dst; dst_r++) {
            if (enum_src)
                src.range = src_r ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
            if (enum_dst)
                dst.range = dst_r ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
            int ret = enum_ops_size(s, threadnr, src, dst);
            if (ret < 0)
                return ret;
        }
    }

    return 0;
}

static int enum_ops_space(const struct EnumFmtPriv *s, int threadnr,
                          SwsFormat src, SwsFormat dst)
{
    int ret = enum_ops_range(s, threadnr, src, dst);
    if (ret || !(s->flags & ENUM_COLOR_SPACE))
        return ret;

    const bool src_yuv = fmt_is_yuv(&src);
    const bool dst_yuv = fmt_is_yuv(&dst);
    SwsFormat src_c = src, dst_c = dst;

    /**
     * This only checks each src and dst colorspace pair independently,
     * rather than testing every possible cross combination. However,
     * this results in the exact same set of uops being generated.
     */
    for (enum AVColorSpace csp = 0; csp < AVCOL_SPC_NB; csp++) {
        if (csp == AVCOL_SPC_UNSPECIFIED)
            continue;

        const bool src_ok = src_yuv && sws_test_colorspace(csp, 0);
        const bool dst_ok = dst_yuv && sws_test_colorspace(csp, 1);
        src_c.csp = dst_c.csp = csp;

        if (src_ok)
            ret = enum_ops_range(s, threadnr, src_c, dst);
        if (!ret && dst_ok)
            ret = enum_ops_range(s, threadnr, src, dst_c);
        if (!ret && src_ok && dst_ok)
            ret = enum_ops_range(s, threadnr, src_c, dst_c);
        if (ret)
            return ret;
    }

    return 0;
}

static int enum_ops_fmt(const struct EnumFmtPriv *s, int threadnr,
                        enum AVPixelFormat src_fmt,
                        enum AVPixelFormat dst_fmt)
{
    SwsFormat src, dst;
    ff_fmt_from_pixfmt(src_fmt, &src);
    ff_fmt_from_pixfmt(dst_fmt, &dst);
    return enum_ops_space(s, threadnr, src, dst);
}

static int enum_fmt_slice(void *priv, int jobnr, int threadnr, int nb_jobs,
                          int nb_threads)
{
    const struct EnumFmtPriv *s = priv;
    const int src_idx = jobnr / s->nb_dst;
    const int dst_idx = jobnr % s->nb_dst;
    return enum_ops_fmt(s, threadnr, s->srcs[src_idx], s->dsts[dst_idx]);
}

static int enum_fmt_pairs(struct EnumFmtPriv *s)
{
    const int nb_jobs = s->nb_src * s->nb_dst;
    assert(nb_jobs > 0);
    return ff_sws_thread_exec(s, enum_fmt_slice, s->ctx->threads, nb_jobs);
}

static int enum_lut3d(struct EnumFmtPriv *s)
{
    int ret = enum_fmt_pairs(s);
    if (ret < 0 || !(s->flags & ENUM_LUT3D))
        return ret;

    /* Dummy 3DLUT, to force generation of 3DLUT ops */
    SwsLut3D *lut3d = ff_sws_lut3d_alloc();
    if (!lut3d)
        return AVERROR(ENOMEM);

    s->lut3d = lut3d;
    for (int dynamic = 0; dynamic < 2 && ret >= 0; dynamic++) {
        lut3d->dynamic = dynamic;
        ret = enum_fmt_pairs(s);
    }

    s->lut3d = NULL;
    av_refstruct_unref(&lut3d);
    return ret;
}

static int enum_rounding(struct EnumFmtPriv *s)
{
    int ret = 0;
    if (!(s->flags & ENUM_ROUNDING))
        return enum_lut3d(s);

    const SwsFlags flags = s->ctx->flags;
    for (int i = 0; i < 2; i++) {
        s->ctx->flags = i ? (flags |  SWS_ACCURATE_RND)
                          : (flags & ~SWS_ACCURATE_RND);
        ret = enum_lut3d(s);
        if (ret < 0)
            break;
    }

    s->ctx->flags = flags;
    return ret;
}

static int enum_dither(struct EnumFmtPriv *s)
{
    int ret = 0;
    if (!(s->flags & ENUM_DITHER))
        return enum_rounding(s);

    const SwsDither dither = s->ctx->dither;
    for (SwsDither d = 0; d < SWS_DITHER_NB; d++) {
        if (d == SWS_DITHER_AUTO)
            continue;
        s->ctx->dither = d;
        ret = enum_rounding(s);
        if (ret < 0)
            break;
    }

    s->ctx->dither = dither;
    return ret;
}

static int enum_scaler(struct EnumFmtPriv *s)
{
    int ret = 0;
    if (!(s->flags & ENUM_SCALER))
        return enum_dither(s);

    const SwsScaler scaler = s->ctx->scaler;
    for (SwsScaler sc = SWS_SCALE_AUTO + 1; sc < SWS_SCALE_NB; sc++) {
        s->ctx->scaler = sc;
        ret = enum_dither(s);
        if (ret < 0)
            break;
    }

    s->ctx->scaler = scaler;
    return ret;
}

static int count_pix_fmts(const enum AVPixelFormat *fmts)
{
    int count = 0;
    while (fmts[count] != AV_PIX_FMT_NONE)
        count++;
    return count;
}

/**
 * Helper function to enumerate over all possible (optimized) operation lists,
 * under the current set of options in `ctx`, and run the given callback on
 * each list.
 *
 * @note `ctx` may be temporarily mutated depending on ENUM_* flags.
 *
 * @param src_fmts List of src formats, terminated by AV_PIX_FMT_NONE, or NULL
 * @param dst_fmts List of dst formats, terminated by AV_PIX_FMT_NONE, or NULL
 * @param flags Set of SwsEnumFlags
 * @param cb Callback to run on each op list. If ctx->threads != 1, this may be
 *           called from multiple threads.
 * @return 0 on success, the return value if cb() < 0, or a negative error code
 *
 * @note `ops` belongs to sws_enum_op_lists(), but may be mutated by `cb`.
 */
static inline
int ff_sws_enum_op_lists(SwsContext *ctx, void *opaque,
                         const enum AVPixelFormat *src_fmts,
                         const enum AVPixelFormat *dst_fmts, SwsEnumFlags flags,
                         int (*cb)(SwsContext *ctx, void *opaque, int threadnr,
                                   SwsOpList *ops))
{
    enum AVPixelFormat all_fmts[AV_PIX_FMT_NB];
    int nb_fmts = 0;

    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_next(NULL);
    while (desc && (!src_fmts || !dst_fmts)) {
        assert(nb_fmts < FF_ARRAY_ELEMS(all_fmts));
        all_fmts[nb_fmts++] = av_pix_fmt_desc_get_id(desc);
        desc = av_pix_fmt_desc_next(desc);
    }

    struct EnumFmtPriv s = {
        .ctx    = ctx,
        .cb     = cb,
        .opaque = opaque,
        .flags  = flags,
        .srcs   = src_fmts ? src_fmts : all_fmts,
        .dsts   = dst_fmts ? dst_fmts : all_fmts,
        .nb_src = src_fmts ? count_pix_fmts(src_fmts) : nb_fmts,
        .nb_dst = dst_fmts ? count_pix_fmts(dst_fmts) : nb_fmts,
    };

    if (!s.nb_src || !s.nb_dst)
        return 0;

    return enum_scaler(&s);
}

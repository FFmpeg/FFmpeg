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
#include "libswscale/ops.h"
#include "libswscale/swscale.h"
#include "libswscale/swscale_internal.h"

#include "libavutil/error.h"
#include "libavutil/macros.h"
#include "libavutil/pixdesc.h"
#include "libavutil/pixfmt.h"

#define DUMMY_SIZE 16

typedef enum SwsEnumFlags {
    /* Extra sizes to check */
    ENUM_SCALE_NONE     = 1 << 0, /* normal resolution */
    ENUM_SCALE_VERT     = 1 << 1, /* vertically scaled */
    ENUM_SCALE_HORZ     = 1 << 2, /* horizontally scaled */
    ENUM_SCALE_BOTH     = ENUM_SCALE_VERT | ENUM_SCALE_HORZ,
    ENUM_SCALE_ALL      = ENUM_SCALE_NONE | ENUM_SCALE_BOTH,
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

static int enum_ops_fmt(const struct EnumFmtPriv *s, int threadnr,
                        enum AVPixelFormat src_fmt,
                        enum AVPixelFormat dst_fmt)
{
    int ret = 0;
    SwsOpList *ops = NULL;
    SwsFormat src, dst;
    ff_fmt_from_pixfmt(src_fmt, &src);
    ff_fmt_from_pixfmt(dst_fmt, &dst);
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

static int enum_fmt_slice(void *priv, int jobnr, int threadnr, int nb_jobs,
                          int nb_threads)
{
    const struct EnumFmtPriv *s = priv;
    const int src_idx = jobnr / s->nb_dst;
    const int dst_idx = jobnr % s->nb_dst;
    return enum_ops_fmt(s, threadnr, s->srcs[src_idx], s->dsts[dst_idx]);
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
int ff_sws_enum_op_lists(SwsContext *ctx, void *opaque, const SwsLut3D *lut3d,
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
        .lut3d  = lut3d,
        .flags  = flags,
        .srcs   = src_fmts ? src_fmts : all_fmts,
        .dsts   = dst_fmts ? dst_fmts : all_fmts,
        .nb_src = src_fmts ? count_pix_fmts(src_fmts) : nb_fmts,
        .nb_dst = dst_fmts ? count_pix_fmts(dst_fmts) : nb_fmts,
    };

    const int nb_jobs = s.nb_src * s.nb_dst;
    if (!nb_jobs)
        return 0;

    return ff_sws_thread_exec(&s, enum_fmt_slice, ctx->threads, nb_jobs);
}

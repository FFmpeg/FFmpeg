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

#include <stdio.h>
#include <string.h>

#include "libavutil/dict.h"
#include "libavutil/error.h"
#include "libavutil/frame.h"
#include "libavutil/pixdesc.h"
#include "libavutil/pixfmt.h"
#include "libavutil/video_hint.h"
#include "libavfilter/avfilter.h"
#include "libavfilter/buffersink.h"
#include "libavfilter/buffersrc.h"

#define W 16
#define H 16

/* Outputs are centered on inputs 2 to 7 and only output 5 is filtered. Its
 * median (10) differs from input 5 (100), so the unchanged hint of input 6
 * is stale for output 6. Output 2 follows a dropped input, so its hint is
 * stale too. */
#define GRAPH "buffer@in=video_size=16x16:pix_fmt=gray:time_base=1/10:pixel_aspect=1/1," \
              "tmedian=radius=2:enable='between(t,0.45,0.55)',buffersink@out"

static const uint8_t luma[] = { 10, 10, 10, 10, 10, 100, 100, 10, 10, 10 };

static int send_frame(AVFilterContext *src, int i)
{
    AVFrame *frame = av_frame_alloc();
    AVVideoHint *hint;
    AVVideoRect *rect;
    char n[8];
    int ret = AVERROR(ENOMEM);

    if (!frame)
        return ret;
    frame->format          = AV_PIX_FMT_GRAY8;
    frame->width           = W;
    frame->height          = H;
    frame->pts             = i;
    frame->duration        = 1;
    frame->color_primaries = AVCOL_PRI_BT709;
    ret = av_frame_get_buffer(frame, 0);
    if (ret < 0)
        goto end;
    for (int y = 0; y < H; y++)
        memset(frame->data[0] + y * frame->linesize[0], luma[i], W);

    snprintf(n, sizeof(n), "%d", i);
    ret = av_dict_set(&frame->metadata, "n", n, 0);
    if (ret < 0)
        goto end;

    /* The whole picture is either unchanged from the previous input or not. */
    ret  = AVERROR(ENOMEM);
    hint = av_video_hint_create_side_data(frame, 1);
    if (!hint)
        goto end;
    hint->type = i && luma[i] == luma[i - 1] ? AV_VIDEO_HINT_TYPE_CONSTANT
                                             : AV_VIDEO_HINT_TYPE_CHANGED;
    rect = av_video_hint_get_rect(hint, 0);
    *rect = (AVVideoRect){ 0, 0, W, H };

    ret = av_buffersrc_add_frame(src, frame);
end:
    av_frame_free(&frame);
    return ret;
}

static int drain(AVFilterContext *sink, AVFrame *frame)
{
    int ret;

    while ((ret = av_buffersink_get_frame(sink, frame)) >= 0) {
        const AVFrameSideData *sd = av_frame_get_side_data(frame, AV_FRAME_DATA_VIDEO_HINT);
        const AVDictionaryEntry *n = av_dict_get(frame->metadata, "n", NULL, 0);
        const char *primaries = av_color_primaries_name(frame->color_primaries);
        const char *hint = "none";

        if (sd)
            hint = ((const AVVideoHint *)sd->data)->type == AV_VIDEO_HINT_TYPE_CONSTANT ?
                   "unchanged" : "changed";
        printf("pts:%d duration:%d n:%s primaries:%s luma:%d hint:%s\n",
               (int)frame->pts, (int)frame->duration, n ? n->value : "none",
               primaries ? primaries : "none", frame->data[0][0], hint);
        av_frame_unref(frame);
    }
    return ret == AVERROR(EAGAIN) || ret == AVERROR_EOF ? 0 : ret;
}

int main(void)
{
    AVFilterGraph *graph = avfilter_graph_alloc();
    AVFrame *frame = av_frame_alloc();
    AVFilterContext *src, *sink;
    int ret = AVERROR(ENOMEM);

    if (!graph || !frame)
        goto end;
    graph->nb_threads = 1;
    ret = avfilter_graph_parse_ptr(graph, GRAPH, NULL, NULL, NULL);
    if (ret < 0 || (ret = avfilter_graph_config(graph, NULL)) < 0)
        goto end;
    src  = avfilter_graph_get_filter(graph, "buffer@in");
    sink = avfilter_graph_get_filter(graph, "buffersink@out");

    for (int i = 0; i < (int)sizeof(luma); i++)
        if ((ret = send_frame(src, i)) < 0 || (ret = drain(sink, frame)) < 0)
            goto end;
    if ((ret = av_buffersrc_add_frame(src, NULL)) < 0)
        goto end;
    ret = drain(sink, frame);

end:
    av_frame_free(&frame);
    avfilter_graph_free(&graph);
    if (ret < 0) {
        fprintf(stderr, "%s\n", av_err2str(ret));
        return 1;
    }
    return 0;
}

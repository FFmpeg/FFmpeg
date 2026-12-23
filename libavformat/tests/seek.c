/*
 * Copyright (c) 2003 Fabrice Bellard
 * Copyright (c) 2007 Michael Niedermayer
 *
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

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "libavutil/common.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mathematics.h"
#include "libavutil/mem.h"

#include "libavformat/avformat.h"

static char buffer[20];

static const char *ret_str(int v)
{
    switch (v) {
    case AVERROR_EOF:     return "-EOF";
    case AVERROR(EIO):    return "-EIO";
    case AVERROR(ENOMEM): return "-ENOMEM";
    case AVERROR(EINVAL): return "-EINVAL";
    case AVERROR(ERANGE): return "-ERANGE";
    default:
        snprintf(buffer, sizeof(buffer), "%2d", v);
        return buffer;
    }
}

static int check_index_allocation(const char *filename, int count)
{
    AVFormatContext *ic = NULL;
    int entries, ret;

    if (count <= 0 || count > INT_MAX / sizeof(AVIndexEntry))
        return 1;

    /* Allow exactly the index allocation, then fall one byte short. */
    av_max_alloc(count * sizeof(AVIndexEntry));
    ret = avformat_open_input(&ic, filename, NULL, NULL);
    av_max_alloc(INT_MAX);
    entries = ret >= 0 && ic->nb_streams == 1 ?
              avformat_index_get_entries_count(ic->streams[0]) : 0;
    avformat_close_input(&ic);
    if (entries != count) {
        fprintf(stderr, "Expected %d index entries, got %d (open returned %s)\n",
                count, entries, ret_str(ret));
        return 1;
    }

    av_max_alloc(count * sizeof(AVIndexEntry) - 1);
    ret = avformat_open_input(&ic, filename, NULL, NULL);
    av_max_alloc(INT_MAX);
    avformat_close_input(&ic);
    if (ret != AVERROR(ENOMEM)) {
        fprintf(stderr, "Expected -ENOMEM opening %s, got %s\n", filename, ret_str(ret));
        return 1;
    }
    return 0;
}

static void ts_str(char buffer[60], int64_t ts, AVRational base)
{
    if (ts == AV_NOPTS_VALUE) {
        strcpy(buffer, " NOPTS   ");
        return;
    }
    ts= av_rescale_q(ts, base, (AVRational){1, 1000000});
    snprintf(buffer, 60, "%c%"PRId64".%06"PRId64"", ts<0 ? '-' : ' ', FFABS(ts)/1000000, FFABS(ts)%1000000);
}

int main(int argc, char **argv)
{
    const char *filename;
    AVFormatContext *ic;
    int i, ret, stream_id;
    int j;
    int64_t timestamp;
    AVDictionary *format_opts = NULL;
    int64_t seekfirst = 0;
    int has_seekfirst = 0;
    int64_t seekfirst_min = INT64_MIN;
    int64_t seekfirst_max = INT64_MAX;
    int has_seekfirst_min = 0, has_seekfirst_max = 0;
    int firstback=0;
    int frame_count = 1;
    int duration = 4;
    int seekfirst_stream = -1;
    int read_first = 0;
    int seek_frame = 0, seek_byte = 0;
    int find_stream_info = 1;
    int64_t preseek = 0;
    int has_preseek = 0;
    int seek_preroll = -1;

    if (argc == 4 && !strcmp(argv[1], "-check-index-allocation"))
        return check_index_allocation(argv[3], atoi(argv[2]));

    ic = avformat_alloc_context();
    for(i=2; i<argc; i+=2){
        if (i + 1 == argc) {
            argc = 1;
            break;
        }
        if       (!strcmp(argv[i], "-seekforw")){
            seekfirst = strtoll(argv[i+1], NULL, 10);
            has_seekfirst = 1;
        } else if(!strcmp(argv[i], "-seekback")){
            seekfirst = strtoll(argv[i+1], NULL, 10);
            has_seekfirst = 1;
            firstback = 1;
        } else if(!strcmp(argv[i], "-seekmin")){
            seekfirst_min = strtoll(argv[i+1], NULL, 10);
            has_seekfirst_min = 1;
        } else if(!strcmp(argv[i], "-seekmax")){
            seekfirst_max = strtoll(argv[i+1], NULL, 10);
            has_seekfirst_max = 1;
        } else if(!strcmp(argv[i], "-stream_id")){
            seekfirst_stream = atoi(argv[i+1]);
        } else if(!strcmp(argv[i], "-find_stream_info")){
            find_stream_info = atoi(argv[i+1]);
        } else if(!strcmp(argv[i], "-preseek")){
            preseek = strtoll(argv[i+1], NULL, 10);
            has_preseek = 1;
        } else if(!strcmp(argv[i], "-seek_preroll")){
            seek_preroll = atoi(argv[i+1]);
        } else if(!strcmp(argv[i], "-readfirst")){
            read_first = atoi(argv[i+1]);
        } else if(!strcmp(argv[i], "-seekframe")){
            seek_frame = atoi(argv[i+1]);
        } else if(!strcmp(argv[i], "-seekbyte")){
            seek_byte = atoi(argv[i+1]) ? AVSEEK_FLAG_BYTE : 0;
        } else if(!strcmp(argv[i], "-frames")){
            frame_count = atoi(argv[i+1]);
        } else if(!strcmp(argv[i], "-duration")){
            duration = atoi(argv[i+1]);
        } else if(!strcmp(argv[i], "-fastseek")) {
            if (atoi(argv[i+1])) {
                ic->flags |= AVFMT_FLAG_FAST_SEEK;
            }
        } else if(argv[i][0] == '-' && argv[i+1]) {
            av_dict_set(&format_opts, argv[i] + 1, argv[i+1], 0);
        } else {
            argc = 1;
        }
    }

    av_dict_set(&format_opts, "ch_layout", "mono", 0);
    av_dict_set(&format_opts, "sample_rate", "22050", 0);

    if (argc < 2) {
        printf("usage: %s input_file\n"
               "\n", argv[0]);
        return 1;
    }

    filename = argv[1];

    ret = avformat_open_input(&ic, filename, NULL, &format_opts);
    av_dict_free(&format_opts);
    if (ret < 0) {
        fprintf(stderr, "cannot open %s\n", filename);
        return 1;
    }

    if (find_stream_info) {
        ret = avformat_find_stream_info(ic, NULL);
        if (ret < 0) {
            fprintf(stderr, "%s: could not find codec parameters\n", filename);
            avformat_close_input(&ic);
            return 1;
        }
    }

    for (i = 0; seek_preroll >= 0 && i < ic->nb_streams; i++)
        if (ic->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
            ic->streams[i]->codecpar->seek_preroll = seek_preroll;

    // A seek on the default stream before the packets of -readfirst.
    if (has_preseek) {
        ret = avformat_seek_file(ic, -1, INT64_MIN, preseek, INT64_MAX, 0);
        if (ret < 0) {
            printf("ret:%-10s preseek\n", ret_str(ret));
            avformat_close_input(&ic);
            return 0;
        }
    }

    for (j = 0; j < read_first; j++) {
        AVPacket pkt = { 0 };

        if (av_read_frame(ic, &pkt) < 0)
            break;
        av_packet_unref(&pkt);
    }

    if (has_seekfirst) {
        int64_t min_ts = has_seekfirst_min || firstback ? seekfirst_min : seekfirst;
        int64_t max_ts = has_seekfirst_max || !firstback ? seekfirst_max : seekfirst;
        if (seek_frame)
            ret = av_seek_frame(ic, seekfirst_stream, seekfirst,
                                (firstback ? AVSEEK_FLAG_BACKWARD : 0) |
                                seek_byte);
        else
            ret = avformat_seek_file(ic, seekfirst_stream, min_ts, seekfirst,
                                     max_ts, seek_byte);
        // Read on after a failed seek: the packets show where it resumes.
        if (ret < 0)
            printf("ret:%-10s first seek\n", ret_str(ret));
        ret = 0;
    }
    for(i=0; ; i++){
        AVPacket pkt = { 0 };
        AVStream *av_uninit(st);
        char ts_buf[60];

        if(ret>=0){
            for(j=0; j<frame_count; j++) {
            ret= av_read_frame(ic, &pkt);
            if(ret>=0){
                char dts_buf[60];
                size_t skip_size;
                const uint8_t *skip;
                st= ic->streams[pkt.stream_index];
                ts_str(dts_buf, pkt.dts, st->time_base);
                ts_str(ts_buf,  pkt.pts, st->time_base);
                printf("ret:%-10s st:%2d flags:%d dts:%s pts:%s pos:%7" PRId64 " size:%6d", ret_str(ret), pkt.stream_index, pkt.flags, dts_buf, ts_buf, pkt.pos, pkt.size);
                skip = av_packet_get_side_data(&pkt, AV_PKT_DATA_SKIP_SAMPLES, &skip_size);
                if (skip && skip_size >= 8)
                    printf(" skip:%"PRIu32" discard:%"PRIu32, AV_RL32(skip), AV_RL32(skip + 4));
                av_packet_unref(&pkt);
            } else
                printf("ret:%s", ret_str(ret)); // necessary to avoid trailing whitespace
            printf("\n");
            }
        }

        // A zero duration tests only the initial seek.
        if (!duration || i > 25)
            break;

        stream_id= (i>>1)%(ic->nb_streams+1) - 1;
        timestamp= (i*19362894167LL) % (duration*AV_TIME_BASE) - AV_TIME_BASE;
        if(stream_id>=0){
            st= ic->streams[stream_id];
            timestamp= av_rescale_q(timestamp, AV_TIME_BASE_Q, st->time_base);
        }
        //FIXME fully test the new seek API
        if(i&1) ret = avformat_seek_file(ic, stream_id, INT64_MIN, timestamp, timestamp, 0);
        else    ret = avformat_seek_file(ic, stream_id, timestamp, timestamp, INT64_MAX, 0);
        ts_str(ts_buf, timestamp, stream_id < 0 ? AV_TIME_BASE_Q : st->time_base);
        printf("ret:%-10s st:%2d flags:%d  ts:%s\n", ret_str(ret), stream_id, i&1, ts_buf);
    }

    avformat_close_input(&ic);

    return 0;
}

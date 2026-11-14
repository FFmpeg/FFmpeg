/*
 * Block rules shared by the DSS and DS2 demuxers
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

#ifndef AVFORMAT_DSS_BLOCK_H
#define AVFORMAT_DSS_BLOCK_H

#include <stdint.h>

#include "libavutil/error.h"
#include "libavutil/macros.h"

#include "avio.h"

#define DSS_ACODEC_DSS_SP             0x0    /* SP mode */
#define DSS_ACODEC_DSS_SP_VR          0x1    /* SP mode, variable rate */
#define DSS_ACODEC_G723_1             0x2    /* LP mode */
#define DSS_ACODEC_G723_1_ALT         0x4    /* LP mode */
#define DSS_ACODEC_QP                 0x6    /* QP mode */
#define DSS_ACODEC_QP7                0x7    /* QP mode with noise frames */

#define DSS_BLOCK_SIZE                512
#define DSS_AUDIO_BLOCK_HEADER_SIZE   6
#define DSS_FORMAT_SCAN_BLOCKS        64
#define DSS_BLOCK_MAX_FRAMES          13

/* Frames that start in an audio block: byte 2, or byte 5 when byte 2 is 0 or
 * 0xff, and none when that is 0xff. A recorder writes the second form where
 * it pauses or stops, and those frames are audio like any other. A block
 * that states more than 13 holds none, which drops the DS-2600's splice
 * blocks that state 19, except where the block's format counts, 0xff in
 * byte 3, and is variable rate SP, LP or QP7, whose frames can be short
 * enough for more to start in a block. */
static inline int dss_block_frames(const uint8_t *header)
{
    int n = header[2] && header[2] != 0xff ? header[2] : header[5];

    if (n == 0xff)
        return 0;
    if (n > DSS_BLOCK_MAX_FRAMES) {
        if (header[3] != 0xff)
            return 0;
        switch (header[4]) {
        case DSS_ACODEC_DSS_SP_VR: case DSS_ACODEC_G723_1:
        case DSS_ACODEC_G723_1_ALT: case DSS_ACODEC_QP7:
            break;
        default:
            return 0;
        }
    }
    return n;
}

static inline int dss_format_known(const uint8_t *header)
{
    if (header[3] != 0xff)
        return 0;
    switch (header[4]) {
    case DSS_ACODEC_DSS_SP: case DSS_ACODEC_DSS_SP_VR:
    case DSS_ACODEC_G723_1: case DSS_ACODEC_G723_1_ALT:
    case DSS_ACODEC_QP:     case DSS_ACODEC_QP7:
        return 1;
    }
    return 0;
}

/* Header size of a DS2 file from the first byte, in 512-byte blocks. Philips
 * SpeechExec writes 1 in the DS2 files it splits out of a recording, over the
 * usual 3 blocks; Olympus writes 1 over 1 block, followed by an audio block. */
static inline int dss_ds2_header_size(const uint8_t *buf, int size)
{
    if (buf[0] == 1 && (size < DSS_BLOCK_SIZE + 4 ||
                        buf[DSS_BLOCK_SIZE + 3] != 0xff))
        return 3 * DSS_BLOCK_SIZE;
    return buf[0] * DSS_BLOCK_SIZE;
}

/* Olympus software can leave a copy of the file header in the audio area */
static inline int dss_header_copy_blocks(const uint8_t *header)
{
    if ((header[1] == 'd' && header[2] == 's' &&
         (header[3] == 's' || header[3] == '2')) ||
        (header[1] == 'e' && header[2] == 'n' && header[3] == 'c'))
        return FFMAX(header[0], 1);
    return 0;
}

/* A seek callback can report an operational error without setting pb->error.
 * Some callbacks also reject positions at or past EOF. Preserve that case
 * when the input size establishes that there is no data at the target. */
static inline int dss_seek_to(AVIOContext *pb, int64_t pos)
{
    int64_t ret = avio_seek(pb, pos, SEEK_SET);
    int64_t size;

    if (ret >= 0)
        return 0;
    if (pb->error < 0)
        return pb->error;
    if (ret == AVERROR_EOF)
        return ret;
    size = avio_size(pb);
    if (size >= 0 && pos >= size)
        return AVERROR_EOF;
    return ret;
}

/* What ended a read before all its bytes: the error of the input, which
 * avio_read() keeps to itself when some bytes came first, or else the end of
 * the input. */
static inline int dss_read_error(AVIOContext *pb, int ret)
{
    if (ret < 0 && ret != AVERROR_EOF)
        return ret;
    if (pb->error < 0 && pb->error != AVERROR_EOF)
        return pb->error;
    return AVERROR_EOF;
}

#endif /* AVFORMAT_DSS_BLOCK_H */

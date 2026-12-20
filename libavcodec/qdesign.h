/*
 * QDesign audio configuration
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

#ifndef AVCODEC_QDESIGN_H
#define AVCODEC_QDESIGN_H

#include <limits.h>
#include <stdint.h>

#include "libavutil/intreadwrite.h"
#include "codec_id.h"

#define QDM2_FRAMES_PER_BLOCK 16
#define QDM2_MAX_FRAME_SIZE 512

typedef struct QDesignConfig {
    uint32_t channels;
    uint32_t sample_rate;
    uint32_t bit_rate;
    uint32_t group_size;
    uint32_t fft_size;
    uint32_t block_size;
    int frame_size;
} QDesignConfig;

static inline int ff_qdesign_read_config(QDesignConfig *config, enum AVCodecID id,
                                         const uint8_t *data)
{
    config->channels    = AV_RB32(data + 4);
    config->sample_rate = AV_RB32(data + 8);
    config->bit_rate    = AV_RB32(data + 12);
    config->group_size  = AV_RB32(data + 16);
    config->fft_size    = AV_RB32(data + 20);
    config->block_size  = AV_RB32(data + 24);

    if (!config->sample_rate || config->sample_rate > INT_MAX)
        return 0;
    if (id == AV_CODEC_ID_QDM2) {
        uint32_t frames = config->group_size / QDM2_FRAMES_PER_BLOCK;

        if (!frames || frames > QDM2_MAX_FRAME_SIZE)
            return 0;
        config->frame_size = frames * QDM2_FRAMES_PER_BLOCK;
    } else {
        config->frame_size = config->sample_rate >= 32000 ? 8192 :
                             config->sample_rate >= 16000 ? 4096 : 2048;
    }
    return 1;
}

static inline int ff_qdesign_read_extradata(QDesignConfig *config, enum AVCodecID id,
                                            const uint8_t *data, int size)
{
    const uint32_t format = id == AV_CODEC_ID_QDM2 ? MKBETAG('Q','D','M','2')
                                                  : MKBETAG('Q','D','M','C');

    /* A QDCA atom needs at least 8 bytes of header and 28 bytes of payload. */
    while (data && size >= 36) {
        const uint32_t type = AV_RB32(data + 4);
        uint64_t len = AV_RB32(data);
        unsigned header = 8;

        if (len == 1) {
            len = AV_RB64(data + 8);
            header = 16;
        }
        if (len < header || len > size)
            return 0;
        if (type == MKBETAG('Q','D','C','A'))
            return len >= header + 28 && ff_qdesign_read_config(config, id, data + header);

        if (type == format) {
            static const uint8_t entry_size[] = { 28, 44, 64 };
            unsigned version;

            if (len < header + 28)
                return 0;
            version = AV_RB16(data + header + 8);
            if (version >= FF_ARRAY_ELEMS(entry_size) || header + entry_size[version] > len)
                return 0;
            header += entry_size[version];
        } else if (type != MKBETAG('w','a','v','e')) {
            data += len;
            size -= len;
            continue;
        }
        data += header;
        size = len - header;
    }
    return 0;
}

#endif /* AVCODEC_QDESIGN_H */

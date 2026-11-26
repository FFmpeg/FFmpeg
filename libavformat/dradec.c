/*
 * Raw DRA demuxer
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

#include "libavcodec/dra.h"

#include "internal.h"
#include "mpegts.h"
#include "rawdec.h"

static int dra_probe(const AVProbeData *p)
{
    const int named_dra = av_match_ext(p->filename, "dra");
    DRAHeader h;
    int score = 0, second_header = 0;

    for (int i = 0; i <= p->buf_size - DRA_HEADER_SIZE; i++) {
        const uint8_t *start = p->buf + i;
        const uint8_t *buf = start;
        int size = p->buf_size - i;

        for (int frames = 1; ff_dra_read_header(buf, size, &h); frames++) {
            DRAPlusInfo aux;
            /* Several headers can share one TS payload, even at offset
             * zero. Measure their span through the last header byte. */
            int spans_payload = buf - start + DRA_HEADER_SIZE > TS_PAYLOAD_SIZE;
            int len, exact, confirmed;

            if (!i && frames == 2) {
                second_header = buf - start;
                if (spans_payload)
                    score = 3;
            }
            if (h.core_size > size)
                break;
            aux = ff_dra_read_aux(buf, size, &h);
            len = ff_dra_frame_size(buf, size, &h, &aux, 0);
            exact = len == size || (!h.aux_ch_layout && h.core_size == size);
            confirmed = spans_payload || (!i && (exact || p->buf_size <= TS_PAYLOAD_SIZE));

            if (frames >= 3 && confirmed)
                return AVPROBE_SCORE_EXTENSION + 1;
            if (!i) {
                if (exact && named_dra)
                    return AVPROBE_SCORE_EXTENSION;
                if (frames == 1)
                    score = exact ? 3 : 1;
                else if (confirmed)
                    score = AVPROBE_SCORE_EXTENSION / 4;
            } else if (named_dra && second_header && i > second_header &&
                       aux.last_block && len == size) {
                /* A TS slice can also start and end on DRA+ boundaries.
                 * A matching extension corroborates recovery across the gap. */
                score = FFMAX(score, 3);
            } else if (frames >= 3) {
                score = FFMAX(score, 1);
            }
            if (!len)
                break;
            buf  += len;
            size -= len;
        }
    }
    return score;
}

static int dra_read_header(AVFormatContext *s)
{
    int ret = ff_raw_audio_read_header(s);
    if (ret < 0)
        return ret;

    avpriv_set_pts_info(s->streams[0], 64, 1, DRA_TIME_BASE);
    return 0;
}

const FFInputFormat ff_dra_demuxer = {
    .p.name         = "dra",
    .p.long_name    = NULL_IF_CONFIG_SMALL("raw Dynamic Resolution Adaptation"),
    .p.flags        = AVFMT_GENERIC_INDEX,
    .p.extensions   = "dra",
    .p.priv_class   = &ff_raw_demuxer_class,
    .read_probe     = dra_probe,
    .read_header    = dra_read_header,
    .read_packet    = ff_raw_read_partial_packet,
    .raw_codec_id   = AV_CODEC_ID_DRA,
    .priv_data_size = sizeof(FFRawDemuxerContext),
};

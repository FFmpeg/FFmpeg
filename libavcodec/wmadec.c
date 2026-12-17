/*
 * WMA compatible decoder
 * Copyright (c) 2002 The FFmpeg Project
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

/**
 * @file
 * WMA compatible decoder.
 * This decoder handles Microsoft Windows Media Audio data, versions 1 & 2.
 * WMA v1 is identified by audio format 0x160 in Microsoft media files
 * (ASF/AVI/WAV). WMA v2 is identified by audio format 0x161.
 *
 * To use this decoder, a calling application must supply the extra data
 * bytes provided with the WMA data. These are the extra, codec-specific
 * bytes at the end of a WAVEFORMATEX data structure. Transmit these bytes
 * to the decoder using the extradata[_size] fields in AVCodecContext. There
 * should be 4 extra bytes for v1 data and 6 extra bytes for v2 data.
 */

#include "config_components.h"

#include "libavutil/attributes.h"
#include "libavutil/avassert.h"
#include "libavutil/ffmath.h"
#include "libavutil/intreadwrite.h"

#include "avcodec.h"
#include "codec_internal.h"
#include "decode.h"
#include "internal.h"
#include "wma.h"

#define EXPVLCBITS 8
#define EXPMAX     ((19 + EXPVLCBITS - 1) / EXPVLCBITS)

#define HGAINVLCBITS 9
#define HGAINMAX     ((13 + HGAINVLCBITS - 1) / HGAINVLCBITS)

static void wma_lsp_to_curve_init(WMACodecContext *s, int frame_len);

#ifdef TRACE
static void dump_floats(WMACodecContext *s, const char *name,
                        int prec, const float *tab, int n)
{
    int i;

    ff_tlog(s->avctx, "%s[%d]:\n", name, n);
    for (i = 0; i < n; i++) {
        if ((i & 7) == 0)
            ff_tlog(s->avctx, "%4d: ", i);
        ff_tlog(s->avctx, " %8.*f", prec, tab[i]);
        if ((i & 7) == 7)
            ff_tlog(s->avctx, "\n");
    }
    if ((i & 7) != 0)
        ff_tlog(s->avctx, "\n");
}
#endif /* TRACE */

static av_cold void flush(AVCodecContext *avctx);

static av_cold int wma_decode_init(AVCodecContext *avctx)
{
    WMACodecContext *s = avctx->priv_data;
    int i, flags2, ret;
    uint8_t *extradata;

    if (!avctx->block_align) {
        av_log(avctx, AV_LOG_ERROR, "block_align is not set\n");
        return AVERROR(EINVAL);
    }

    s->avctx = avctx;

    /* extract flag info */
    flags2    = 0;
    extradata = avctx->extradata;
    if (avctx->codec->id == AV_CODEC_ID_WMAV1 && avctx->extradata_size >= 4)
        flags2 = AV_RL16(extradata + 2);
    else if (avctx->codec->id == AV_CODEC_ID_WMAV2 && avctx->extradata_size >= 6)
        flags2 = AV_RL16(extradata + 4);

    s->use_exp_vlc            = flags2 & 0x0001;
    s->use_bit_reservoir      = flags2 & 0x0002;
    s->use_variable_block_len = flags2 & 0x0004;

    if (avctx->codec->id == AV_CODEC_ID_WMAV2 && avctx->extradata_size >= 8){
        if (AV_RL16(extradata+4)==0xd && s->use_variable_block_len){
            av_log(avctx, AV_LOG_WARNING, "Disabling use_variable_block_len, if this fails contact the ffmpeg developers and send us the file\n");
            s->use_variable_block_len= 0; // this fixes issue1503
        }
    }

    for (i=0; i<MAX_CHANNELS; i++)
        s->max_exponent[i] = 1.0;

    if ((ret = ff_wma_init(avctx, flags2)) < 0)
        return ret;

    /* init MDCT */
    for (i = 0; i < s->nb_block_sizes; i++) {
        float scale = 1.0 / 32768.0;
        ret = av_tx_init(&s->mdct_ctx[i], &s->mdct_fn[i], AV_TX_FLOAT_MDCT,
                         1, 1 << (s->frame_len_bits - i), &scale, AV_TX_FULL_IMDCT);
        if (ret < 0)
            return ret;
    }

    if (s->use_noise_coding) {
        ret = ff_vlc_init_from_lengths(&s->hgain_vlc, HGAINVLCBITS,
                                       FF_ARRAY_ELEMS(ff_wma_hgain_hufftab),
                                       &ff_wma_hgain_hufftab[0][1], 2,
                                       &ff_wma_hgain_hufftab[0][0], 2, 1,
                                       -18, 0, avctx);
        if (ret < 0)
            return ret;
    }

    if (s->use_exp_vlc) {
        // FIXME move out of context
        ret = vlc_init(&s->exp_vlc, EXPVLCBITS, sizeof(ff_aac_scalefactor_bits),
                       ff_aac_scalefactor_bits, 1, 1,
                       ff_aac_scalefactor_code, 4, 4, 0);
        if (ret < 0)
            return ret;
    } else
        wma_lsp_to_curve_init(s, s->frame_len);

    avctx->sample_fmt = AV_SAMPLE_FMT_FLTP;

    if (s->use_bit_reservoir) {
        s->pending_props = av_frame_alloc();
        s->packet_props  = av_frame_alloc();
        if (!s->pending_props || !s->packet_props)
            return AVERROR(ENOMEM);
    }
    avctx->delay = s->frame_len * 2;
    flush(avctx);

    return 0;
}

/**
 * compute x^-0.25 with an exponent and mantissa table. We use linear
 * interpolation to reduce the mantissa table size at a small speed
 * expense (linear interpolation approximately doubles the number of
 * bits of precision).
 */
static inline float pow_m1_4(WMACodecContext *s, float x)
{
    union {
        float f;
        unsigned int v;
    } u, t;
    unsigned int e, m;
    float a, b;

    u.f = x;
    e   =  u.v >>  23;
    m   = (u.v >> (23 - LSP_POW_BITS)) & ((1 << LSP_POW_BITS) - 1);
    /* build interpolation scale: 1 <= t < 2. */
    t.v = ((u.v << LSP_POW_BITS) & ((1 << 23) - 1)) | (127 << 23);
    a   = s->lsp_pow_m_table1[m];
    b   = s->lsp_pow_m_table2[m];
    return s->lsp_pow_e_table[e] * (a + b * t.f);
}

static av_cold void wma_lsp_to_curve_init(WMACodecContext *s, int frame_len)
{
    float wdel, a, b;
    int i, e, m;

    wdel = M_PI / frame_len;
    for (i = 0; i < frame_len; i++)
        s->lsp_cos_table[i] = 2.0f * cos(wdel * i);

    /* tables for x^-0.25 computation */
    for (i = 0; i < 256; i++) {
        e                     = i - 126;
        s->lsp_pow_e_table[i] = exp2f(e * -0.25);
    }

    /* NOTE: these two tables are needed to avoid two operations in
     * pow_m1_4 */
    b = 1.0;
    for (i = (1 << LSP_POW_BITS) - 1; i >= 0; i--) {
        m                      = (1 << LSP_POW_BITS) + i;
        a                      = (float) m * (0.5 / (1 << LSP_POW_BITS));
        a                      = 1/sqrt(sqrt(a));
        s->lsp_pow_m_table1[i] = 2 * a - b;
        s->lsp_pow_m_table2[i] = b - a;
        b                      = a;
    }
}

/**
 * NOTE: We use the same code as Vorbis here
 * @todo optimize it further with SSE/3Dnow
 */
static void wma_lsp_to_curve(WMACodecContext *s, float *out, float *val_max_ptr,
                             int n, float *lsp)
{
    /* the cosine table has frame_len entries */
    const int shift = s->frame_len_bits - s->block_len_bits;
    int i, j;
    float p, q, w, v, val_max;

    val_max = 0;
    for (i = 0; i < n; i++) {
        p = 0.5f;
        q = 0.5f;
        w = s->lsp_cos_table[i << shift];
        for (j = 1; j < NB_LSP_COEFS; j += 2) {
            q *= w - lsp[j - 1];
            p *= w - lsp[j];
        }
        p *= p * (2.0f - w);
        q *= q * (2.0f + w);
        v  = p + q;
        v  = pow_m1_4(s, v);
        if (v > val_max)
            val_max = v;
        out[i] = v;
    }
    *val_max_ptr = val_max;
}

/**
 * decode exponents coded with LSP coefficients (same idea as Vorbis)
 */
static void decode_exp_lsp(WMACodecContext *s, int ch)
{
    float lsp_coefs[NB_LSP_COEFS];
    int val, i;

    for (i = 0; i < NB_LSP_COEFS; i++) {
        if (i == 0 || i >= 8)
            val = get_bits(&s->gb, 3);
        else
            val = get_bits(&s->gb, 4);
        lsp_coefs[i] = ff_wma_lsp_codebook[i][val];
    }

    wma_lsp_to_curve(s, s->exponents[ch], &s->max_exponent[ch],
                     s->block_len, lsp_coefs);
}

/** pow(10, i / 16.0) for i in -60..95 */
static const float pow_tab[] = {
    1.7782794100389e-04, 2.0535250264571e-04,
    2.3713737056617e-04, 2.7384196342644e-04,
    3.1622776601684e-04, 3.6517412725484e-04,
    4.2169650342858e-04, 4.8696752516586e-04,
    5.6234132519035e-04, 6.4938163157621e-04,
    7.4989420933246e-04, 8.6596432336006e-04,
    1.0000000000000e-03, 1.1547819846895e-03,
    1.3335214321633e-03, 1.5399265260595e-03,
    1.7782794100389e-03, 2.0535250264571e-03,
    2.3713737056617e-03, 2.7384196342644e-03,
    3.1622776601684e-03, 3.6517412725484e-03,
    4.2169650342858e-03, 4.8696752516586e-03,
    5.6234132519035e-03, 6.4938163157621e-03,
    7.4989420933246e-03, 8.6596432336006e-03,
    1.0000000000000e-02, 1.1547819846895e-02,
    1.3335214321633e-02, 1.5399265260595e-02,
    1.7782794100389e-02, 2.0535250264571e-02,
    2.3713737056617e-02, 2.7384196342644e-02,
    3.1622776601684e-02, 3.6517412725484e-02,
    4.2169650342858e-02, 4.8696752516586e-02,
    5.6234132519035e-02, 6.4938163157621e-02,
    7.4989420933246e-02, 8.6596432336007e-02,
    1.0000000000000e-01, 1.1547819846895e-01,
    1.3335214321633e-01, 1.5399265260595e-01,
    1.7782794100389e-01, 2.0535250264571e-01,
    2.3713737056617e-01, 2.7384196342644e-01,
    3.1622776601684e-01, 3.6517412725484e-01,
    4.2169650342858e-01, 4.8696752516586e-01,
    5.6234132519035e-01, 6.4938163157621e-01,
    7.4989420933246e-01, 8.6596432336007e-01,
    1.0000000000000e+00, 1.1547819846895e+00,
    1.3335214321633e+00, 1.5399265260595e+00,
    1.7782794100389e+00, 2.0535250264571e+00,
    2.3713737056617e+00, 2.7384196342644e+00,
    3.1622776601684e+00, 3.6517412725484e+00,
    4.2169650342858e+00, 4.8696752516586e+00,
    5.6234132519035e+00, 6.4938163157621e+00,
    7.4989420933246e+00, 8.6596432336007e+00,
    1.0000000000000e+01, 1.1547819846895e+01,
    1.3335214321633e+01, 1.5399265260595e+01,
    1.7782794100389e+01, 2.0535250264571e+01,
    2.3713737056617e+01, 2.7384196342644e+01,
    3.1622776601684e+01, 3.6517412725484e+01,
    4.2169650342858e+01, 4.8696752516586e+01,
    5.6234132519035e+01, 6.4938163157621e+01,
    7.4989420933246e+01, 8.6596432336007e+01,
    1.0000000000000e+02, 1.1547819846895e+02,
    1.3335214321633e+02, 1.5399265260595e+02,
    1.7782794100389e+02, 2.0535250264571e+02,
    2.3713737056617e+02, 2.7384196342644e+02,
    3.1622776601684e+02, 3.6517412725484e+02,
    4.2169650342858e+02, 4.8696752516586e+02,
    5.6234132519035e+02, 6.4938163157621e+02,
    7.4989420933246e+02, 8.6596432336007e+02,
    1.0000000000000e+03, 1.1547819846895e+03,
    1.3335214321633e+03, 1.5399265260595e+03,
    1.7782794100389e+03, 2.0535250264571e+03,
    2.3713737056617e+03, 2.7384196342644e+03,
    3.1622776601684e+03, 3.6517412725484e+03,
    4.2169650342858e+03, 4.8696752516586e+03,
    5.6234132519035e+03, 6.4938163157621e+03,
    7.4989420933246e+03, 8.6596432336007e+03,
    1.0000000000000e+04, 1.1547819846895e+04,
    1.3335214321633e+04, 1.5399265260595e+04,
    1.7782794100389e+04, 2.0535250264571e+04,
    2.3713737056617e+04, 2.7384196342644e+04,
    3.1622776601684e+04, 3.6517412725484e+04,
    4.2169650342858e+04, 4.8696752516586e+04,
    5.6234132519035e+04, 6.4938163157621e+04,
    7.4989420933246e+04, 8.6596432336007e+04,
    1.0000000000000e+05, 1.1547819846895e+05,
    1.3335214321633e+05, 1.5399265260595e+05,
    1.7782794100389e+05, 2.0535250264571e+05,
    2.3713737056617e+05, 2.7384196342644e+05,
    3.1622776601684e+05, 3.6517412725484e+05,
    4.2169650342858e+05, 4.8696752516586e+05,
    5.6234132519035e+05, 6.4938163157621e+05,
    7.4989420933246e+05, 8.6596432336007e+05,
};

/**
 * decode exponents coded with VLC codes
 */
static int decode_exp_vlc(WMACodecContext *s, int ch)
{
    int last_exp, n, code;
    const uint16_t *ptr;
    float v, max_scale;
    uint32_t *q, *q_end, iv;
    const float *ptab = pow_tab + 60;
    const uint32_t *iptab = (const uint32_t *) ptab;

    ptr       = s->exponent_bands[s->frame_len_bits - s->block_len_bits];
    q         = (uint32_t *) s->exponents[ch];
    q_end     = q + s->block_len;
    max_scale = 0;
    if (s->version == 1) {
        last_exp  = get_bits(&s->gb, 5) + 10;
        v         = ptab[last_exp];
        iv        = iptab[last_exp];
        max_scale = v;
        n         = *ptr++;
        switch (n & 3) do {
        av_fallthrough;
        case 0: *q++ = iv; av_fallthrough;
        case 3: *q++ = iv; av_fallthrough;
        case 2: *q++ = iv; av_fallthrough;
        case 1: *q++ = iv;
        } while ((n -= 4) > 0);
    } else
        last_exp = 36;

    while (q < q_end) {
        code = get_vlc2(&s->gb, s->exp_vlc.table, EXPVLCBITS, EXPMAX);
        /* NOTE: this offset is the same as MPEG-4 AAC! */
        last_exp += code - 60;
        if ((unsigned) last_exp + 60 >= FF_ARRAY_ELEMS(pow_tab)) {
            av_log(s->avctx, AV_LOG_ERROR, "Exponent out of range: %d\n",
                   last_exp);
            return AVERROR_INVALIDDATA;
        }
        v  = ptab[last_exp];
        iv = iptab[last_exp];
        if (v > max_scale)
            max_scale = v;
        n = *ptr++;
        switch (n & 3) do {
        av_fallthrough;
        case 0: *q++ = iv; av_fallthrough;
        case 3: *q++ = iv; av_fallthrough;
        case 2: *q++ = iv; av_fallthrough;
        case 1: *q++ = iv;
        } while ((n -= 4) > 0);
    }
    s->max_exponent[ch] = max_scale;
    return 0;
}

/**
 * Apply MDCT window and add into output.
 *
 * We ensure that when the windows overlap their squared sum
 * is always 1 (MDCT reconstruction rule).
 */
static void wma_window(WMACodecContext *s, float *out)
{
    float *in = s->output;
    int block_len, bsize, n;

    /* left part */
    if (s->block_len_bits <= s->prev_block_len_bits) {
        block_len = s->block_len;
        bsize     = s->frame_len_bits - s->block_len_bits;

        s->fdsp->vector_fmul_add(out, in, s->windows[bsize],
                                out, block_len);
    } else {
        block_len = 1 << s->prev_block_len_bits;
        n         = (s->block_len - block_len) / 2;
        bsize     = s->frame_len_bits - s->prev_block_len_bits;

        s->fdsp->vector_fmul_add(out + n, in + n, s->windows[bsize],
                                out + n, block_len);

        memcpy(out + n + block_len, in + n + block_len, n * sizeof(float));
    }

    out += s->block_len;
    in  += s->block_len;

    /* right part */
    if (s->block_len_bits <= s->next_block_len_bits) {
        block_len = s->block_len;
        bsize     = s->frame_len_bits - s->block_len_bits;

        s->fdsp->vector_fmul_reverse(out, in, s->windows[bsize], block_len);
    } else {
        block_len = 1 << s->next_block_len_bits;
        n         = (s->block_len - block_len) / 2;
        bsize     = s->frame_len_bits - s->next_block_len_bits;

        memcpy(out, in, n * sizeof(float));

        s->fdsp->vector_fmul_reverse(out + n, in + n, s->windows[bsize],
                                    block_len);

        memset(out + n + block_len, 0, n * sizeof(float));
    }
}

/**
 * @return
 * 0 if OK.
 * 1 if last block of frame.
 * AVERROR if unrecoverable error.
 */
static int wma_decode_block(WMACodecContext *s, int *coded, int *has_coefs)
{
    int channels = s->avctx->ch_layout.nb_channels;
    int n, v, a, bsize;
    int coef_nb_bits, total_gain;
    int nb_coefs[MAX_CHANNELS];
    float mdct_norm;
    AVTXContext *mdct;
    av_tx_fn mdct_fn;

    av_assert2(channels <= MAX_CHANNELS);

#ifdef TRACE
    ff_tlog(s->avctx, "***decode_block: %d:%d\n",
            s->frame_count - 1, s->block_num);
#endif /* TRACE */

    /* compute current block length */
    if (s->use_variable_block_len) {
        n = av_log2(s->nb_block_sizes - 1) + 1;

        if (s->reset_block_lengths) {
            s->reset_block_lengths = 0;
            v                      = get_bits(&s->gb, n);
            if (v >= s->nb_block_sizes) {
                av_log(s->avctx, AV_LOG_ERROR,
                       "prev_block_len_bits %d out of range\n",
                       s->frame_len_bits - v);
                return AVERROR_INVALIDDATA;
            }
            s->prev_block_len_bits = s->frame_len_bits - v;
            v                      = get_bits(&s->gb, n);
            if (v >= s->nb_block_sizes) {
                av_log(s->avctx, AV_LOG_ERROR,
                       "block_len_bits %d out of range\n",
                       s->frame_len_bits - v);
                return AVERROR_INVALIDDATA;
            }
            s->block_len_bits = s->frame_len_bits - v;
        } else {
            /* update block lengths */
            s->prev_block_len_bits = s->block_len_bits;
            s->block_len_bits      = s->next_block_len_bits;
        }
        v = get_bits(&s->gb, n);
        if (v >= s->nb_block_sizes) {
            av_log(s->avctx, AV_LOG_ERROR,
                   "next_block_len_bits %d out of range\n",
                   s->frame_len_bits - v);
            return AVERROR_INVALIDDATA;
        }
        s->next_block_len_bits = s->frame_len_bits - v;
    } else {
        /* fixed block len */
        s->next_block_len_bits = s->frame_len_bits;
        s->prev_block_len_bits = s->frame_len_bits;
        s->block_len_bits      = s->frame_len_bits;
    }

    if (s->frame_len_bits - s->block_len_bits >= s->nb_block_sizes){
        av_log(s->avctx, AV_LOG_ERROR, "block_len_bits not initialized to a valid value\n");
        return AVERROR_INVALIDDATA;
    }

    /* now check if the block length is coherent with the frame length */
    s->block_len = 1 << s->block_len_bits;
    if ((s->block_pos + s->block_len) > s->frame_len) {
        av_log(s->avctx, AV_LOG_ERROR, "frame_len overflow\n");
        return AVERROR_INVALIDDATA;
    }

    if (channels == 2)
        s->ms_stereo = get_bits1(&s->gb);
    v = 0;
    for (int ch = 0; ch < channels; ch++) {
        a                    = get_bits1(&s->gb);
        s->channel_coded[ch] = a;
        v                   |= a;
    }
    *coded |= v;

    bsize = s->frame_len_bits - s->block_len_bits;

    /* if no channel coded, no need to go further */
    /* XXX: fix potential framing problems */
    if (!v)
        goto next;

    /* read total gain and extract corresponding number of bits for
     * coef escape coding */
    total_gain = 1;
    for (;;) {
        if (get_bits_left(&s->gb) < 7) {
            av_log(s->avctx, AV_LOG_ERROR, "total_gain overread\n");
            return AVERROR_INVALIDDATA;
        }
        a           = get_bits(&s->gb, 7);
        total_gain += a;
        if (a != 127)
            break;
    }

    coef_nb_bits = ff_wma_total_gain_to_bits(total_gain);

    /* compute number of coefficients */
    n = s->coefs_end[bsize] - s->coefs_start;
    for (int ch = 0; ch < channels; ch++)
        nb_coefs[ch] = n;

    /* complex coding */
    if (s->use_noise_coding) {
        for (int ch = 0; ch < channels; ch++) {
            if (s->channel_coded[ch]) {
                int n;
                n = s->exponent_high_sizes[bsize];
                for (int i = 0; i < n; i++) {
                    const unsigned a          = get_bits1(&s->gb);
                    s->high_band_coded[ch][i] = a;
                    /* if noise coding, the coefficients are not transmitted */
                    if (a)
                        nb_coefs[ch] -= s->exponent_high_bands[bsize][i];
                }
            }
        }
        for (int ch = 0; ch < channels; ch++) {
            if (s->channel_coded[ch]) {
                int n, val;

                n   = s->exponent_high_sizes[bsize];
                val = (int) 0x80000000;
                for (int i = 0; i < n; i++) {
                    if (s->high_band_coded[ch][i]) {
                        if (val == (int) 0x80000000) {
                            val = get_bits(&s->gb, 7) - 19;
                        } else {
                            val += get_vlc2(&s->gb, s->hgain_vlc.table,
                                            HGAINVLCBITS, HGAINMAX);
                        }
                        s->high_band_values[ch][i] = val;
                    }
                }
            }
        }
    }

    /* exponents can be reused in short blocks. */
    if ((s->block_len_bits == s->frame_len_bits) || get_bits1(&s->gb)) {
        for (int ch = 0; ch < channels; ch++) {
            if (s->channel_coded[ch]) {
                if (s->use_exp_vlc) {
                    if (decode_exp_vlc(s, ch) < 0)
                        return AVERROR_INVALIDDATA;
                } else {
                    decode_exp_lsp(s, ch);
                }
                s->exponents_bsize[ch] = bsize;
                s->exponents_initialized[ch] = 1;
            }
        }
    }

    for (int ch = 0; ch < channels; ch++) {
        if (s->channel_coded[ch] && !s->exponents_initialized[ch])
            return AVERROR_INVALIDDATA;
    }

    /* parse spectral coefficients : just RLE encoding */
    for (int ch = 0; ch < channels; ch++) {
        if (s->channel_coded[ch]) {
            int tindex;
            WMACoef *ptr = &s->coefs1[ch][0];
            int ret;

            /* special VLC tables are used for ms stereo because
             * there is potentially less energy there */
            tindex = (ch == 1 && s->ms_stereo);
            memset(ptr, 0, s->block_len * sizeof(WMACoef));
            ret = ff_wma_run_level_decode(s->avctx, &s->gb, s->coef_vlc[tindex].table,
                                          s->level_table[tindex], s->run_table[tindex],
                                          0, ptr, 0, nb_coefs[ch],
                                          s->block_len, s->frame_len_bits, coef_nb_bits);
            if (ret < 0)
                return ret;
            *has_coefs |= ret > 0;
        }
        if (s->version == 1 && channels >= 2)
            align_get_bits(&s->gb);
    }

    /* normalize */
    {
        int n4 = s->block_len / 2;
        mdct_norm = 1.0 / (float) n4;
        if (s->version == 1)
            mdct_norm *= sqrt(n4);
    }

    /* finally compute the MDCT coefficients */
    for (int ch = 0; ch < channels; ch++) {
        if (s->channel_coded[ch]) {
            WMACoef *coefs1;
            float *coefs, *exponents, mult, mult1, noise;
            int n, n1, last_high_band, esize;
            float exp_power[HIGH_BAND_MAX_SIZE];

            coefs1    = s->coefs1[ch];
            exponents = s->exponents[ch];
            esize     = s->exponents_bsize[ch];
            mult      = ff_exp10(total_gain * 0.05) / s->max_exponent[ch];
            mult     *= mdct_norm;
            coefs     = s->coefs[ch];
            if (s->use_noise_coding) {
                mult1 = mult;
                /* very low freqs : noise */
                for (int i = 0; i < s->coefs_start; i++) {
                    *coefs++ = s->noise_table[s->noise_index] *
                               exponents[i << bsize >> esize] * mult1;
                    s->noise_index = (s->noise_index + 1) &
                                     (NOISE_TAB_SIZE - 1);
                }

                n1 = s->exponent_high_sizes[bsize];

                /* compute power of high bands */
                exponents = s->exponents[ch] +
                            (s->high_band_start[bsize] << bsize >> esize);
                last_high_band = 0; /* avoid warning */
                for (int j = 0; j < n1; j++) {
                    n = s->exponent_high_bands[s->frame_len_bits -
                                               s->block_len_bits][j];
                    if (s->high_band_coded[ch][j]) {
                        float e2, v;
                        e2 = 0;
                        for (int i = 0; i < n; i++) {
                            v   = exponents[i << bsize >> esize];
                            e2 += v * v;
                        }
                        exp_power[j]   = e2 / n;
                        last_high_band = j;
                        ff_tlog(s->avctx, "%d: power=%f (%d)\n", j, exp_power[j], n);
                    }
                    exponents += n << bsize >> esize;
                }

                /* main freqs and high freqs */
                exponents = s->exponents[ch] + (s->coefs_start << bsize >> esize);
                for (int j = -1; j < n1; j++) {
                    if (j < 0)
                        n = s->high_band_start[bsize] - s->coefs_start;
                    else
                        n = s->exponent_high_bands[s->frame_len_bits -
                                                   s->block_len_bits][j];
                    if (j >= 0 && s->high_band_coded[ch][j]) {
                        /* use noise with specified power */
                        mult1 = sqrt(exp_power[j] / exp_power[last_high_band]);
                        /* XXX: use a table */
                        mult1  = mult1 * ff_exp10(s->high_band_values[ch][j] * 0.05);
                        mult1  = mult1 / (s->max_exponent[ch] * s->noise_mult);
                        mult1 *= mdct_norm;
                        for (int i = 0; i < n; i++) {
                            noise          = s->noise_table[s->noise_index];
                            s->noise_index = (s->noise_index + 1) & (NOISE_TAB_SIZE - 1);
                            *coefs++       = noise * exponents[i << bsize >> esize] * mult1;
                        }
                        exponents += n << bsize >> esize;
                    } else {
                        /* coded values + small noise */
                        for (int i = 0; i < n; i++) {
                            noise          = s->noise_table[s->noise_index];
                            s->noise_index = (s->noise_index + 1) & (NOISE_TAB_SIZE - 1);
                            *coefs++       = ((*coefs1++) + noise) *
                                             exponents[i << bsize >> esize] * mult;
                        }
                        exponents += n << bsize >> esize;
                    }
                }

                /* very high freqs : noise */
                n     = s->block_len - s->coefs_end[bsize];
                mult1 = mult * exponents[(-(1 << bsize)) >> esize];
                for (int i = 0; i < n; i++) {
                    *coefs++       = s->noise_table[s->noise_index] * mult1;
                    s->noise_index = (s->noise_index + 1) & (NOISE_TAB_SIZE - 1);
                }
            } else {
                /* XXX: optimize more */
                for (int i = 0; i < s->coefs_start; i++)
                    *coefs++ = 0.0;
                n = nb_coefs[ch];
                for (int i = 0; i < n; i++)
                    *coefs++ = coefs1[i] * exponents[(i + s->coefs_start) << bsize >> esize] * mult;
                n = s->block_len - s->coefs_end[bsize];
                for (int i = 0; i < n; i++)
                    *coefs++ = 0.0;
            }
        }
    }

#ifdef TRACE
    for (int ch = 0; ch < channels; ch++) {
        if (s->channel_coded[ch]) {
            dump_floats(s, "exponents", 3, s->exponents[ch], s->block_len);
            dump_floats(s, "coefs", 1, s->coefs[ch], s->block_len);
        }
    }
#endif /* TRACE */

    if (s->ms_stereo && s->channel_coded[1]) {
        /* nominal case for ms stereo: we do it before mdct */
        /* no need to optimize this case because it should almost
         * never happen */
        if (!s->channel_coded[0]) {
            ff_tlog(s->avctx, "rare ms-stereo case happened\n");
            memset(s->coefs[0], 0, sizeof(float) * s->block_len);
            s->channel_coded[0] = 1;
        }

        s->fdsp->butterflies_float(s->coefs[0], s->coefs[1], s->block_len);
    }

next:
    mdct = s->mdct_ctx[bsize];
    mdct_fn = s->mdct_fn[bsize];

    for (int ch = 0; ch < channels; ch++) {
        int n4, index;

        n4 = s->block_len / 2;
        if (s->channel_coded[ch])
            mdct_fn(mdct, s->output, s->coefs[ch], sizeof(float));
        else if (!(s->ms_stereo && ch == 1))
            memset(s->output, 0, sizeof(s->output));

        /* multiply by the window and add in the frame */
        index = (s->frame_len / 2) + s->block_pos - n4;
        wma_window(s, &s->frame_out[ch][index]);
    }

    /* update block number */
    s->block_num++;
    s->block_pos += s->block_len;
    if (s->block_pos >= s->frame_len)
        return 1;
    else
        return 0;
}

static void advance_clock(int64_t *clock, int64_t samples)
{
    if (*clock != AV_NOPTS_VALUE)
        *clock = av_sat_add64(*clock, samples);
}

static int wma_decode_blocks(WMACodecContext *s)
{
    int coded = 0, has_coefs = 0, overlap = 0;

#ifdef TRACE
    ff_tlog(s->avctx, "***decode_frame: %d size=%d\n",
            s->frame_count++, s->frame_len);
#endif /* TRACE */

    /* read each block */
    s->block_num = 0;
    s->block_pos = 0;
    for (;;) {
        int ret = wma_decode_block(s, &coded, &has_coefs);
        if (ret < 0)
            return ret;
        if (s->recovery_skip >= s->frame_len && s->block_num == 1)
            overlap = 1 << FFMIN(s->prev_block_len_bits, s->block_len_bits);
        if (ret)
            break;
    }
    if (overlap) {
        /* The first window starts before the frame midpoint by half
         * the overlap. Only the overlap elapses on the new clock. */
        s->recovery_skip -= (s->frame_len - overlap) / 2;
        advance_clock(&s->clock, overlap);
    }
    if (s->check_initial_skip) {
        /* Microsoft's decoder skips one overlap frame, plus a leading transform coding
         * channels without any coefficient. Without the latter, the packet
         * timestamp is the one of the first frame, not after the delay. */
        if (!coded || has_coefs) {
            s->avctx->internal->skip_samples = s->frame_len;
            if (s->use_bit_reservoir)
                advance_clock(&s->clock, 2 * s->frame_len);
        }
        s->check_initial_skip = 0;
    }
    return 0;
}

/* decode a frame, return the number of samples output */
static int wma_decode_frame(WMACodecContext *s, float **samples,
                            int samples_offset)
{
    int skip, ret = wma_decode_blocks(s);

    if (ret < 0)
        return ret;

    skip = FFMIN(s->recovery_skip, s->frame_len);
    s->recovery_skip -= skip;
    for (int ch = 0; ch < s->avctx->ch_layout.nb_channels; ch++) {
        memcpy(samples[ch] + samples_offset, s->frame_out[ch] + skip,
               (s->frame_len - skip) * sizeof(*s->frame_out[ch]));
#ifdef TRACE
        dump_floats(s, "samples", 6, samples[ch] + samples_offset,
                    s->frame_len - skip);
#endif /* TRACE */
        /* prepare for next block; the overlap beyond the last block is
         * silent, the drain outputs it */
        memmove(&s->frame_out[ch][0], &s->frame_out[ch][s->frame_len],
                s->frame_len * sizeof(*s->frame_out[ch]));
        memset(&s->frame_out[ch][s->frame_len], 0,
               s->frame_len * sizeof(*s->frame_out[ch]));
    }

    return s->frame_len - skip;
}

/* Decode the frame pending in the bit reservoir, return 1 if it is complete. */
static int wma_decode_pending(WMACodecContext *s, int len)
{
    float overlap[MAX_CHANNELS][BLOCK_MAX_SIZE / 2];
    const int channels = s->avctx->ch_layout.nb_channels;
    int ret;

    /* A truncated frame may overwrite the completed overlap. */
    for (int ch = 0; ch < channels; ch++)
        memcpy(overlap[ch], s->frame_out[ch], len * sizeof(float));

    memset(s->last_superframe + s->last_superframe_len, 0,
           AV_INPUT_BUFFER_PADDING_SIZE);
    init_get_bits(&s->gb, s->last_superframe, s->last_superframe_len * 8);
    skip_bits(&s->gb, s->last_bitoffset);
    ret = wma_decode_blocks(s) >= 0 && get_bits_left(&s->gb) >= 0;
    s->last_superframe_len = 0;
    if (!ret) {
        for (int ch = 0; ch < channels; ch++)
            memcpy(s->frame_out[ch], overlap[ch], len * sizeof(float));
    }
    return ret;
}

/* samples of frame_out not overlapped by the next block */
static int wma_completed_samples(const WMACodecContext *s)
{
    if (s->frame_len_bits - s->block_len_bits >= s->nb_block_sizes ||
        s->frame_len_bits - s->next_block_len_bits >= s->nb_block_sizes)
        return 0;
    return (s->frame_len - (1 << FFMIN(s->block_len_bits, s->next_block_len_bits))) >> 1;
}

static void wma_set_frame_pts(WMACodecContext *s, AVFrame *frame, int priming)
{
    const AVCodecContext *avctx = s->avctx;
    const AVRational tb = { 1, avctx->sample_rate };
    const int fine = av_cmp_q(avctx->pkt_timebase, tb) < 0;

    if (s->use_bit_reservoir) {
        /* Microsoft truncates recovery timestamps on its fine-grained clock. */
        ff_wma_set_frame_pts(avctx, frame, &s->clock,
                             priming && fine ? AV_ROUND_DOWN : AV_ROUND_NEAR_INF);
    } else if (avctx->pkt_timebase.num > 0 && avctx->pkt_timebase.den > 0) {
        /* Untimed independent packets start at the first audible sample. */
        if (s->clock == AV_NOPTS_VALUE)
            s->clock = -(int64_t)avctx->internal->skip_samples;
        frame->pts = av_rescale_q_rnd(s->clock, tb, avctx->pkt_timebase,
                                      fine ? AV_ROUND_ZERO : AV_ROUND_NEAR_INF);
        frame->duration = av_rescale_q(frame->nb_samples, tb, avctx->pkt_timebase);
        if (frame->pts > INT64_MAX - frame->duration)
            frame->duration = 0;
        advance_clock(&s->clock, frame->nb_samples);
    }
}

/* Manual mode needs a reason byte even when the audio packet has no trim. */
static int reserve_update(WMACodecContext *s, AVFrame *frame)
{
    if (s->update_skip && (s->avctx->flags2 & AV_CODEC_FLAG2_SKIP_MANUAL) &&
        !ff_wma_get_padding(frame))
        return AVERROR(ENOMEM);
    return 0;
}

/* Keep a skip until the first samples it applies to, whether the next
 * packet completes them or the reservoir is drained. */
static void defer_skip(WMACodecContext *s, uint8_t *data)
{
    if (!s->update_skip)
        s->update_reason = data[8];
    s->update_skip = FFMIN((uint64_t)s->update_skip + AV_RL32(data), INT_MAX);
    /* A held frame may have no skip side data. Do not let the next block
     * of this packet inherit the skip we just saved. */
    AV_WL32(data, 0);
}

static void apply_update(WMACodecContext *s, AVFrame *frame)
{
    AVCodecInternal *avci = s->avctx->internal;
    AVFrameSideData *sd;
    unsigned skip, add;

    if (!s->update_skip)
        return;
    sd = av_frame_get_side_data(frame, AV_FRAME_DATA_SKIP_SAMPLES);
    skip = sd && sd->size >= 10 ? AV_RL32(sd->data) : 0;
    /* Automatic trimming may already skip part or all of this frame. */
    add = s->update_skip;
    if (!(s->avctx->flags2 & AV_CODEC_FLAG2_SKIP_MANUAL))
        add = FFMIN(add, FFMAX(frame->nb_samples - (int64_t)(skip ? skip : avci->skip_samples), 0));
    if (skip)
        AV_WL32(sd->data, FFMIN((uint64_t)skip + add, INT_MAX));
    else {
        if (sd && sd->size >= 10 && !avci->skip_samples)
            sd->data[8] = s->update_reason;
        avci->skip_samples = av_sat_add32(avci->skip_samples, add);
    }
    s->update_skip -= add;
}

/* Decode the reservoir output once and keep it in frame_out until a
 * buffer takes it. Return its number of samples. */
static int wma_hold_pending(WMACodecContext *s)
{
    if (!s->pending_samples) {
        int len = s->recovery_skip >= s->frame_len ? 0 : wma_completed_samples(s);

        if (s->last_superframe_len && wma_decode_pending(s, len))
            len = s->frame_len + wma_completed_samples(s);
        s->pending_samples = FFMAX(len - s->recovery_skip, 0);
    }
    return s->pending_samples;
}

static void wma_copy_pending(WMACodecContext *s, float **samples)
{
    for (int ch = 0; ch < s->avctx->ch_layout.nb_channels; ch++)
        memcpy(samples[ch], s->frame_out[ch] + s->recovery_skip,
               s->pending_samples * sizeof(float));
}

static int wma_get_pending(WMACodecContext *s, AVFrame *frame)
{
    int ret;

    if ((ret = reserve_update(s, s->pending_props)) < 0)
        return ret;
    frame->nb_samples = s->pending_samples;
    if ((ret = ff_get_buffer(s->avctx, frame, 0)) < 0)
        return ret;

    wma_copy_pending(s, (float **)frame->extended_data);
    return 0;
}

/* Transfer properties only once the resumed packet has decoded successfully. */
static void wma_finish_pending(WMACodecContext *s, AVFrame *frame)
{
    AVFrame *props = s->pending_props;
    int flags = frame->flags;

    frame->flags = (flags & ~AV_FRAME_FLAG_DISCARD) | (props->flags & AV_FRAME_FLAG_DISCARD);
    props->flags = flags;
    FFSWAP(AVDictionary *, frame->metadata, props->metadata);
    FFSWAP(AVFrameSideData **, frame->side_data, props->side_data);
    FFSWAP(int, frame->nb_side_data, props->nb_side_data);
    if (s->avctx->flags & AV_CODEC_FLAG_COPY_OPAQUE) {
        FFSWAP(void *, frame->opaque, props->opaque);
        FFSWAP(AVBufferRef *, frame->opaque_ref, props->opaque_ref);
    }

    frame->pts = frame->pkt_dts = AV_NOPTS_VALUE;
    frame->duration = 0;
    ff_wma_frame_padding(frame, 1);
    s->pending_samples = 0;
}

static int wma_decode_superframe(AVCodecContext *avctx, AVFrame *out,
                                 int *got_frame_ptr, AVPacket *avpkt)
{
    const uint8_t *buf = avpkt->data;
    int64_t packet_pts, held_clock;
    int buf_size       = avpkt->size;
    WMACodecContext *s = avctx->priv_data;
    const enum AVRounding packet_rounding = s->use_bit_reservoir ? AV_ROUND_NEAR_INF : AV_ROUND_ZERO;
    int nb_frames = 1, frame_starts = 0, bit_offset = 0, index = -1;
    int lost = 0, held = 0, pos, len, ret;
    AVFrame *frame = out;
    uint8_t *skip = NULL;
    GetBitContext packet;
    uint8_t *q;
    float **samples;
    int samples_offset, priming, split, held_skip;

    ff_tlog(avctx, "***decode_superframe:\n");

    /* The previous call returned the held tail and decoded this block. */
    if (s->packet_props && s->packet_props->buf[0]) {
        av_frame_move_ref(frame, s->packet_props);
        ret = avctx->block_align;
        *got_frame_ptr = 1;
        goto output;
    }

    if (!buf_size) {
        if (avpkt->side_data_elems) {
            uint8_t *data = ff_wma_packet_padding(avctx);

            if (!data)
                return 0;
            if (s->use_bit_reservoir) {
                WMAEndPadding padding = { AV_RL32(data + 4), data[9] };
                if ((ret = ff_wma_restore_end_padding(&padding, s->pending_props)) < 0)
                    return ret;
            }
            defer_skip(s, data);
            return 0;
        }
        if (s->superframe_index < 0 || !wma_hold_pending(s))
            return 0;
        if ((ret = wma_get_pending(s, frame)) < 0)
            return ret;
        wma_finish_pending(s, frame);
        av_frame_unref(s->pending_props);
        s->superframe_index = -1;
        wma_set_frame_pts(s, frame, s->priming);
        *got_frame_ptr = 1;
        goto output;
    }
    if (buf_size < avctx->block_align) {
        av_log(avctx, AV_LOG_ERROR,
               "Input packet size too small (%d < %d)\n",
               buf_size, avctx->block_align);
        return AVERROR_INVALIDDATA;
    }
    buf_size = avctx->block_align;

    init_get_bits(&packet, buf, buf_size * 8);
    if (s->use_bit_reservoir) {
        index        = get_bits(&packet, 4);
        frame_starts = get_bits(&packet, 4);
        bit_offset   = get_bits(&packet, s->byte_offset_bits + 3);
        if (bit_offset > get_bits_left(&packet)) {
            av_log(avctx, AV_LOG_ERROR, "Invalid last frame bit offset %d > buf size %d (%d)\n",
                   bit_offset, get_bits_left(&packet), buf_size);
            return AVERROR_INVALIDDATA;
        }
        lost = s->pending_samples ||
               (s->superframe_index >= 0 && index != ((s->superframe_index + 1) & 15));
        if (!frame_starts && (lost || !s->last_superframe_len)) {
            av_log(avctx, AV_LOG_ERROR, "Superframe contains no frames\n");
            return AVERROR_INVALIDDATA;
        }
        if (lost)
            held = wma_hold_pending(s);
        /* the frames ending here: the pending one and those starting here,
         * but the last, which continues in the next superframe */
        nb_frames = FFMAX(frame_starts - 1, 0) + (s->last_superframe_len > 0);
    }

    /* A discard, skip or opaque value may apply to only one side of
     * the loss. Return those spans separately, on the same sample clock. */
    split = held && ((avctx->flags & AV_CODEC_FLAG_COPY_OPAQUE) ||
                     s->pending_props->metadata || s->pending_props->nb_side_data ||
                     avpkt->side_data_elems ||
                     !!(s->pending_props->flags & AV_FRAME_FLAG_DISCARD) !=
                     !!(avpkt->flags & AV_PKT_FLAG_DISCARD));
    if (split) {
        frame = s->packet_props;
        frame->flags = out->flags & AV_FRAME_FLAG_KEY;
    }
    samples_offset = split ? 0 : held;
    frame->nb_samples = samples_offset + nb_frames * s->frame_len;
    if (frame->nb_samples) {
        if ((ret = ff_get_buffer(avctx, frame, 0)) < 0 ||
            (ret = reserve_update(s, frame)) < 0)
            goto end;
        samples = (float **)frame->extended_data;
    }
    if (split) {
        if ((ret = wma_get_pending(s, out)) < 0)
            goto end;
    } else if (s->use_bit_reservoir &&
               ((avpkt->flags & AV_PKT_FLAG_DISCARD) || avpkt->side_data_elems ||
                avctx->nb_coded_side_data || avctx->nb_decoded_side_data ||
                (avctx->flags & AV_CODEC_FLAG_COPY_OPAQUE))) {
        if ((ret = ff_decode_frame_props(avctx, s->packet_props)) < 0)
            goto end;
    }

    held_clock = s->clock;
    held_skip  = s->recovery_skip;

    /* A reservoir packet timestamps the audio after the carried frame and
     * its completed overlap. The first packet timestamps the end of priming. */
    priming = lost || s->priming;
    packet_pts = ff_wma_packet_pts(avctx, avpkt, priming ? AV_ROUND_DOWN : packet_rounding);
    if (packet_pts != AV_NOPTS_VALUE) {
        if (s->use_bit_reservoir && !priming)
            s->clock = av_sat_sub64(packet_pts, s->clock == AV_NOPTS_VALUE ? avctx->delay :
                                               s->frame_len + wma_completed_samples(s));
        else if (!s->last_superframe_len)
            s->clock = packet_pts;
    }

    /* Prime one frame, adjusted by the difference between the completed
     * tail and the new window's offset. */
    if (lost) {
        if (held && !split)
            wma_copy_pending(s, samples);
        s->recovery_skip = s->frame_len + (held ? (s->recovery_skip + held) % s->frame_len : 0);
        memset(s->frame_out, 0, sizeof(s->frame_out));
    }

    if (s->use_bit_reservoir) {
        s->superframe_index = index;
        if (s->last_superframe_len > 0) {
            /* add bit_offset bits to last frame */
            if ((s->last_superframe_len + ((bit_offset + 7) >> 3)) >
                MAX_CODED_SUPERFRAME_SIZE) {
                ret = AVERROR_INVALIDDATA;
                goto fail;
            }
            q   = s->last_superframe + s->last_superframe_len;
            len = bit_offset;
            while (len > 7) {
                *q++ = get_bits(&packet, 8);
                len -= 8;
            }
            if (len > 0)
                *q++ = get_bits(&packet, len) << (8 - len);
            memset(q, 0, AV_INPUT_BUFFER_PADDING_SIZE);

            init_get_bits(&s->gb, s->last_superframe,
                          s->last_superframe_len * 8 + bit_offset);
            skip_bits(&s->gb, s->last_bitoffset);
            if ((ret = wma_decode_frame(s, samples, samples_offset)) < 0)
                goto fail;
            samples_offset += ret;
            nb_frames--;
        } else
            skip_bits_long(&packet, bit_offset);

        if (get_bits_count(&packet) >= MAX_CODED_SUPERFRAME_SIZE * 8) {
            ret = AVERROR_INVALIDDATA;
            goto fail;
        }
        s->reset_block_lengths = 1;
    }
    s->gb = packet;

    for (int i = 0; i < nb_frames; i++) {
        if ((ret = wma_decode_frame(s, samples, samples_offset)) < 0)
            goto fail;
        samples_offset += ret;
    }

    if (frame_starts) {
        /* Save the unfinished frame for the next packet. */
        pos = get_bits_count(&s->gb);
        s->last_bitoffset = pos & 7;
        pos >>= 3;
        len = buf_size - pos;
        if (len > MAX_CODED_SUPERFRAME_SIZE || len < 0) {
            av_log(s->avctx, AV_LOG_ERROR, "len %d invalid\n", len);
            ret = AVERROR_INVALIDDATA;
            goto fail;
        }
        s->last_superframe_len = len;
        memcpy(s->last_superframe, buf + pos, len);
    } else
        s->last_superframe_len = 0;

    ff_dlog(s->avctx, "%d %d %d %d eaten:%d\n",
            s->frame_len_bits, s->block_len_bits, s->frame_len, s->block_len,
            avctx->block_align);

    frame->nb_samples = samples_offset;
    frame->pkt_dts = avpkt->dts;
    if (s->use_bit_reservoir) {
        if (split) {
            wma_finish_pending(s, out);
        } else {
            s->pending_samples = 0;
            FFSWAP(AVFrame *, s->pending_props, s->packet_props);
            av_frame_unref(s->packet_props);
        }
        if (!samples_offset)
            skip = ff_wma_packet_padding(avctx);
        else if (s->last_superframe_len || wma_completed_samples(s))
            ff_wma_frame_padding(frame, 0);
        else
            av_frame_remove_side_data(s->pending_props, AV_FRAME_DATA_SKIP_SAMPLES);
    }
    /* The held tail immediately precedes the first resumed sample. */
    s->priming = priming && samples_offset == (split ? 0 : held);
    if (held && s->clock != AV_NOPTS_VALUE)
        s->clock = av_sat_sub64(s->clock, held);
    if (split)
        wma_set_frame_pts(s, out, priming);
    wma_set_frame_pts(s, frame, priming);
    *got_frame_ptr = split || samples_offset;
    if (split && !samples_offset)
        av_frame_unref(frame);
    /* Leave the packet in place until both outputs have been returned. */
    ret = split && samples_offset ? 0 : buf_size;
output:
    if (*got_frame_ptr)
        apply_update(s, out);
    /* The held tail precedes this packet's skip. */
    if (skip)
        defer_skip(s, skip);
    return ret;

fail:
    /* when error, we reset the bit reservoir */
    s->last_superframe_len = 0;
    if (held) {
        /* The caller discards the output frame on error. Restore its
         * completed prefix for the next recovery attempt or drain. */
        for (int ch = 0; ch < avctx->ch_layout.nb_channels; ch++)
            memcpy(s->frame_out[ch] + held_skip, out->extended_data[ch],
                   held * sizeof(float));
        s->clock = held_clock;
        s->recovery_skip = held_skip;
    } else
        s->priming = false;
end:
    av_frame_unref(s->packet_props);
    return ret;
}

static av_cold void flush(AVCodecContext *avctx)
{
    WMACodecContext *s = avctx->priv_data;

    s->pending_samples     =
    s->last_bitoffset      =
    s->last_superframe_len = 0;

    memset(s->frame_out, 0, sizeof(s->frame_out));
    avctx->internal->skip_samples = avctx->delay;
    s->clock              = AV_NOPTS_VALUE;
    s->check_initial_skip = 1;
    s->superframe_index   = -1;
    s->recovery_skip      = 0;
    s->update_skip        = 0;
    av_frame_unref(s->pending_props);
    av_frame_unref(s->packet_props);
    s->priming = false;
}

#if CONFIG_WMAV1_DECODER
const FFCodec ff_wmav1_decoder = {
    .p.name         = "wmav1",
    CODEC_LONG_NAME("Windows Media Audio 1"),
    .p.type         = AVMEDIA_TYPE_AUDIO,
    .p.id           = AV_CODEC_ID_WMAV1,
    .priv_data_size = sizeof(WMACodecContext),
    .init           = wma_decode_init,
    .close          = ff_wma_end,
    FF_CODEC_DECODE_CB(wma_decode_superframe),
    .flush          = flush,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_DELAY,
    .caps_internal  = FF_CODEC_CAP_INIT_CLEANUP | FF_CODEC_CAP_SETS_PKT_DTS,
};
#endif
#if CONFIG_WMAV2_DECODER
const FFCodec ff_wmav2_decoder = {
    .p.name         = "wmav2",
    CODEC_LONG_NAME("Windows Media Audio 2"),
    .p.type         = AVMEDIA_TYPE_AUDIO,
    .p.id           = AV_CODEC_ID_WMAV2,
    .priv_data_size = sizeof(WMACodecContext),
    .init           = wma_decode_init,
    .close          = ff_wma_end,
    FF_CODEC_DECODE_CB(wma_decode_superframe),
    .flush          = flush,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_DELAY,
    .caps_internal  = FF_CODEC_CAP_INIT_CLEANUP | FF_CODEC_CAP_SETS_PKT_DTS,
};
#endif

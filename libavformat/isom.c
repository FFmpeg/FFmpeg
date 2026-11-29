/*
 * ISO Media common code
 * Copyright (c) 2001 Fabrice Bellard
 * Copyright (c) 2002 Francois Revol <revol@free.fr>
 * Copyright (c) 2006 Baptiste Coudurier <baptiste.coudurier@free.fr>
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

#include "config_components.h"
#include "amr.h"
#include "avformat.h"
#include "avio_internal.h"
#include "avlanguage.h"
#include "demux.h"
#include "internal.h"
#include "isom.h"
#include "libavcodec/ac3_parser_internal.h"
#include "libavcodec/dca.h"
#include "libavcodec/flac.h"
#include "libavcodec/g723_1.h"
#include "libavcodec/mpeg4audio.h"
#include "libavcodec/mpegaudiodata.h"
#include "libavcodec/opus/parse.h"
#include "libavcodec/vorbis_parser.h"
#include "libavcodec/xiph.h"
#include "libavutil/channel_layout.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mathematics.h"
#include "libavutil/mem.h"

/* http://www.mp4ra.org */
/* ordered by muxing preference */
const AVCodecTag ff_mp4_obj_type[] = {
    { AV_CODEC_ID_MOV_TEXT    , 0x08 },
    { AV_CODEC_ID_MPEG4       , 0x20 },
    { AV_CODEC_ID_H264        , 0x21 },
    { AV_CODEC_ID_HEVC        , 0x23 },
    { AV_CODEC_ID_VVC         , 0x33 },
    { AV_CODEC_ID_AAC         , 0x40 },
    { AV_CODEC_ID_MP4ALS      , 0x40 }, /* 14496-3 ALS */
    { AV_CODEC_ID_MPEG2VIDEO  , 0x61 }, /* MPEG-2 Main */
    { AV_CODEC_ID_MPEG2VIDEO  , 0x60 }, /* MPEG-2 Simple */
    { AV_CODEC_ID_MPEG2VIDEO  , 0x62 }, /* MPEG-2 SNR */
    { AV_CODEC_ID_MPEG2VIDEO  , 0x63 }, /* MPEG-2 Spatial */
    { AV_CODEC_ID_MPEG2VIDEO  , 0x64 }, /* MPEG-2 High */
    { AV_CODEC_ID_MPEG2VIDEO  , 0x65 }, /* MPEG-2 422 */
    { AV_CODEC_ID_AAC         , 0x66 }, /* MPEG-2 AAC Main */
    { AV_CODEC_ID_AAC         , 0x67 }, /* MPEG-2 AAC Low */
    { AV_CODEC_ID_AAC         , 0x68 }, /* MPEG-2 AAC SSR */
    { AV_CODEC_ID_MP3         , 0x69 }, /* 13818-3 */
    { AV_CODEC_ID_MP2         , 0x69 }, /* 13818-3 */
    { AV_CODEC_ID_MPEG1VIDEO  , 0x6A }, /* 11172-2 */
    { AV_CODEC_ID_MP3         , 0x6B }, /* 11172-3 */
    { AV_CODEC_ID_MJPEG       , 0x6C }, /* 10918-1 */
    { AV_CODEC_ID_PNG         , 0x6D },
    { AV_CODEC_ID_JPEG2000    , 0x6E }, /* 15444-1 */
    { AV_CODEC_ID_VC1         , 0xA3 },
    { AV_CODEC_ID_DIRAC       , 0xA4 },
    { AV_CODEC_ID_AC3         , 0xA5 },
    { AV_CODEC_ID_EAC3        , 0xA6 },
    { AV_CODEC_ID_DTS         , 0xA9 }, /* mp4ra.org */
    { AV_CODEC_ID_OPUS        , 0xAD }, /* mp4ra.org */
    { AV_CODEC_ID_VP9         , 0xB1 }, /* mp4ra.org */
    { AV_CODEC_ID_TSCC2       , 0xD0 }, /* nonstandard, camtasia uses it */
    { AV_CODEC_ID_EVRC        , 0xD1 }, /* nonstandard, pvAuthor uses it */
    { AV_CODEC_ID_VORBIS      , 0xDD }, /* nonstandard, gpac uses it */
    { AV_CODEC_ID_DVD_SUBTITLE, 0xE0 }, /* nonstandard, see unsupported-embedded-subs-2.mp4 */
    { AV_CODEC_ID_QCELP       , 0xE1 },
    { AV_CODEC_ID_MPEG4SYSTEMS, 0x01 },
    { AV_CODEC_ID_MPEG4SYSTEMS, 0x02 },
    { AV_CODEC_ID_NONE        ,    0 },
};

const AVCodecTag ff_codec_movsubtitle_tags[] = {
    { AV_CODEC_ID_MOV_TEXT, MKTAG('t', 'e', 'x', 't') },
    { AV_CODEC_ID_MOV_TEXT, MKTAG('t', 'x', '3', 'g') },
    { AV_CODEC_ID_EIA_608,  MKTAG('c', '6', '0', '8') },
    { AV_CODEC_ID_NONE, 0 },
};

const AVCodecTag ff_codec_movdata_tags[] = {
    { AV_CODEC_ID_BIN_DATA, MKTAG('g', 'p', 'm', 'd') },
    { AV_CODEC_ID_BIN_DATA, MOV_MP4_DJMD_TAG },
    { AV_CODEC_ID_BIN_DATA, MOV_MP4_DBGI_TAG },
    { AV_CODEC_ID_ITUT_T35, MKTAG('i', 't', '3', '5') },
    { AV_CODEC_ID_NONE, 0 },
};

/*
 * Macintosh language codes mapped to ISO 639-2/B. See the QuickTime table:
 * https://developer.apple.com/documentation/quicktime-file-format/language_code_values
 */
static const char mov_mdhd_language_map[][4] = {
    "eng",    /*   0 English */
    "fre",    /*   1 French */
    "ger",    /*   2 German */
    "ita",    /*   3 Italian */
    "dut",    /*   4 Dutch */
    "swe",    /*   5 Swedish */
    "spa",    /*   6 Spanish */
    "dan",    /*   7 Danish */
    "por",    /*   8 Portuguese */
    "nor",    /*   9 Norwegian */
    "heb",    /*  10 Hebrew */
    "jpn",    /*  11 Japanese */
    "ara",    /*  12 Arabic */
    "fin",    /*  13 Finnish */
    "gre",    /*  14 Greek */
    "ice",    /*  15 Icelandic */
    "mlt",    /*  16 Maltese */
    "tur",    /*  17 Turkish */
    "hrv",    /*  18 Croatian */
    "chi",    /*  19 Traditional Chinese */
    "urd",    /*  20 Urdu */
    "hin",    /*  21 Hindi */
    "tha",    /*  22 Thai */
    "kor",    /*  23 Korean */
    "lit",    /*  24 Lithuanian */
    "pol",    /*  25 Polish */
    "hun",    /*  26 Hungarian */
    "est",    /*  27 Estonian */
    "lav",    /*  28 Latvian */
    "smi",    /*  29 Sami */
    "fao",    /*  30 Faroese */
    "per",    /*  31 Farsi */
    "rus",    /*  32 Russian */
    "chi",    /*  33 Simplified Chinese */
    "dut",    /*  34 Flemish */
    "gle",    /*  35 Irish */
    "alb",    /*  36 Albanian */
    "rum",    /*  37 Romanian */
    "cze",    /*  38 Czech */
    "slo",    /*  39 Slovak */
    "slv",    /*  40 Slovenian */
    "yid",    /*  41 Yiddish */
    "srp",    /*  42 Serbian */
    "mac",    /*  43 Macedonian */
    "bul",    /*  44 Bulgarian */
    "ukr",    /*  45 Ukrainian */
    "bel",    /*  46 Belarusian */
    "uzb",    /*  47 Uzbek */
    "kaz",    /*  48 Kazakh */
    "aze",    /*  49 Azerbaijani */
    "aze",    /*  50 AzerbaijanAr */
    "arm",    /*  51 Armenian */
    "geo",    /*  52 Georgian */
    "rum",    /*  53 Moldavian */
    "kir",    /*  54 Kirghiz */
    "tgk",    /*  55 Tajiki */
    "tuk",    /*  56 Turkmen */
    "mon",    /*  57 Mongolian */
    "mon",    /*  58 MongolianCyr */
    "pus",    /*  59 Pashto */
    "kur",    /*  60 Kurdish */
    "kas",    /*  61 Kashmiri */
    "snd",    /*  62 Sindhi */
    "tib",    /*  63 Tibetan */
    "nep",    /*  64 Nepali */
    "san",    /*  65 Sanskrit */
    "mar",    /*  66 Marathi */
    "ben",    /*  67 Bengali */
    "asm",    /*  68 Assamese */
    "guj",    /*  69 Gujarati */
    "pan",    /*  70 Punjabi */
    "ori",    /*  71 Oriya */
    "mal",    /*  72 Malayalam */
    "kan",    /*  73 Kannada */
    "tam",    /*  74 Tamil */
    "tel",    /*  75 Telugu */
    "sin",    /*  76 Sinhala */
    "bur",    /*  77 Burmese */
    "khm",    /*  78 Khmer */
    "lao",    /*  79 Lao */
    "vie",    /*  80 Vietnamese */
    "ind",    /*  81 Indonesian */
    "tgl",    /*  82 Tagalog */
    "may",    /*  83 MalayRoman */
    "may",    /*  84 MalayArabic */
    "amh",    /*  85 Amharic */
    "tir",    /*  86 Tigrinya */
    "orm",    /*  87 Galla (Oromo) */
    "som",    /*  88 Somali */
    "swa",    /*  89 Swahili */
    "kin",    /*  90 Kinyarwanda */
    "run",    /*  91 Rundi */
    "nya",    /*  92 Nyanja */
    "mlg",    /*  93 Malagasy */
    "epo",    /*  94 Esperanto */
       "",    /*  95  */
       "",    /*  96  */
       "",    /*  97  */
       "",    /*  98  */
       "",    /*  99  */
       "",    /* 100  */
       "",    /* 101  */
       "",    /* 102  */
       "",    /* 103  */
       "",    /* 104  */
       "",    /* 105  */
       "",    /* 106  */
       "",    /* 107  */
       "",    /* 108  */
       "",    /* 109  */
       "",    /* 110  */
       "",    /* 111  */
       "",    /* 112  */
       "",    /* 113  */
       "",    /* 114  */
       "",    /* 115  */
       "",    /* 116  */
       "",    /* 117  */
       "",    /* 118  */
       "",    /* 119  */
       "",    /* 120  */
       "",    /* 121  */
       "",    /* 122  */
       "",    /* 123  */
       "",    /* 124  */
       "",    /* 125  */
       "",    /* 126  */
       "",    /* 127  */
    "wel",    /* 128 Welsh */
    "baq",    /* 129 Basque */
    "cat",    /* 130 Catalan */
    "lat",    /* 131 Latin */
    "que",    /* 132 Quechua */
    "grn",    /* 133 Guarani */
    "aym",    /* 134 Aymara */
    "tat",    /* 135 Tatar */
    "uig",    /* 136 Uighur */
    "dzo",    /* 137 Dzongkha */
    "jav",    /* 138 JavaneseRom */
    /* 139-151 come from Apple's Script Manager constants in Script.h. */
    "sun",    /* 139 SundaneseRom */
    "glg",    /* 140 Galician */
    "afr",    /* 141 Afrikaans */
    "bre",    /* 142 Breton */
    "iku",    /* 143 Inuktitut */
    "gla",    /* 144 ScottishGaelic */
    "glv",    /* 145 ManxGaelic */
    "gle",    /* 146 IrishGaelicScript */
    "ton",    /* 147 Tongan */
    "grc",    /* 148 GreekAncient */
    "kal",    /* 149 Greenlandic */
    "aze",    /* 150 AzerbaijanRoman */
    "nno",    /* 151 Nynorsk */
};

int ff_mov_pack_lang(const char lang[4])
{
    const char *term;
    size_t len = strspn(lang, "abcdefghijklmnopqrstuvwxyz");

    if ((len != 2 && len != 3) || lang[len])
        return -1;
    /* Normalize two-letter and bibliographic codes to terminology codes. */
    if ((term = ff_convert_lang_to(lang, AV_LANG_ISO639_2_TERM)))
        lang = term;
    /* Normalize retired ISO 639-2 codes from existing metadata. */
    else if (!strcmp(lang, "jaw"))
        lang = "jav";
    else if (!strcmp(lang, "scc"))
        lang = "srp";
    else if (!strcmp(lang, "scr"))
        lang = "hrv";
    else if (!strcmp(lang, "mol"))
        lang = "ron";
    /* assigned (cnr, zgh) or local use (qaa-qtz) codes, unknown to avlanguage.c */
    else if (len != 3 || (strcmp(lang, "cnr") && strcmp(lang, "zgh") &&
                         (strcmp(lang, "qaa") < 0 || strcmp(lang, "qtz") > 0)))
        return -1;
    return (lang[0] - 0x60) << 10 | (lang[1] - 0x60) << 5 | (lang[2] - 0x60);
}

int ff_mov_lang_to_iso639(unsigned code, char to[4])
{
    int i;
    memset(to, 0, 4);
    /* is it the mangled iso code? */
    /* see http://www.geocities.com/xhelmboyx/quicktime/formats/mp4-layout.txt */
    if (code >= 0x400 && code != 0x7fff) {
        const char *bibl;

        for (i = 2; i >= 0; i--) {
            to[i] = 0x60 + (code & 0x1f);
            code >>= 5;
        }
        bibl = ff_convert_lang_to(to, AV_LANG_ISO639_2_BIBL);
        if (bibl)
            memcpy(to, bibl, 4);
        return 1;
    }
    /* old fashion apple lang code */
    if (code >= FF_ARRAY_ELEMS(mov_mdhd_language_map))
        return 0;
    if (!mov_mdhd_language_map[code][0])
        return 0;
    memcpy(to, mov_mdhd_language_map[code], 4);
    return 1;
}

int ff_mp4_read_descr_len(AVIOContext *pb)
{
    int len = 0;
    int count = 4;
    while (count--) {
        int c = avio_r8(pb);
        len = (len << 7) | (c & 0x7f);
        if (!(c & 0x80))
            break;
    }
    return len;
}

int ff_mp4_read_descr(void *logctx, AVIOContext *pb, int *tag)
{
    int len;
    *tag = avio_r8(pb);
    len = ff_mp4_read_descr_len(pb);
    av_log(logctx, AV_LOG_TRACE, "MPEG-4 description: tag=0x%02x len=%d\n", *tag, len);
    return len;
}

void ff_mp4_parse_es_descr(AVIOContext *pb, int *es_id)
{
     int flags;
     if (es_id) *es_id = avio_rb16(pb);
     else                avio_rb16(pb);
     flags = avio_r8(pb);
     if (flags & 0x80) //streamDependenceFlag
         avio_rb16(pb);
     if (flags & 0x40) { //URL_Flag
         int len = avio_r8(pb);
         avio_skip(pb, len);
     }
     if (flags & 0x20) //OCRstreamFlag
         avio_rb16(pb);
}

static const AVCodecTag mp4_audio_types[] = {
    { AV_CODEC_ID_MP3ON4, AOT_PS   }, /* old mp3on4 draft */
    { AV_CODEC_ID_MP1,    AOT_L1   }, /* layer 1, one frame per AU */
    { AV_CODEC_ID_MP2,    AOT_L2   }, /* layer 2, one frame per AU */
    { AV_CODEC_ID_MP3ON4, AOT_L3   }, /* layer 3, mp3_channel_elements */
    { AV_CODEC_ID_MP4ALS, AOT_ALS  }, /* MPEG-4 ALS */
    { AV_CODEC_ID_NONE,   AOT_NULL },
};

int ff_mp4_read_dec_config_descr(void *logctx, AVStream *st, AVIOContext *pb)
{
    enum AVCodecID codec_id;
    int len, tag;
    int ret;
    int object_type_id = avio_r8(pb);
    avio_r8(pb); /* stream type */
    avio_rb24(pb); /* buffer size db */
    avio_rb32(pb); /* rc_max_rate */

    st->codecpar->bit_rate = avio_rb32(pb); /* avg bitrate */

    codec_id= ff_codec_get_id(ff_mp4_obj_type, object_type_id);
    if (codec_id)
        st->codecpar->codec_id = codec_id;
    av_log(logctx, AV_LOG_TRACE, "esds object type id 0x%02x\n", object_type_id);
    len = ff_mp4_read_descr(logctx, pb, &tag);
    if (tag == MP4DecSpecificDescrTag) {
        av_log(logctx, AV_LOG_TRACE, "Specific MPEG-4 header len=%d\n", len);
        /* As per 14496-3:2009 9.D.2.2, No decSpecificInfo is defined
           for MPEG-1 Audio or MPEG-2 Audio; MPEG-2 AAC excluded. */
        if (object_type_id == 0x69 || object_type_id == 0x6b)
            return 0;
        if (!len || (uint64_t)len > (1<<30))
            return AVERROR_INVALIDDATA;
        if ((ret = ff_get_extradata(logctx, st->codecpar, pb, len)) < 0)
            return ret;
        if (st->codecpar->codec_id == AV_CODEC_ID_AAC) {
            MPEG4AudioConfig cfg = {0};
            ret = avpriv_mpeg4audio_get_config2(&cfg, st->codecpar->extradata,
                                                st->codecpar->extradata_size, 1, logctx);
            if (ret < 0)
                return ret;
            if (cfg.ps == 1)
                cfg.channels = 2;
            /* For an unresolved PCE, retain a layout but not a bare count. */
            if ((cfg.channels > 0 || st->codecpar->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) &&
                cfg.channels != st->codecpar->ch_layout.nb_channels) {
                av_channel_layout_uninit(&st->codecpar->ch_layout);
                st->codecpar->ch_layout.order = AV_CHANNEL_ORDER_UNSPEC;
                st->codecpar->ch_layout.nb_channels = cfg.channels;
            }
            if (cfg.object_type == 29 && cfg.sampling_index < 3) // old mp3on4
                st->codecpar->sample_rate = ff_mpa_freq_tab[cfg.sampling_index];
            else if (cfg.ext_sample_rate)
                st->codecpar->sample_rate = cfg.ext_sample_rate;
            else
                st->codecpar->sample_rate = cfg.sample_rate;
            if (!(st->codecpar->codec_id = ff_codec_get_id(mp4_audio_types,
                                                        cfg.object_type)))
                st->codecpar->codec_id = AV_CODEC_ID_AAC;
            switch (cfg.object_type) {
            case AOT_AAC_MAIN:
            case AOT_AAC_LC:
            case AOT_AAC_SSR:
            case AOT_AAC_LTP:
            case AOT_ER_AAC_LC:
            case AOT_ER_AAC_LD:
            case AOT_ER_AAC_ELD:
            case AOT_USAC:
                st->codecpar->frame_size = ff_mpeg4audio_frame_length(&cfg);
                break;
            case AOT_L1:
            case AOT_L2:
                /* Access units are plain frames, the AudioSpecificConfig
                 * is not their extradata. */
                st->codecpar->frame_size = av_get_audio_frame_duration2(st->codecpar, 0);
                av_freep(&st->codecpar->extradata);
                st->codecpar->extradata_size = 0;
                break;
            }
            av_log(logctx, AV_LOG_TRACE, "mp4a config channels %d obj %d ext obj %d "
                    "sample rate %d ext sample rate %d frame_length %d\n", cfg.channels,
                    cfg.object_type, cfg.ext_object_type,
                    cfg.sample_rate, cfg.ext_sample_rate,
                    cfg.frame_length);
        }
    }
    return 0;
}

int ff_amr_write_config_atom(AVIOContext *pb,
                             enum AVCodecID codec_id,
                             int quicktime)
{
    avio_wb32(pb, FF_AMR_CONFIG_ATOM_SIZE);
    /* Apple's layout uses samr for either codec. */
    avio_write(pb, quicktime ? "samr" : "damr", 4);
    avio_write(pb, "FFMP", 4);
    avio_w8(pb, 0); /* decoder version */
    /* All modes and comfort noise frames, per 3GPP TS 26.244, 6.7. */
    avio_wb16(pb, codec_id == AV_CODEC_ID_AMR_WB ? 0x83FF : 0x81FF);
    avio_w8(pb, 0); /* mode change period (no restriction) */
    avio_w8(pb, 1); /* frames per sample */
    return FF_AMR_CONFIG_ATOM_SIZE;
}

int ff_amr_check_frame_block(enum AVCodecID codec_id,
                             const uint8_t *buf, int size,
                             int channels)
{
    if (channels < 1)
        return AVERROR_INVALIDDATA;

    for (int ch = 0; ch < channels; ch++) {
        int frame;

        if (size <= 0)
            return AVERROR_INVALIDDATA;
        frame = ff_amr_frame_size(codec_id, *buf >> 3);
        if (!frame)
            return AVERROR_INVALIDDATA;
        if (frame > size)
            return codec_id == AV_CODEC_ID_AMR_NB && ch == channels - 1
                   ? 0 : AVERROR_INVALIDDATA;
        buf += frame;
        size -= frame;
    }
    return size ? AVERROR_PATCHWELCOME : 0;
}

static int is_flac_streaminfo(const uint8_t *header)
{
    int type, size;

    flac_parse_block_header(header, NULL, &type, &size);
    return type == FLAC_METADATA_TYPE_STREAMINFO && size == FLAC_STREAMINFO_SIZE;
}

const uint8_t *ff_isom_flac_streaminfo(const uint8_t *data, int64_t size)
{
    if (!data || size < FLAC_STREAMINFO_SIZE)
        return NULL;
    if (memcmp(data, "fLaC", 4))
        return size == FLAC_STREAMINFO_SIZE ? data : NULL;
    if (size < 8 + FLAC_STREAMINFO_SIZE || !is_flac_streaminfo(data + 4))
        return NULL;
    return data + 8;
}

int ff_isom_read_dfla(void *logctx, AVCodecParameters *par, AVIOContext *pb, int64_t size)
{
    uint8_t header[8];
    int ret;

    if (size < 8 + FLAC_STREAMINFO_SIZE)
        return AVERROR_INVALIDDATA;
    if ((ret = ffio_read_size(pb, header, sizeof(header))) < 0)
        return ret;
    if (header[0] || !is_flac_streaminfo(header + 4)) {
        av_log(logctx, AV_LOG_ERROR, "Invalid FLAC configuration box\n");
        return AVERROR_INVALIDDATA;
    }
    if ((ret = ff_get_extradata(logctx, par, pb, FLAC_STREAMINFO_SIZE)) < 0)
        return ret;
    if (!(header[4] & 0x80))
        av_log(logctx, AV_LOG_WARNING, "non-STREAMINFO FLACMetadataBlock(s) ignored\n");
    return 0;
}

int ff_isom_write_dfla(AVIOContext *pb, const uint8_t *streaminfo)
{
    const int size = FLAC_STREAMINFO_SIZE;

    avio_wb32(pb, 16 + size);
    avio_wl32(pb, MKTAG('d', 'f', 'L', 'a'));
    avio_wb32(pb, 0); /* version and flags */
    avio_w8(pb, 0x80 | FLAC_METADATA_TYPE_STREAMINFO); /* last metadata block */
    avio_wb24(pb, size);
    avio_write(pb, streaminfo, size);
    return 16 + size;
}

typedef struct MovChannelLayout {
    int64_t  channel_layout;
    uint32_t layout_tag;
} MovChannelLayout;

static const MovChannelLayout mov_channel_layout[] = {
    { AV_CH_LAYOUT_MONO,                         (100<<16) | 1}, // kCAFChannelLayoutTag_Mono
    { AV_CH_LAYOUT_STEREO,                       (101<<16) | 2}, // kCAFChannelLayoutTag_Stereo
    { AV_CH_LAYOUT_STEREO,                       (102<<16) | 2}, // kCAFChannelLayoutTag_StereoHeadphones
    { AV_CH_LAYOUT_2_1,                          (131<<16) | 3}, // kCAFChannelLayoutTag_ITU_2_1
    { AV_CH_LAYOUT_QUAD,                         (132<<16) | 4}, // kCAFChannelLayoutTag_ITU_2_2
    { AV_CH_LAYOUT_2_2,                          (132<<16) | 4}, // kCAFChannelLayoutTag_ITU_2_2
    { AV_CH_LAYOUT_QUAD,                         (108<<16) | 4}, // kCAFChannelLayoutTag_Quadraphonic
    { AV_CH_LAYOUT_SURROUND,                     (113<<16) | 3}, // kCAFChannelLayoutTag_MPEG_3_0_A
    { AV_CH_LAYOUT_4POINT0,                      (115<<16) | 4}, // kCAFChannelLayoutTag_MPEG_4_0_A
    { AV_CH_LAYOUT_5POINT0_BACK,                 (117<<16) | 5}, // kCAFChannelLayoutTag_MPEG_5_0_A
    { AV_CH_LAYOUT_5POINT0,                      (117<<16) | 5}, // kCAFChannelLayoutTag_MPEG_5_0_A
    { AV_CH_LAYOUT_5POINT1_BACK,                 (121<<16) | 6}, // kCAFChannelLayoutTag_MPEG_5_1_A
    { AV_CH_LAYOUT_5POINT1,                      (121<<16) | 6}, // kCAFChannelLayoutTag_MPEG_5_1_A
    { AV_CH_LAYOUT_7POINT1,                      (189<<16) | 8}, // kCAFChannelLayoutTag_WAVE_7_1
    { AV_CH_LAYOUT_7POINT1_WIDE,                 (126<<16) | 8}, // kCAFChannelLayoutTag_MPEG_7_1_A
    { AV_CH_LAYOUT_5POINT1_BACK|AV_CH_LAYOUT_STEREO_DOWNMIX, (130<<16) | 8}, // kCAFChannelLayoutTag_SMPTE_DTV
    { AV_CH_LAYOUT_2POINT1,                      (133<<16) | 3}, // kCAFChannelLayoutTag_DVD_4
    { AV_CH_LAYOUT_2_1|AV_CH_LOW_FREQUENCY,      (134<<16) | 4}, // kCAFChannelLayoutTag_DVD_5
    { AV_CH_LAYOUT_QUAD|AV_CH_LOW_FREQUENCY,     (135<<16) | 4}, // kCAFChannelLayoutTag_DVD_6
    { AV_CH_LAYOUT_2_2|AV_CH_LOW_FREQUENCY,      (135<<16) | 4}, // kCAFChannelLayoutTag_DVD_6
    { AV_CH_LAYOUT_3POINT1,                      (136<<16) | 4}, // kCAFChannelLayoutTag_DVD_10
    { AV_CH_LAYOUT_4POINT1,                      (137<<16) | 5}, // kCAFChannelLayoutTag_DVD_11
    { 0, 0},
};

void ff_mov_write_chan(AVIOContext *pb, int64_t channel_layout)
{
    const MovChannelLayout *layouts;
    uint32_t layout_tag = 0;

    for (layouts = mov_channel_layout; layouts->channel_layout; layouts++)
        if (channel_layout == layouts->channel_layout) {
            layout_tag = layouts->layout_tag;
            break;
        }

    if (layout_tag) {
        avio_wb32(pb, layout_tag); // mChannelLayoutTag
        avio_wb32(pb, 0);          // mChannelBitmap
    } else {
        avio_wb32(pb, 0x10000);    // kCAFChannelLayoutTag_UseChannelBitmap
        avio_wb32(pb, channel_layout);
    }
    avio_wb32(pb, 0);              // mNumberChannelDescriptions
}

static const struct MP4TrackKindValueMapping dash_role_map[] = {
    { AV_DISPOSITION_HEARING_IMPAIRED|AV_DISPOSITION_CAPTIONS,
        "caption" },
    { AV_DISPOSITION_COMMENT,
        "commentary" },
    { AV_DISPOSITION_VISUAL_IMPAIRED|AV_DISPOSITION_DESCRIPTIONS,
        "description" },
    { AV_DISPOSITION_DUB,
        "dub" },
    { AV_DISPOSITION_FORCED,
        "forced-subtitle" },
    { 0, NULL }
};

const struct MP4TrackKindMapping ff_mov_track_kind_table[] = {
    { "urn:mpeg:dash:role:2011", dash_role_map },
    { 0, NULL }
};

#if CONFIG_MOV_DEMUXER || CONFIG_MOV_MUXER
/* An audio sample entry may have only 16 bits for the sample rate.
 * Prefer the full rate in its codec configuration when available. */
int ff_mov_audio_sample_rate(const AVCodecParameters *par)
{
    const uint8_t *data = par->extradata;
    int size = par->extradata_size;
    unsigned rate = 0;

    switch (par->codec_id) {
    case AV_CODEC_ID_ALAC:
        if (size >= 36)
            rate = AV_RB32(data + 32);
        break;
    case AV_CODEC_ID_FLAC:
        if (size == FLAC_STREAMINFO_SIZE)
            rate = AV_RB24(data + 10) >> 4;
        break;
    case AV_CODEC_ID_VORBIS: {
        const uint8_t *headers[3];
        int sizes[3];

        if (avpriv_split_xiph_headers(data, size, 30, headers, sizes) >= 0 &&
            sizes[0] >= 30 && !memcmp(headers[0], "\x01vorbis", 7))
            rate = AV_RL32(headers[0] + 12);
        break;
    }
    }
    return rate && rate <= INT_MAX ? rate : par->sample_rate;
}

/**
 * @return the decoded length of a DTS packet from its core frame header, or
 *         0 without one
 */
static int dts_packet_samples(int rate, const AVPacket *pkt)
{
    uint8_t hdr[DCA_CORE_FRAME_HEADER_SIZE + AV_INPUT_BUFFER_PADDING_SIZE] = { 0 };
    DCACoreFrameHeader h;
    int ret;

    if (pkt->size < DCA_CORE_FRAME_HEADER_SIZE)
        return 0;
    ret = avpriv_dca_convert_bitstream(pkt->data, DCA_CORE_FRAME_HEADER_SIZE,
                                       hdr, DCA_CORE_FRAME_HEADER_SIZE);
    if (ret < 0 || avpriv_dca_parse_core_frame_header(&h, hdr, ret) < 0)
        return 0;
    // The decoder can output an extension such as X96 at another rate than
    // the core's. A core at the stream rate is assumed to decode at it.
    if (ff_dca_sample_rates[h.sr_code] != rate)
        return 0;
    return h.npcmblocks * DCA_PCMBLOCK_SAMPLES;
}

static int64_t amr_packet_samples(const AVCodecParameters *par, const AVPacket *pkt)
{
    int64_t samples = 0;
    int frame_samples = par->codec_id == AV_CODEC_ID_AMR_NB ? 160 : 320;

    for (int pos = 0; pos < pkt->size; ) {
        int bytes = ff_amr_frame_size(par->codec_id, pkt->data[pos] >> 3);
        if (!bytes || bytes > pkt->size - pos)
            return 0;
        pos += bytes;
        samples += frame_samples;
    }
    return samples;
}

static int64_t eac3_packet_samples(const AVPacket *pkt)
{
    AC3HeaderInfo header, *hdr = &header;
    int64_t samples = 0;

    for (int pos = 0; pos < pkt->size; pos += header.frame_size) {
        int remaining = pkt->size - pos;
        int bits;

        if (remaining < 7)
            return 0;
        bits = avpriv_ac3_parse_header(&hdr, pkt->data + pos, remaining);
        if (bits < 0 || header.frame_size > remaining || bits > 8 * header.frame_size)
            return 0;

        /* Dependent substreams add channels at the same time position. */
        if (header.frame_type != EAC3_FRAME_TYPE_DEPENDENT)
            samples += header.num_blocks * AC3_BLOCK_SIZE;
    }
    return samples;
}
#endif

static int flac_frame_samples(const uint8_t *buf, int size)
{
    int code, pos = 5;

    if (size < 7)
        return 0;
    code = buf[2] >> 4;
    if (code == 6 || code == 7) {
        /* The block size follows the coded number. */
        for (int i = 0x40; buf[4] & 0x80 && buf[4] & i; i >>= 1)
            pos++;
        if (pos + 2 > size)
            return 0;
        return (code == 6 ? buf[pos] : AV_RB16(buf + pos)) + 1;
    }
    if (code >= 8)
        return 256 << (code - 8);
    return code >= 2 ? 576 << (code - 2) : code ? 192 : 0;
}

static int64_t alac_frame_samples(const uint8_t *buf, int size,
                                  const uint8_t *cookie, int cookie_size)
{
    uint32_t max;

    if (size < 7 || cookie_size < 16)
        return 0;
    // The decoder rejects a frame longer than the default.
    max = AV_RB32(cookie + 12);
    // The element header can hold the length of a shorter frame.
    return buf[2] & 0x10 ? FFMIN(AV_RB32(buf + 3) >> 1 | (buf[2] & 1U) << 31, max) : max;
}

static int64_t mov_codec_packet_samples(const AVCodecParameters *par, const AVPacket *pkt,
                                        AVVorbisParseContext **vorbis)
{
    switch (par->codec_id) {
#if CONFIG_MOV_DEMUXER || CONFIG_MOV_MUXER
    case AV_CODEC_ID_AMR_NB:
    case AV_CODEC_ID_AMR_WB:
        return amr_packet_samples(par, pkt);
    case AV_CODEC_ID_G723_1: {
        int64_t channels = FFMAX(1, par->ch_layout.nb_channels);
        int64_t samples = 0;

        /* Speech, comfort noise and untransmitted frames differ in size. */
        for (int pos = 0; pos < pkt->size; ) {
            int64_t bytes = channels * frame_size[pkt->data[pos] & 3];
            if (bytes > pkt->size - pos)
                return 0;
            pos += bytes;
            samples += FRAME_LEN;
        }
        return samples;
    }
#endif
#if CONFIG_MOV_DEMUXER || CONFIG_MOV_MUXER || CONFIG_CAF_DEMUXER
    case AV_CODEC_ID_OPUS: {
        int samples = ff_opus_packet_samples(pkt->data, pkt->size);
        return samples > 0 ? av_rescale(samples, par->sample_rate, OPUS_TIMESTAMP_RATE) : 0;
    }
#endif
    case AV_CODEC_ID_FLAC:
        return flac_frame_samples(pkt->data, pkt->size);
    case AV_CODEC_ID_ALAC:
        return alac_frame_samples(pkt->data, pkt->size, par->extradata, par->extradata_size);
#if CONFIG_MOV_DEMUXER || CONFIG_MOV_MUXER
    case AV_CODEC_ID_EAC3:
        return eac3_packet_samples(pkt);
    case AV_CODEC_ID_DTS:
        /* The frame size from ddts takes precedence over the core. */
        return par->frame_size > 0 ? par->frame_size : dts_packet_samples(par->sample_rate, pkt);
    case AV_CODEC_ID_VORBIS: {
        int samples, flags = 0;

        if (!vorbis || !*vorbis)
            return 0;
        samples = av_vorbis_parse_frame_flags(*vorbis, pkt->data, pkt->size, &flags);
        /* In-band headers can replace the sample description's setup. */
        if (flags & (VORBIS_FLAG_HEADER | VORBIS_FLAG_SETUP))
            av_vorbis_parse_free(vorbis);
        return samples;
    }
#endif
    default:
        return 0;
    }
}

int ff_mov_packet_samples(AVCodecParameters *par, const AVPacket *pkt,
                          AVVorbisParseContext **vorbis)
{
    const uint8_t *info;
    int duration;

    if (pkt) {
        int64_t samples = mov_codec_packet_samples(par, pkt, vorbis);
        if (samples > 0)
            return samples <= INT_MAX ? samples : 0;
    } else if (par->codec_id == AV_CODEC_ID_EAC3) {
        /* MOV assembles six audio blocks per packet. */
        return AC3_FRAME_SIZE;
    } else if (par->codec_id == AV_CODEC_ID_ALAC && par->extradata_size >= 16) {
        uint32_t samples = AV_RB32(par->extradata + 12);
        return samples <= INT_MAX ? samples : 0;
    } else if (par->codec_id == AV_CODEC_ID_FLAC &&
               (info = ff_isom_flac_streaminfo(par->extradata, par->extradata_size))) {
        /* The block size is fixed when the minimum equals the maximum. */
        return AV_RB16(info) == AV_RB16(info + 2) ? AV_RB16(info) : 0;
    }

    /* A bitrate estimate is not a coded sample count for trimming. */
    if (par->codec_id == AV_CODEC_ID_WMAV1 || par->codec_id == AV_CODEC_ID_WMAV2)
        return FFMAX(par->frame_size, 0);

    duration = av_get_audio_frame_duration2(par, pkt ? pkt->size : par->block_align);
    if (!pkt && !duration && par->frame_size > 0)
        return par->frame_size;
    return duration;
}

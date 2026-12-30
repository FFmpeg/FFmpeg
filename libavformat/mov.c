/*
 * MOV demuxer
 * Copyright (c) 2001 Fabrice Bellard
 * Copyright (c) 2009 Baptiste Coudurier <baptiste dot coudurier at gmail dot com>
 *
 * first version by Francois Revol <revol@free.fr>
 * seek function by Gael Chardon <gael.dev@4now.net>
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

#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>

#include "libavutil/attributes.h"
#include "libavutil/bprint.h"
#include "libavutil/channel_layout.h"
#include "libavutil/dovi_meta.h"
#include "libavutil/internal.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/intfloat.h"
#include "libavutil/mathematics.h"
#include "libavutil/avassert.h"
#include "libavutil/avstring.h"
#include "libavutil/dict.h"
#include "libavutil/display.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"
#include "libavutil/aes.h"
#include "libavutil/aes_ctr.h"
#include "libavutil/gain_map.h"
#include "libavutil/pixdesc.h"
#include "libavutil/sha.h"
#include "libavutil/spherical.h"
#include "libavutil/stereo3d.h"
#include "libavutil/timecode.h"
#include "libavutil/uuid.h"
#include "libavcodec/ac3tab.h"
#include "libavcodec/exif.h"
#include "libavcodec/hevc/hevc.h"
#include "libavcodec/mpeg4audio.h"
#include "libavcodec/mpegaudiodata.h"
#include "libavcodec/mpegaudiodecheader.h"
#include "libavcodec/mlp_parse.h"
#include "libavcodec/h264.h"
#include "libavcodec/parser.h"
#include "avformat.h"
#include "internal.h"
#include "packet_internal.h"
#include "avio_internal.h"
#include "demux.h"
#include "dvdclut.h"
#include "iamf_parse.h"
#include "iamf_reader.h"
#include "dovi_isom.h"
#include "riff.h"
#include "isom.h"
#include "libavcodec/get_bits.h"
#include "libavcodec/opus/parse.h"
#include "libavcodec/opus/tab.h"
#include "libavcodec/vorbis_parser.h"
#include "id3v1.h"
#include "mov_chan.h"
#include "nal.h"
#include "replaygain.h"

#if CONFIG_ZLIB
#include <zlib.h>
#endif

#include "qtpalette.h"

/* those functions parse an atom */
/* links atom IDs to parse functions */
typedef struct MOVParseTableEntry {
    uint32_t type;
    int (*parse)(MOVContext *ctx, AVIOContext *pb, MOVAtom atom);
} MOVParseTableEntry;

static int mov_read_default(MOVContext *c, AVIOContext *pb, MOVAtom atom);
static int mov_read_mfra(MOVContext *c, AVIOContext *f);
static void mov_free_stream_context(AVFormatContext *s, AVStream *st);

static int mov_metadata_track_or_disc_number(MOVContext *c, AVIOContext *pb,
                                             unsigned len, const char *key)
{
    char buf[16];

    short current, total = 0;
    avio_rb16(pb); // unknown
    current = avio_rb16(pb);
    if (len >= 6)
        total = avio_rb16(pb);
    if (!total)
        snprintf(buf, sizeof(buf), "%d", current);
    else
        snprintf(buf, sizeof(buf), "%d/%d", current, total);
    c->fc->event_flags |= AVFMT_EVENT_FLAG_METADATA_UPDATED;
    av_dict_set(&c->fc->metadata, key, buf, 0);

    return 0;
}

static int mov_metadata_int8_bypass_padding(MOVContext *c, AVIOContext *pb,
                                            unsigned len, const char *key)
{
    /* bypass padding bytes */
    avio_r8(pb);
    avio_r8(pb);
    avio_r8(pb);

    c->fc->event_flags |= AVFMT_EVENT_FLAG_METADATA_UPDATED;
    av_dict_set_int(&c->fc->metadata, key, avio_r8(pb), 0);

    return 0;
}

static int mov_metadata_int8_no_padding(MOVContext *c, AVIOContext *pb,
                                        unsigned len, const char *key)
{
    c->fc->event_flags |= AVFMT_EVENT_FLAG_METADATA_UPDATED;
    av_dict_set_int(&c->fc->metadata, key, avio_r8(pb), 0);

    return 0;
}

static int mov_metadata_gnre(MOVContext *c, AVIOContext *pb,
                             unsigned len, const char *key)
{
    short genre;

    avio_r8(pb); // unknown

    genre = avio_r8(pb);
    if (genre < 1 || genre > ID3v1_GENRE_MAX)
        return 0;
    c->fc->event_flags |= AVFMT_EVENT_FLAG_METADATA_UPDATED;
    av_dict_set(&c->fc->metadata, key, ff_id3v1_genre_str[genre-1], 0);

    return 0;
}

static const uint32_t mac_to_unicode[128] = {
    0x00C4,0x00C5,0x00C7,0x00C9,0x00D1,0x00D6,0x00DC,0x00E1,
    0x00E0,0x00E2,0x00E4,0x00E3,0x00E5,0x00E7,0x00E9,0x00E8,
    0x00EA,0x00EB,0x00ED,0x00EC,0x00EE,0x00EF,0x00F1,0x00F3,
    0x00F2,0x00F4,0x00F6,0x00F5,0x00FA,0x00F9,0x00FB,0x00FC,
    0x2020,0x00B0,0x00A2,0x00A3,0x00A7,0x2022,0x00B6,0x00DF,
    0x00AE,0x00A9,0x2122,0x00B4,0x00A8,0x2260,0x00C6,0x00D8,
    0x221E,0x00B1,0x2264,0x2265,0x00A5,0x00B5,0x2202,0x2211,
    0x220F,0x03C0,0x222B,0x00AA,0x00BA,0x03A9,0x00E6,0x00F8,
    0x00BF,0x00A1,0x00AC,0x221A,0x0192,0x2248,0x2206,0x00AB,
    0x00BB,0x2026,0x00A0,0x00C0,0x00C3,0x00D5,0x0152,0x0153,
    0x2013,0x2014,0x201C,0x201D,0x2018,0x2019,0x00F7,0x25CA,
    0x00FF,0x0178,0x2044,0x20AC,0x2039,0x203A,0xFB01,0xFB02,
    0x2021,0x00B7,0x201A,0x201E,0x2030,0x00C2,0x00CA,0x00C1,
    0x00CB,0x00C8,0x00CD,0x00CE,0x00CF,0x00CC,0x00D3,0x00D4,
    0xF8FF,0x00D2,0x00DA,0x00DB,0x00D9,0x0131,0x02C6,0x02DC,
    0x00AF,0x02D8,0x02D9,0x02DA,0x00B8,0x02DD,0x02DB,0x02C7,
};

static int mov_read_mac_string(MOVContext *c, AVIOContext *pb, int len,
                               char *dst, int dstlen)
{
    char *p = dst;
    char *end = dst+dstlen-1;
    int i;

    for (i = 0; i < len; i++) {
        uint8_t t, c = avio_r8(pb);

        if (p >= end)
            continue;

        if (c < 0x80)
            *p++ = c;
        else if (p < end)
            PUT_UTF8(mac_to_unicode[c-0x80], t, if (p < end) *p++ = t;);
    }
    *p = 0;
    return p - dst;
}

static void mov_read_compressor_name(AVIOContext *pb, int prefer_utf8,
                                     char dst[3 * 31 + 1])
{
    uint8_t field[32] = { 0 }, byte;
    const uint8_t *p = field + 1, *end;
    int size = avio_read(pb, field, sizeof(field));
    int len = FFMIN(field[0], sizeof(field) - 1);
    int32_t cp;

    if (size <= len)
        return;
    end = p + len;
    if (prefer_utf8) {
        while (p < end)
            if (av_utf8_decode(&cp, &p, end, AV_UTF8_FLAG_ACCEPT_NON_CHARACTERS) < 0)
                goto mac_roman;
        memcpy(dst, field + 1, len);
        dst[len] = 0;
        return;
    }
mac_roman:
    for (p = field + 1; p < end; p++)
        PUT_UTF8(*p < 0x80 ? *p : mac_to_unicode[*p - 0x80], byte, *dst++ = byte;);
    *dst = 0;
}

/**
 * Get the requested item.
 */
static HEIFItem *get_heif_item(MOVContext *c, unsigned id)
{
    HEIFItem *item = NULL;

    for (int i = 0; i < c->nb_heif_item; i++) {
        if (!c->heif_item[i] || c->heif_item[i]->item_id != id)
            continue;

        item = c->heif_item[i];
        break;
    }

    return item;
}

/**
 * Get the current stream in the parsing process. This can either be the
 * stream of the trak being parsed, or the stream referenced by an item.
 * Returns NULL when neither a trak nor an item is being parsed.
 */
static AVStream *get_curr_st(MOVContext *c)
{
    AVStream *st = NULL;
    HEIFItem *item;

    if (c->fc->nb_streams < 1)
        return NULL;

    if (c->cur_item_id == -1) {
        if (c->trak_index < 0) {
            av_log(c->fc, AV_LOG_WARNING, "Sample description atom outside TRAK\n");
            return NULL;
        }
        return c->fc->streams[c->fc->nb_streams-1];
    }

    item = get_heif_item(c, c->cur_item_id);
    if (item)
        st = item->st;

    return st;
}

static int mov_read_covr(MOVContext *c, AVIOContext *pb, int type, int len)
{
    AVStream *st;
    MOVStreamContext *sc;
    enum AVCodecID id;
    int ret;

    switch (type) {
    case 0xd:  id = AV_CODEC_ID_MJPEG; break;
    case 0xe:  id = AV_CODEC_ID_PNG;   break;
    case 0x1b: id = AV_CODEC_ID_BMP;   break;
    default:
        av_log(c->fc, AV_LOG_WARNING, "Unknown cover type: 0x%x.\n", type);
        avio_skip(pb, len);
        return 0;
    }

    sc = av_mallocz(sizeof(*sc));
    if (!sc)
        return AVERROR(ENOMEM);
    ret = ff_add_attached_pic(c->fc, NULL, pb, NULL, len);
    if (ret < 0) {
        av_free(sc);
        return ret;
    }
    st = c->fc->streams[c->fc->nb_streams - 1];
    st->priv_data = sc;
    sc->id = st->id;
    sc->refcount = 1;

    if (st->attached_pic.size >= 8 && id != AV_CODEC_ID_BMP) {
        if (AV_RB64(st->attached_pic.data) == 0x89504e470d0a1a0a) {
            id = AV_CODEC_ID_PNG;
        } else {
            id = AV_CODEC_ID_MJPEG;
        }
    }
    st->codecpar->codec_id   = id;

    return 0;
}

static int mov_metadata_loci(MOVContext *c, AVIOContext *pb, unsigned len)
{
    char language[4] = { 0 };
    /* Keep the 99-byte limit plus a byte to check the UTF-8 boundary. */
    char buf[200], place[101];
    size_t prefix_len;
    uint16_t langcode = 0;
    int32_t longitude, latitude, altitude;
    int64_t lat, lon, alt;
    const char *key = "location";

    if (len < 4 + 2 + 1 + 1 + 4 + 4 + 4) {
        av_log(c->fc, AV_LOG_ERROR, "loci too short\n");
        return AVERROR_INVALIDDATA;
    }

    avio_skip(pb, 4); // version+flags
    langcode = avio_rb16(pb);
    ff_mov_lang_to_iso639(langcode, language);
    len -= 6;

    len -= avio_get_str(pb, len, place, sizeof(place));
    prefix_len = av_strnlen(place, sizeof(place) - 2);
    while (prefix_len > 0 && ((uint8_t)place[prefix_len] & 0xc0) == 0x80)
        prefix_len--;
    place[prefix_len] = 0;
    if (len < 1) {
        av_log(c->fc, AV_LOG_ERROR, "place name too long\n");
        return AVERROR_INVALIDDATA;
    }
    avio_skip(pb, 1); // role
    len -= 1;

    if (len < 12) {
        av_log(c->fc, AV_LOG_ERROR,
               "loci too short (%u bytes left, need at least %d)\n", len, 12);
        return AVERROR_INVALIDDATA;
    }
    longitude = avio_rb32(pb);
    latitude  = avio_rb32(pb);
    altitude  = avio_rb32(pb);

    // ISO 6709 string as written by QuickTime, independently of the locale
    lat = llrint(fabs(latitude  * (10000.0 / (1 << 16))));
    lon = llrint(fabs(longitude * (10000.0 / (1 << 16))));
    alt = llrint(fabs(altitude  * (1000.0  / (1 << 16))));
    snprintf(buf, sizeof(buf), "%c%02"PRId64".%04"PRId64"%c%03"PRId64".%04"PRId64
             "%c%03"PRId64".%03"PRId64"/%s",
             latitude  < 0 ? '-' : '+', lat / 10000, lat % 10000,
             longitude < 0 ? '-' : '+', lon / 10000, lon % 10000,
             altitude  < 0 ? '-' : '+', alt / 1000,  alt % 1000, place);

    if (*language && strcmp(language, "und")) {
        char key2[16];
        snprintf(key2, sizeof(key2), "%s-%s", key, language);
        av_dict_set(&c->udta_fallback, key2, buf, 0);
    }
    c->fc->event_flags |= AVFMT_EVENT_FLAG_METADATA_UPDATED;
    return av_dict_set(&c->udta_fallback, key, buf, 0);
}

// 3GPP TS 26.244 user data box or tnam, after its version and flags
static int mov_metadata_3gp(MOVContext *c, AVIOContext *pb, int64_t len,
                            const char *key, AVDictionary **metadata)
{
    char language[4], *str;
    int size, ch, ret;

    c->fc->event_flags |= AVFMT_EVENT_FLAG_METADATA_UPDATED;
    if (!strcmp(key, "date"))
        return len < 2 ? 0 : av_dict_set_int(metadata, key, avio_rb16(pb), 0);

    if (len < 3 || len >= INT_MAX / 2)
        return 0;
    ff_mov_lang_to_iso639(avio_rb16(pb), language);
    len -= 2;

    size = 2 * len + 1;
    str = av_malloc(size);
    if (!str)
        return AVERROR(ENOMEM);
    ch = avio_r8(pb);
    if (ch == 0xFE || ch == 0xFF) { // UTF-16 byte order mark, never in UTF-8
        if (len < 2) {
            av_free(str);
            return 0;
        }
        avio_skip(pb, 1);
        len -= 2 + (ch == 0xFE ? avio_get_str16be(pb, len - 2, str, size)
                               : avio_get_str16le(pb, len - 2, str, size));
    } else {
        str[0] = ch;
        len -= 1 + (ch ? avio_get_str(pb, len - 1, str + 1, size - 1) : 0);
    }

    ret = av_dict_set(metadata, key, str, 0);
    if (ret >= 0 && *language && strcmp(language, "und")) {
        char key2[32];
        snprintf(key2, sizeof(key2), "%s-%s", key, language);
        ret = av_dict_set(metadata, key2, str, 0);
    }
    av_free(str);

    if (ret >= 0 && len > 0 && !strcmp(key, "album")) {
        int track = avio_r8(pb);
        if (track)
            ret = av_dict_set_int(metadata, "track", track, 0);
    }
    return ret;
}

static int mov_metadata_hmmt(MOVContext *c, AVIOContext *pb, unsigned len)
{
    int i, n_hmmt;

    if (len < 2)
        return 0;
    if (c->ignore_chapters)
        return 0;

    n_hmmt = avio_rb32(pb);
    if (n_hmmt > len / 4)
        return AVERROR_INVALIDDATA;
    for (i = 0; i < n_hmmt && !pb->eof_reached; i++) {
        int moment_time = avio_rb32(pb);
        avpriv_new_chapter(c->fc, i, av_make_q(1, 1000), moment_time, AV_NOPTS_VALUE, NULL);
    }
    if (avio_feof(pb))
        return AVERROR_INVALIDDATA;
    return 0;
}

static int mov_read_udta_string(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    char tmp_key[AV_FOURCC_MAX_STRING_SIZE] = {0};
    char key2[32], language[4] = {0};
    char *str = NULL;
    const char *key = NULL;
    uint16_t langcode = 0;
    uint32_t data_type = 0, str_size_alloc;
    uint64_t str_size;
    int (*parse)(MOVContext*, AVIOContext*, unsigned, const char*) = NULL;
    int raw = 0;
    int num = 0;
    int tgp = 0;
    AVDictionary **metadata;

    if (c->trak_index >= 0 && c->trak_index < c->fc->nb_streams)
        metadata = &c->fc->streams[c->trak_index]->metadata;
    else
        metadata = &c->fc->metadata;

    switch (atom.type) {
    case MKTAG( '@','P','R','M'): key = "premiere_version"; raw = 1; break;
    case MKTAG( '@','P','R','Q'): key = "quicktime_version"; raw = 1; break;
    case MKTAG( 'X','M','P','_'):
        if (c->export_xmp) { key = "xmp"; raw = 1; } break;
    case MKTAG( 'a','A','R','T'): key = "album_artist";    break;
    case MKTAG( 'a','k','I','D'): key = "account_type";
        parse = mov_metadata_int8_no_padding; break;
    case MKTAG( 'a','l','b','m'): key = "album"; tgp = 1; break;
    case MKTAG( 'a','p','I','D'): key = "account_id"; break;
    case MKTAG( 'a','u','t','h'): key = "author"; tgp = 1; break;
    case MKTAG( 'c','a','t','g'): key = "category"; break;
    case MKTAG( 'c','p','i','l'): key = "compilation";
        parse = mov_metadata_int8_no_padding; break;
    case MKTAG( 'c','p','r','t'): key = "copyright"; tgp = 1; break;
    case MKTAG( 'd','a','t','e'):
        if (c->trak_index < 0 && !c->itunes_metadata) {
            key = "com.apple.quicktime.creationdate";
            raw = 1;
            metadata = &c->udta_fallback;
        }
        break;
    case MKTAG( 'd','e','s','c'): key = "description"; break;
    case MKTAG( 'd','i','s','k'): key = "disc";
        parse = mov_metadata_track_or_disc_number; break;
    case MKTAG( 'd','s','c','p'): key = "comment"; tgp = 1; break;
    case MKTAG( 'e','g','i','d'): key = "episode_uid";
        parse = mov_metadata_int8_no_padding; break;
    case MKTAG( 'F','I','R','M'): key = "firmware"; raw = 1; break;
    case MKTAG( 'g','n','r','e'): key = "genre"; tgp = 1;
        parse = mov_metadata_gnre; break;
    case MKTAG( 'h','d','v','d'): key = "hd_video";
        parse = mov_metadata_int8_no_padding; break;
    case MKTAG( 'H','M','M','T'):
        return mov_metadata_hmmt(c, pb, atom.size);
    case MKTAG( 'k','e','y','w'): key = "keywords";  break;
    case MKTAG( 'l','d','e','s'): key = "synopsis";  break;
    case MKTAG( 'l','o','c','i'):
        return mov_metadata_loci(c, pb, atom.size);
    case MKTAG( 'm','a','n','u'): key = "make"; break;
    case MKTAG( 'm','o','d','l'): key = "model"; break;
    case MKTAG( 'n','a','m','e'): key = "name"; break;
    case MKTAG( 'p','c','s','t'): key = "podcast";
        parse = mov_metadata_int8_no_padding; break;
    case MKTAG( 'p','e','r','f'): key = "artist"; tgp = 1; break;
    case MKTAG( 'p','g','a','p'): key = "gapless_playback";
        parse = mov_metadata_int8_no_padding; break;
    case MKTAG( 'p','u','r','d'): key = "purchase_date"; break;
    case MKTAG( 'r','t','n','g'): key = "rating";
        parse = mov_metadata_int8_no_padding; break;
    case MKTAG( 's','o','a','a'): key = "sort_album_artist"; break;
    case MKTAG( 's','o','a','l'): key = "sort_album";   break;
    case MKTAG( 's','o','a','r'): key = "sort_artist";  break;
    case MKTAG( 's','o','c','o'): key = "sort_composer"; break;
    case MKTAG( 's','o','n','m'): key = "sort_name";    break;
    case MKTAG( 's','o','s','n'): key = "sort_show";    break;
    case MKTAG( 's','t','i','k'): key = "media_type";
        parse = mov_metadata_int8_no_padding; break;
    case MKTAG( 't','i','t','l'): key = "title"; tgp = 1; break;
    case MKTAG( 't','n','a','m'): key = "title"; tgp = 1; break;
    case MKTAG( 't','r','k','n'): key = "track";
        parse = mov_metadata_track_or_disc_number; break;
    case MKTAG( 't','v','e','n'): key = "episode_id"; break;
    case MKTAG( 't','v','e','s'): key = "episode_sort";
        parse = mov_metadata_int8_bypass_padding; break;
    case MKTAG( 't','v','n','n'): key = "network";   break;
    case MKTAG( 't','v','s','h'): key = "show";      break;
    case MKTAG( 't','v','s','n'): key = "season_number";
        parse = mov_metadata_int8_bypass_padding; break;
    case MKTAG( 'y','r','r','c'): key = "date"; tgp = 1; break;
    case MKTAG(0xa9,'A','R','T'): key = "artist";    break;
    case MKTAG(0xa9,'P','R','D'): key = "producer";  break;
    case MKTAG(0xa9,'a','l','b'): key = "album";     break;
    case MKTAG(0xa9,'a','u','t'): key = "author";    break;
    case MKTAG(0xa9,'c','h','p'): key = "chapter";   break;
    case MKTAG(0xa9,'c','m','t'): key = "comment";   break;
    case MKTAG(0xa9,'c','o','m'): key = "composer";  break;
    case MKTAG(0xa9,'c','p','y'): key = "copyright"; break;
    case MKTAG(0xa9,'d','a','y'): key = "date";      break;
    case MKTAG(0xa9,'d','i','r'): key = "director";  break;
    case MKTAG(0xa9,'d','i','s'): key = "disclaimer"; break;
    case MKTAG(0xa9,'e','d','1'): key = "edit_date"; break;
    case MKTAG(0xa9,'e','n','c'): key = "encoder";   break;
    case MKTAG(0xa9,'f','m','t'): key = "original_format"; break;
    case MKTAG(0xa9,'g','e','n'): key = "genre";     break;
    case MKTAG(0xa9,'g','r','p'): key = "grouping";  break;
    case MKTAG(0xa9,'h','s','t'): key = "host_computer"; break;
    case MKTAG(0xa9,'i','n','f'): key = "comment";   break;
    case MKTAG(0xa9,'l','y','r'): key = "lyrics";    break;
    case MKTAG(0xa9,'m','a','k'): key = "make";      break;
    case MKTAG(0xa9,'m','o','d'): key = "model";     break;
    case MKTAG(0xa9,'n','a','m'): key = "title";     break;
    case MKTAG(0xa9,'o','p','e'): key = "original_artist"; break;
    case MKTAG(0xa9,'p','r','d'): key = "producer";  break;
    case MKTAG(0xa9,'p','r','f'): key = "performers"; break;
    case MKTAG(0xa9,'r','e','q'): key = "playback_requirements"; break;
    case MKTAG(0xa9,'s','r','c'): key = "original_source"; break;
    case MKTAG(0xa9,'s','t','3'): key = "subtitle";  break;
    case MKTAG(0xa9,'s','w','r'): key = "encoder";   break;
    case MKTAG(0xa9,'t','o','o'): key = "encoder";   break;
    case MKTAG(0xa9,'t','r','k'): key = "track";     break;
    case MKTAG(0xa9,'u','r','l'): key = "URL";       break;
    case MKTAG(0xa9,'w','r','n'): key = "warning";   break;
    case MKTAG(0xa9,'w','r','t'): key = "composer";  break;
    case MKTAG(0xa9,'x','y','z'): key = "location";  break;
    }
retry:
    if (c->itunes_metadata && atom.size > 8) {
        int data_size = avio_rb32(pb);
        int tag = avio_rl32(pb);
        if (tag == MKTAG('d','a','t','a') && data_size <= atom.size && data_size >= 16) {
            data_type = avio_rb32(pb); // type
            avio_rb32(pb); // unknown
            str_size = data_size - 16;
            atom.size -= 16;

            if (!key && c->found_hdlr_mdta && c->meta_keys) {
                uint32_t index = av_bswap32(atom.type); // BE number has been read as LE
                if (index < c->meta_keys_count && index > 0) {
                    key = c->meta_keys[index];
                } else if (atom.type != MKTAG('c', 'o', 'v', 'r')) {
                    av_log(c->fc, AV_LOG_WARNING,
                           "The index of 'data' is out of range: %"PRId32" < 1 or >= %d.\n",
                           index, c->meta_keys_count);
                }
            }
            if (atom.type == MKTAG('c', 'o', 'v', 'r') ||
                (key && !strcmp(key, "com.apple.quicktime.artwork"))) {
                int ret = mov_read_covr(c, pb, data_type, str_size);
                if (ret < 0) {
                    av_log(c->fc, AV_LOG_ERROR, "Error parsing cover art.\n");
                    return ret;
                }
                atom.size -= str_size;
                if (atom.size > 8)
                    goto retry;
                return ret;
            }
        } else return 0;
    } else if (atom.size > 4 && (key || c->export_all) && !c->itunes_metadata && !raw) {
        str_size = avio_rb16(pb); // string length
        if (str_size > atom.size) {
            raw = 1;
            avio_seek(pb, -2, SEEK_CUR);
            av_log(c->fc, AV_LOG_WARNING, "UDTA parsing failed retrying raw\n");
            goto retry;
        }
        langcode = avio_rb16(pb);
        ff_mov_lang_to_iso639(langcode, language);
        atom.size -= 4;
        if (tgp && !str_size && !langcode) // full box version and flags
            return mov_metadata_3gp(c, pb, atom.size, key, metadata);
    } else
        str_size = atom.size;

    if (c->export_all && !key) {
        key = av_fourcc_make_string(tmp_key, atom.type);
    }

    if (!key)
        return 0;
    if (atom.size < 0 || str_size >= INT_MAX/2)
        return AVERROR_INVALIDDATA;

    // Allocates enough space if data_type is an integer or float32 number, otherwise
    // worst-case requirement for output string in case of utf8 coded input
    num = (data_type >= 21 && data_type <= 23);
    str_size_alloc = (num ? 512 : (raw ? str_size : str_size * 2)) + 1;
    str = av_mallocz(str_size_alloc);
    if (!str)
        return AVERROR(ENOMEM);

    if (parse)
        parse(c, pb, str_size, key);
    else {
        if (!raw && (data_type == 3 || (data_type == 0 && (langcode < 0x400 || langcode == 0x7fff)))) { // MAC Encoded
            mov_read_mac_string(c, pb, str_size, str, str_size_alloc);
        } else if (data_type == 21) { // BE signed integer, variable size
            int64_t val = 0;
            if (str_size == 1)
                val = (int8_t)avio_r8(pb);
            else if (str_size == 2)
                val = (int16_t)avio_rb16(pb);
            else if (str_size == 3)
                val = ((int32_t)(avio_rb24(pb)<<8))>>8;
            else if (str_size == 4)
                val = (int32_t)avio_rb32(pb);
            else if (str_size == 8)
                val = (int64_t)avio_rb64(pb);
            if (snprintf(str, str_size_alloc, "%"PRId64, val) >= str_size_alloc) {
                av_log(c->fc, AV_LOG_ERROR,
                       "Failed to store the number (%"PRId64") in string.\n", val);
                av_free(str);
                return AVERROR_INVALIDDATA;
            }
        } else if (data_type == 22) { // BE unsigned integer, variable size
            uint64_t val = 0;
            if (str_size == 1)
                val = avio_r8(pb);
            else if (str_size == 2)
                val = avio_rb16(pb);
            else if (str_size == 3)
                val = avio_rb24(pb);
            else if (str_size == 4)
                val = avio_rb32(pb);
            else if (str_size == 8)
                val = avio_rb64(pb);
            if (snprintf(str, str_size_alloc, "%"PRIu64, val) >= str_size_alloc) {
                av_log(c->fc, AV_LOG_ERROR,
                       "Failed to store the number (%"PRIu64") in string.\n", val);
                av_free(str);
                return AVERROR_INVALIDDATA;
            }
        } else if (data_type == 23 && str_size >= 4) {  // BE float32
            float val = av_int2float(avio_rb32(pb));
            int scientific = isfinite(val) && val != 0;
            int len = scientific ? snprintf(str, str_size_alloc, "%.8e", val)
                                 : snprintf(str, str_size_alloc, "%g", val);
            if (len < 0 || len >= str_size_alloc) {
                av_log(c->fc, AV_LOG_ERROR,
                       "Failed to store the float32 number (%.8e) in string.\n", val);
                av_free(str);
                return AVERROR_INVALIDDATA;
            }
            if (scientific) {
                /* The radix separates one leading digit from eight digits
                 * before the exponent, regardless of its encoding. */
                char *radix = str + (*str == '-') + 1;
                const char *fraction = strrchr(str, 'e') - 8;
                *radix = '.';
                memmove(radix + 1, fraction, strlen(fraction) + 1);
            }
        } else if (data_type > 1 && data_type != 4) {
            // data_type can be 0 if not set at all above. data_type 1 means
            // UTF8 and 4 means "UTF8 sort". For any other type (UTF16 or e.g.
            // a picture), don't return it blindly in a string that is supposed
            // to be UTF8 text.
            av_log(c->fc, AV_LOG_WARNING, "Skipping unhandled metadata %s of type %"PRIu32"\n", key, data_type);
            av_free(str);
            return 0;
        } else {
            int ret = ffio_read_size(pb, str, str_size);
            if (ret < 0) {
                av_free(str);
                return ret;
            }
            str[str_size] = 0;
        }
        c->fc->event_flags |= AVFMT_EVENT_FLAG_METADATA_UPDATED;
        if (c->itunes_metadata && av_dict_get(*metadata, key, NULL, 0))
            av_dict_set(metadata, key, ";", AV_DICT_APPEND);
        av_dict_set(metadata, key, str, c->itunes_metadata ? AV_DICT_APPEND : 0);
        if (*language && strcmp(language, "und")) {
            snprintf(key2, sizeof(key2), "%s-%s", key, language);
            av_dict_set(metadata, key2, str, 0);
        }
        if (!strcmp(key, "encoder")) {
            int major, minor, micro;
            if (sscanf(str, "HandBrake %d.%d.%d", &major, &minor, &micro) == 3) {
                c->handbrake_version = 1000000*major + 1000*minor + micro;
            }
        }

        atom.size -= str_size;
        av_freep(&str);

        // Read remaining data atoms for multi-valued iTunes tags (e.g. multiple
        // artists stored as multiple data atoms within one tag atom), consistent
        // with the existing covr path.
        // Note: multiple sibling tag atoms with the same key (e.g. three separate
        // ©ART atoms under ilst) are handled by the AV_DICT_APPEND logic above,
        // since mov_read_udta_string() is called once per tag atom.
        if (c->itunes_metadata && atom.size > 8)
            goto retry;
    }

    av_freep(&str);
    return 0;
}

static int mov_read_chpl(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int64_t start;
    int i, nb_chapters, str_len, version;
    char str[256+1];
    int ret;

    if (c->ignore_chapters)
        return 0;

    if ((atom.size -= 5) < 0)
        return 0;

    version = avio_r8(pb);
    avio_rb24(pb);
    if (version)
        avio_rb32(pb); // ???
    nb_chapters = avio_r8(pb);

    for (i = 0; i < nb_chapters; i++) {
        if (atom.size < 9)
            return 0;

        start = avio_rb64(pb);
        str_len = avio_r8(pb);

        if ((atom.size -= 9+str_len) < 0)
            return 0;

        ret = ffio_read_size(pb, str, str_len);
        if (ret < 0)
            return ret;
        str[str_len] = 0;
        avpriv_new_chapter(c->fc, i, (AVRational){1,10000000}, start, AV_NOPTS_VALUE, str);
    }
    return 0;
}

#define MIN_DATA_ENTRY_BOX_SIZE 12
static int mov_read_dref(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    int entries, i, j;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    avio_rb32(pb); // version + flags
    entries = avio_rb32(pb);
    if (!entries ||
        entries >  (atom.size - 1) / MIN_DATA_ENTRY_BOX_SIZE + 1 ||
        entries >= UINT_MAX / sizeof(*sc->drefs))
        return AVERROR_INVALIDDATA;

    for (i = 0; i < sc->drefs_count; i++) {
        MOVDref *dref = &sc->drefs[i];
        av_freep(&dref->path);
        av_freep(&dref->dir);
    }
    av_free(sc->drefs);
    sc->drefs_count = 0;
    sc->drefs = av_mallocz(entries * sizeof(*sc->drefs));
    if (!sc->drefs)
        return AVERROR(ENOMEM);
    sc->drefs_count = entries;

    for (i = 0; i < entries; i++) {
        MOVDref *dref = &sc->drefs[i];
        uint32_t size = avio_rb32(pb);
        int64_t next = avio_tell(pb);

        if (size < 12 || next < 0 || next > INT64_MAX - size)
            return AVERROR_INVALIDDATA;

        next += size - 4;

        dref->type = avio_rl32(pb);
        avio_rb32(pb); // version + flags

        if (dref->type == MKTAG('a','l','i','s') && size > 150) {
            /* macintosh alias record */
            uint16_t volume_len, len;
            int16_t type;
            int ret;

            avio_skip(pb, 10);

            volume_len = avio_r8(pb);
            volume_len = FFMIN(volume_len, 27);
            ret = ffio_read_size(pb, dref->volume, 27);
            if (ret < 0)
                return ret;
            dref->volume[volume_len] = 0;
            av_log(c->fc, AV_LOG_DEBUG, "volume %s, len %d\n", dref->volume, volume_len);

            avio_skip(pb, 12);

            len = avio_r8(pb);
            len = FFMIN(len, 63);
            ret = ffio_read_size(pb, dref->filename, 63);
            if (ret < 0)
                return ret;
            dref->filename[len] = 0;
            av_log(c->fc, AV_LOG_DEBUG, "filename %s, len %d\n", dref->filename, len);

            avio_skip(pb, 16);

            /* read next level up_from_alias/down_to_target */
            dref->nlvl_from = avio_rb16(pb);
            dref->nlvl_to   = avio_rb16(pb);
            av_log(c->fc, AV_LOG_DEBUG, "nlvl from %d, nlvl to %d\n",
                   dref->nlvl_from, dref->nlvl_to);

            avio_skip(pb, 16);

            for (type = 0; type != -1 && avio_tell(pb) < next; ) {
                if (avio_feof(pb))
                    return AVERROR_EOF;
                type = avio_rb16(pb);
                len = avio_rb16(pb);
                av_log(c->fc, AV_LOG_DEBUG, "type %d, len %d\n", type, len);
                if (len&1)
                    len += 1;
                if (type == 2) { // absolute path
                    av_free(dref->path);
                    dref->path = av_mallocz(len+1);
                    if (!dref->path)
                        return AVERROR(ENOMEM);

                    ret = ffio_read_size(pb, dref->path, len);
                    if (ret < 0) {
                        av_freep(&dref->path);
                        return ret;
                    }
                    if (len > volume_len && !strncmp(dref->path, dref->volume, volume_len)) {
                        len -= volume_len;
                        memmove(dref->path, dref->path+volume_len, len);
                        dref->path[len] = 0;
                    }
                    // trim string of any ending zeros
                    for (j = len - 1; j >= 0; j--) {
                        if (dref->path[j] == 0)
                            len--;
                        else
                            break;
                    }
                    for (j = 0; j < len; j++)
                        if (dref->path[j] == ':' || dref->path[j] == 0)
                            dref->path[j] = '/';
                    av_log(c->fc, AV_LOG_DEBUG, "path %s\n", dref->path);
                } else if (type == 0) { // directory name
                    av_free(dref->dir);
                    dref->dir = av_malloc(len+1);
                    if (!dref->dir)
                        return AVERROR(ENOMEM);

                    ret = ffio_read_size(pb, dref->dir, len);
                    if (ret < 0) {
                        av_freep(&dref->dir);
                        return ret;
                    }
                    dref->dir[len] = 0;
                    for (j = 0; j < len; j++)
                        if (dref->dir[j] == ':')
                            dref->dir[j] = '/';
                    av_log(c->fc, AV_LOG_DEBUG, "dir %s\n", dref->dir);
                } else
                    avio_skip(pb, len);
            }
        } else {
            av_log(c->fc, AV_LOG_DEBUG, "Unknown dref type 0x%08"PRIx32" size %"PRIu32"\n",
                   dref->type, size);
            entries--;
            i--;
        }
        avio_seek(pb, next, SEEK_SET);
    }
    return 0;
}

static int mov_read_hdlr(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    uint32_t type;
    uint32_t ctype;
    int64_t title_size;
    char *title_str;
    int ret;

    avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */

    /* component type */
    ctype = avio_rl32(pb);
    type = avio_rl32(pb); /* component subtype */

    av_log(c->fc, AV_LOG_TRACE, "ctype=%s\n", av_fourcc2str(ctype));
    av_log(c->fc, AV_LOG_TRACE, "stype=%s\n", av_fourcc2str(type));

    if (c->trak_index < 0) {  // meta not inside a trak
        if (type == MKTAG('m','d','t','a')) {
            c->found_hdlr_mdta = 1;
        }
        return 0;
    }

    st = c->fc->streams[c->fc->nb_streams-1];

    if     (type == MKTAG('v','i','d','e'))
        st->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    else if (type == MKTAG('s','o','u','n'))
        st->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
    else if (type == MKTAG('m','1','a',' '))
        st->codecpar->codec_id = AV_CODEC_ID_MP2;
    else if ((type == MKTAG('s','u','b','p')) || (type == MKTAG('c','l','c','p')))
        st->codecpar->codec_type = AVMEDIA_TYPE_SUBTITLE;

    avio_rb32(pb); /* component  manufacture */
    avio_rb32(pb); /* component flags */
    avio_rb32(pb); /* component flags mask */

    title_size = atom.size - 24;
    if (title_size > 0) {
        if (title_size > FFMIN(INT_MAX, SIZE_MAX-1))
            return AVERROR_INVALIDDATA;
        title_str = av_malloc(title_size + 1); /* Add null terminator */
        if (!title_str)
            return AVERROR(ENOMEM);

        ret = ffio_read_size(pb, title_str, title_size);
        if (ret < 0) {
            av_freep(&title_str);
            return ret;
        }
        title_str[title_size] = 0;
        if (title_str[0]) {
            int off = (!c->isom && title_str[0] == title_size - 1);
            // flag added so as to not set stream handler name if already set from mdia->hdlr
            av_dict_set(&st->metadata, "handler_name", title_str + off, AV_DICT_DONT_OVERWRITE);
        }
        av_freep(&title_str);
    }

    return 0;
}

static int mov_read_esds(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    if (!get_curr_st(c))
        return 0;
    return ff_mov_read_esds(c->fc, pb);
}

static int mov_read_dac3(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    AVPacketSideData *sd;
    enum AVAudioServiceType *ast;
    int ac3info, acmod, lfeon, bsmod;
    uint64_t mask;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    sd = av_packet_side_data_new(&st->codecpar->coded_side_data,
                                 &st->codecpar->nb_coded_side_data,
                                 AV_PKT_DATA_AUDIO_SERVICE_TYPE,
                                 sizeof(*ast), 0);
    if (!sd)
        return AVERROR(ENOMEM);

    ast = (enum AVAudioServiceType*)sd->data;
    ac3info = avio_rb24(pb);
    bsmod = (ac3info >> 14) & 0x7;
    acmod = (ac3info >> 11) & 0x7;
    lfeon = (ac3info >> 10) & 0x1;

    mask = ff_ac3_channel_layout_tab[acmod];
    if (lfeon)
        mask |= AV_CH_LOW_FREQUENCY;
    av_channel_layout_uninit(&st->codecpar->ch_layout);
    av_channel_layout_from_mask(&st->codecpar->ch_layout, mask);

    *ast = bsmod;
    if (st->codecpar->ch_layout.nb_channels > 1 && bsmod == 0x7)
        *ast = AV_AUDIO_SERVICE_TYPE_KARAOKE;

    return 0;
}

#if CONFIG_IAMFDEC
static int mov_read_iacb(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    FFIOContext b;
    AVIOContext *descriptor_pb;
    AVDictionary *metadata;
    IAMFContext *iamf;
    int64_t start_time, duration;
    unsigned descriptors_size;
    int nb_frames, disposition;
    int version, ret;

    st = get_curr_st(c);
    if (!st)
        return 0;

    if (atom.size < 5)
        return AVERROR_INVALIDDATA;

    version = avio_r8(pb);
    if (version != 1) {
        av_log(c->fc, AV_LOG_ERROR, "%s configurationVersion %d",
               version < 1 ? "invalid" : "unsupported", version);
        return AVERROR_INVALIDDATA;
    }

    descriptors_size = ffio_read_leb(pb);
    if (!descriptors_size || descriptors_size > INT_MAX)
        return AVERROR_INVALIDDATA;

    sc = st->priv_data;

    if (st->codecpar->extradata) {
        av_log(c->fc, AV_LOG_WARNING, "ignoring iacb\n");
        return 0;
    }

    sc->iamf = av_mallocz(sizeof(*sc->iamf));
    if (!sc->iamf)
        return AVERROR(ENOMEM);
    iamf = &sc->iamf->iamf;

    ret = ff_get_extradata(c->fc, st->codecpar, pb, descriptors_size);
    if (ret < 0)
        return ret;

    ffio_init_read_context(&b, st->codecpar->extradata, descriptors_size);
    descriptor_pb = &b.pub;

    ret = ff_iamfdec_read_descriptors(iamf, descriptor_pb, descriptors_size, c->fc);
    if (ret < 0)
        return ret;

    metadata = st->metadata;
    st->metadata = NULL;
    start_time = st->start_time;
    nb_frames = st->nb_frames;
    duration = st->duration;
    disposition = st->disposition;

    for (int i = 0; i < iamf->nb_audio_elements; i++) {
        IAMFAudioElement *audio_element = iamf->audio_elements[i];
        const AVIAMFAudioElement *element;
        AVStreamGroup *stg =
            avformat_stream_group_create(c->fc, AV_STREAM_GROUP_PARAMS_IAMF_AUDIO_ELEMENT, NULL);

        if (!stg) {
            ret = AVERROR(ENOMEM);
            goto fail;
        }

        av_iamf_audio_element_free(&stg->params.iamf_audio_element);
        stg->id = audio_element->audio_element_id;
        /* Transfer ownership */
        element = stg->params.iamf_audio_element = audio_element->element;
        audio_element->element = NULL;

        for (int j = 0; j < audio_element->nb_substreams; j++) {
            IAMFSubStream *substream = &audio_element->substreams[j];
            AVStream *stream;

            if (!i && !j) {
                if (audio_element->layers[0].substream_count != 1)
                    disposition &= ~AV_DISPOSITION_DEFAULT;
                stream = st;
            } else
                stream = avformat_new_stream(c->fc, NULL);
            if (!stream) {
                ret = AVERROR(ENOMEM);
                goto fail;
            }

            stream->start_time = start_time;
            stream->nb_frames = nb_frames;
            stream->duration = duration;
            stream->disposition = disposition;
            if (stream != st) {
                stream->priv_data = sc;
                sc->refcount++;
            }

            if (element->audio_element_type == AV_IAMF_AUDIO_ELEMENT_TYPE_SCENE)
                stream->disposition |= AV_DISPOSITION_DEPENDENT;
            if (i || j) {
                stream->disposition |= AV_DISPOSITION_DEPENDENT;
                if (audio_element->layers[0].substream_count == 1)
                    stream->disposition &= ~AV_DISPOSITION_DEFAULT;
            }

            ret = avcodec_parameters_copy(stream->codecpar, substream->codecpar);
            if (ret < 0)
                goto fail;

            stream->id = substream->audio_substream_id;

            avpriv_set_pts_info(st, 64, 1, sc->time_scale);

            ret = avformat_stream_group_add_stream(stg, stream);
            if (ret < 0)
                goto fail;
        }

        ret = av_dict_copy(&stg->metadata, metadata, 0);
        if (ret < 0)
            goto fail;
    }

    for (int i = 0; i < iamf->nb_mix_presentations; i++) {
        IAMFMixPresentation *mix_presentation = iamf->mix_presentations[i];
        const AVIAMFMixPresentation *mix = mix_presentation->cmix;
        AVStreamGroup *stg =
            avformat_stream_group_create(c->fc, AV_STREAM_GROUP_PARAMS_IAMF_MIX_PRESENTATION, NULL);

        if (!stg) {
            ret = AVERROR(ENOMEM);
            goto fail;
        }

        av_iamf_mix_presentation_free(&stg->params.iamf_mix_presentation);
        stg->id = mix_presentation->mix_presentation_id;
        /* Transfer ownership */
        stg->params.iamf_mix_presentation = mix_presentation->mix;
        mix_presentation->mix = NULL;

        for (int j = 0; j < mix->nb_submixes; j++) {
            const AVIAMFSubmix *submix = mix->submixes[j];

            for (int k = 0; k < submix->nb_elements; k++) {
                const AVIAMFSubmixElement *submix_element = submix->elements[k];
                const AVStreamGroup *audio_element = NULL;

                for (int l = 0; l < c->fc->nb_stream_groups; l++)
                    if (c->fc->stream_groups[l]->type == AV_STREAM_GROUP_PARAMS_IAMF_AUDIO_ELEMENT &&
                        c->fc->stream_groups[l]->id   == submix_element->audio_element_id) {
                        audio_element = c->fc->stream_groups[l];
                        break;
                    }
                av_assert0(audio_element);

                for (int l = 0; l < audio_element->nb_entries; l++) {
                    ret = avformat_stream_group_add_stream(stg, audio_element->entries[l]->stream);
                    if (ret < 0 && ret != AVERROR(EEXIST))
                        goto fail;
                }
            }
        }

        ret = av_dict_copy(&stg->metadata, metadata, 0);
        if (ret < 0)
            goto fail;
    }

    ret = 0;
fail:
    av_dict_free(&metadata);

    return ret;
}
#endif

static int mov_read_srat(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    int32_t sample_rate;

    if (atom.size < 8 || c->fc->nb_streams < 1)
        return 0;

    st = c->fc->streams[c->fc->nb_streams-1];
    if (st->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) {
        av_log(c->fc, AV_LOG_WARNING, "'srat' within non-audio sample entry, skip\n");
        return 0;
    }

    if (!c->isom) {
        av_log(c->fc, AV_LOG_WARNING, "'srat' within non-isom, skip\n");
        return 0;
    }

    avio_skip(pb, 4); // version+flags
    sample_rate = avio_rb32(pb);
    if (sample_rate > 0) {
        av_log(c->fc, AV_LOG_DEBUG,
               "overwrite sample rate from %d to %d by 'srat'\n",
               st->codecpar->sample_rate, sample_rate);
        st->codecpar->sample_rate = sample_rate;
    } else {
        av_log(c->fc, AV_LOG_WARNING,
               "ignore invalid sample rate %d in 'srat'\n", sample_rate);
    }

    return 0;
}

static int mov_read_dec3(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    AVPacketSideData *sd;
    enum AVAudioServiceType *ast;
    int eac3info, acmod, lfeon, bsmod;
    uint64_t mask;
    int ret;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    /* Preserve the complete EC3SpecificBox payload, including optional
     * extensions such as E-AC-3 JOC signaling. */
    if (atom.size < 5 || (uint64_t)atom.size > (1 << 30))
        return AVERROR_INVALIDDATA;
    ret = ff_get_extradata(c->fc, st->codecpar, pb, atom.size);
    if (ret < 0)
        return ret;

    sd = av_packet_side_data_new(&st->codecpar->coded_side_data,
                                 &st->codecpar->nb_coded_side_data,
                                 AV_PKT_DATA_AUDIO_SERVICE_TYPE,
                                 sizeof(*ast), 0);
    if (!sd)
        return AVERROR(ENOMEM);

    ast = (enum AVAudioServiceType*)sd->data;

    eac3info = AV_RB24(st->codecpar->extradata + 2);
    bsmod = (eac3info >> 12) & 0x1f;
    acmod = (eac3info >>  9) & 0x7;
    lfeon = (eac3info >>  8) & 0x1;

    mask = ff_ac3_channel_layout_tab[acmod];
    if (lfeon)
        mask |= AV_CH_LOW_FREQUENCY;
    av_channel_layout_uninit(&st->codecpar->ch_layout);
    av_channel_layout_from_mask(&st->codecpar->ch_layout, mask);

    *ast = bsmod;
    if (st->codecpar->ch_layout.nb_channels > 1 && bsmod == 0x7)
        *ast = AV_AUDIO_SERVICE_TYPE_KARAOKE;

    return 0;
}

/* Maps the DTS `StreamConstruction` field (ETSI TS 102 114 Table E-2) to the
 * coarse FFmpeg DTS profile enum. Extension-substream XLL maps to HD_MA;
 * extension-substream XXCH, X96, or XBR maps to HD_HRA; core-substream XCH or
 * XXCH maps to ES; core-substream X96 maps to 96/24; a core component alone
 * maps to DTS; and extension-substream LBR maps to Express. Value 0 (undefined)
 * and values outside 1..21 map to AV_PROFILE_UNKNOWN. */
static int mov_dts_stream_construction_to_profile(unsigned int sc)
{
    static const int profile[22] = {
        [ 1] = AV_PROFILE_DTS,            /* core Core                         */
        [ 2] = AV_PROFILE_DTS_ES,         /* core Core + core XCH              */
        [ 3] = AV_PROFILE_DTS_ES,         /* core Core + core XXCH             */
        [ 4] = AV_PROFILE_DTS_96_24,      /* core Core + core X96              */
        [ 5] = AV_PROFILE_DTS_HD_HRA,     /* core Core + ext XXCH              */
        [ 6] = AV_PROFILE_DTS_HD_HRA,     /* core Core + ext XBR               */
        [ 7] = AV_PROFILE_DTS_HD_HRA,     /* core Core + core XCH + ext XBR    */
        [ 8] = AV_PROFILE_DTS_HD_HRA,     /* core Core + core XXCH + ext XBR   */
        [ 9] = AV_PROFILE_DTS_HD_HRA,     /* core Core + ext XXCH + ext XBR    */
        [10] = AV_PROFILE_DTS_HD_HRA,     /* core Core + ext X96               */
        [11] = AV_PROFILE_DTS_HD_HRA,     /* core Core + core XCH + ext X96    */
        [12] = AV_PROFILE_DTS_HD_HRA,     /* core Core + core XXCH + ext X96   */
        [13] = AV_PROFILE_DTS_HD_HRA,     /* core Core + ext XXCH + ext X96    */
        [14] = AV_PROFILE_DTS_HD_MA,      /* core Core + ext XLL               */
        [15] = AV_PROFILE_DTS_HD_MA,      /* core Core + core XCH + ext XLL    */
        [16] = AV_PROFILE_DTS_HD_MA,      /* core Core + core X96 + ext XLL    */
        [17] = AV_PROFILE_DTS_HD_MA,      /* ext XLL                           */
        [18] = AV_PROFILE_DTS_EXPRESS,    /* ext LBR                           */
        [19] = AV_PROFILE_DTS,            /* ext Core                          */
        [20] = AV_PROFILE_DTS_HD_HRA,     /* ext Core + ext XXCH               */
        [21] = AV_PROFILE_DTS_HD_MA,      /* ext Core + ext XLL                */
    };
    if (!sc || sc > 21)
        return AV_PROFILE_UNKNOWN;
    return profile[sc];
}

/* Maps the 16-bit DTS `ChannelLayout` bitmask (ETSI TS 102 114 Table E-5) to an
 * ffmpeg channel mask. Pair bits follow Table 7-10 / DCA_SPEAKER_PAIR_*;
 * LwRw (0x0400) and LssRss (0x0800) must not collapse onto SIDE like LsRs. */
static uint64_t mov_dts_channel_layout_to_mask(unsigned int code)
{
    static const struct { unsigned int dts; uint64_t av; } map[] = {
        { 0x0001, AV_CH_FRONT_CENTER },
        { 0x0002, AV_CH_FRONT_LEFT  | AV_CH_FRONT_RIGHT },
        { 0x0004, AV_CH_SIDE_LEFT   | AV_CH_SIDE_RIGHT },
        { 0x0008, AV_CH_LOW_FREQUENCY },
        { 0x0010, AV_CH_BACK_CENTER },
        { 0x0020, AV_CH_TOP_FRONT_LEFT  | AV_CH_TOP_FRONT_RIGHT },
        { 0x0040, AV_CH_BACK_LEFT   | AV_CH_BACK_RIGHT },
        { 0x0080, AV_CH_TOP_FRONT_CENTER },
        { 0x0100, AV_CH_TOP_CENTER },
        { 0x0200, AV_CH_FRONT_LEFT_OF_CENTER | AV_CH_FRONT_RIGHT_OF_CENTER },
        { 0x0400, AV_CH_WIDE_LEFT   | AV_CH_WIDE_RIGHT },
        { 0x0800, AV_CH_SIDE_SURROUND_LEFT | AV_CH_SIDE_SURROUND_RIGHT },
        { 0x1000, AV_CH_LOW_FREQUENCY_2 },
        { 0x2000, AV_CH_TOP_SIDE_LEFT    | AV_CH_TOP_SIDE_RIGHT },
        { 0x4000, AV_CH_TOP_BACK_CENTER },
        { 0x8000, AV_CH_TOP_BACK_LEFT    | AV_CH_TOP_BACK_RIGHT },
    };
    uint64_t mask = 0;
    int i;
    for (i = 0; i < FF_ARRAY_ELEMS(map); i++)
        if (code & map[i].dts)
            mask |= map[i].av;
    return mask;
}

static int mov_read_ddts(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
#define DDTS_SIZE 20
    uint8_t buf[DDTS_SIZE + AV_INPUT_BUFFER_PADDING_SIZE];
    AVStream *st = NULL;
    uint32_t frame_duration_code = 0;
    uint32_t channel_layout_code = 0;
    uint64_t channel_layout_mask;
    unsigned int stream_construction;
    unsigned int representation_type;
    GetBitContext gb;
    int ret;

    if ((ret = ffio_read_size(pb, buf, DDTS_SIZE)) < 0)
        return ret;

    init_get_bits(&gb, buf, 8 * DDTS_SIZE);

    if (c->fc->nb_streams < 1) {
        return 0;
    }
    st = c->fc->streams[c->fc->nb_streams-1];

    st->codecpar->sample_rate = get_bits_long(&gb, 32);
    if (st->codecpar->sample_rate <= 0) {
        av_log(c->fc, AV_LOG_ERROR, "Invalid sample rate %d\n", st->codecpar->sample_rate);
        return AVERROR_INVALIDDATA;
    }
    skip_bits_long(&gb, 32); /* max bitrate */
    st->codecpar->bit_rate = get_bits_long(&gb, 32);
    st->codecpar->bits_per_coded_sample = get_bits(&gb, 8);
    frame_duration_code = get_bits(&gb, 2);
    stream_construction = get_bits(&gb, 5); /* Table E-2 - profile source */
    skip_bits(&gb, 1);  /* CoreLFEPresent */
    skip_bits(&gb, 6);  /* CoreLayout */
    skip_bits(&gb, 14); /* CoreSize */
    skip_bits(&gb, 1);  /* StereoDownmix */
    representation_type = get_bits(&gb, 3);
    channel_layout_code = get_bits(&gb, 16);

    st->codecpar->frame_size =
            (frame_duration_code == 0) ? 512 :
            (frame_duration_code == 1) ? 1024 :
            (frame_duration_code == 2) ? 2048 :
            (frame_duration_code == 3) ? 4096 : 0;

    /* Publish StreamConstruction as codecpar->profile, including for encrypted
     * tracks where frame headers cannot be inspected. */
    st->codecpar->profile = mov_dts_stream_construction_to_profile(stream_construction);

    channel_layout_mask = mov_dts_channel_layout_to_mask(channel_layout_code);
    if (channel_layout_mask) {
        av_channel_layout_uninit(&st->codecpar->ch_layout);
        av_channel_layout_from_mask(&st->codecpar->ch_layout, channel_layout_mask);
    } else if (representation_type == 2 || representation_type == 3) {
        av_channel_layout_uninit(&st->codecpar->ch_layout);
        st->codecpar->ch_layout = (AVChannelLayout)AV_CHANNEL_LAYOUT_STEREO;
    }

    return 0;
}

static int mov_read_chan(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    if (atom.size < 16)
        return 0;

    /* skip version and flags */
    avio_skip(pb, 4);

    if (st->codecpar->codec_id == AV_CODEC_ID_ALAC) {
        AVChannelLayout layout = { 0 };
        int ret;

        /* The sample-entry channel count may be a placeholder. */
        ret = ff_mov_read_chan(c->fc, pb, &layout, atom.size - 4, UINT8_MAX);
        if (ret >= 0 && layout.order != AV_CHANNEL_ORDER_UNSPEC) {
            av_channel_layout_uninit(&st->codecpar->ch_layout);
            st->codecpar->ch_layout = layout;
        } else {
            av_channel_layout_uninit(&layout);
        }
        return 0;
    }

    ff_mov_read_chan(c->fc, pb, &st->codecpar->ch_layout, atom.size - 4, 0);

    return 0;
}

static int mov_read_chnl(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int64_t end = av_sat_add64(avio_tell(pb), atom.size);
    int version, flags;
    int ret;
    AVStream *st;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    version = avio_r8(pb);
    flags   = avio_rb24(pb);
    if (version > 1 || flags != 0) {
        av_log(c->fc, AV_LOG_WARNING,
               "Unsupported 'chnl' box with version %d, flags: %#x\n",
               version, flags);
        return 0;
    }

    ret = ff_mov_read_chnl(c->fc, pb, st, version);
    if (ret < 0) {
        avio_seek(pb, end, SEEK_SET);
        return 0;
    }

    if (avio_tell(pb) != end) {
        av_log(c->fc, AV_LOG_WARNING, "skip %" PRId64 " bytes of unknown data inside chnl\n",
                end - avio_tell(pb));
        avio_seek(pb, end, SEEK_SET);
    }
    return ret;
}

static int mov_read_wfex(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st = get_curr_st(c);
    int ret;

    if (!st)
        return 0;
    if (atom.type != MKTAG('w','f','e','x'))
        return ff_mov_read_wfex(c->fc, pb, st->codecpar, atom.size);

    if ((ret = ff_get_wav_header(c->fc, pb, st->codecpar, atom.size, 0)) < 0)
        av_log(c->fc, AV_LOG_WARNING, "get_wav_header failed\n");

    return ret;
}

static int mov_read_clap(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    HEIFItem *item;
    AVPacketSideData *sd;
    int width, height, err = 0;
    AVRational aperture_width, aperture_height, horiz_off, vert_off;
    AVRational pc_x, pc_y;
    int64_t top, bottom, left, right;

    item = get_heif_item(c, c->cur_item_id);
    st = get_curr_st(c);
    if (!st)
        return 0;

    width  = st->codecpar->width;
    height = st->codecpar->height;
    if ((!width || !height) && item) {
        width  = item->width;
        height = item->height;
    }
    if (!width || !height) {
        err = AVERROR_INVALIDDATA;
        goto fail;
    }

    aperture_width.num  = avio_rb32(pb);
    aperture_width.den  = avio_rb32(pb);
    aperture_height.num = avio_rb32(pb);
    aperture_height.den = avio_rb32(pb);

    horiz_off.num = avio_rb32(pb);
    horiz_off.den = avio_rb32(pb);
    vert_off.num  = avio_rb32(pb);
    vert_off.den  = avio_rb32(pb);

    if (aperture_width.num  < 0 || aperture_width.den  <= 0 ||
        aperture_height.num < 0 || aperture_height.den <= 0 ||
        horiz_off.den      <= 0 || vert_off.den        <= 0) {
        err = AVERROR_INVALIDDATA;
        goto fail;
    }
    if ((av_cmp_q((AVRational) { width,  1 }, aperture_width)  < 0) ||
        (av_cmp_q((AVRational) { height, 1 }, aperture_height) < 0)) {
        err = AVERROR_INVALIDDATA;
        goto fail;
    }
    av_log(c->fc, AV_LOG_TRACE, "clap: apertureWidth %d/%d, apertureHeight %d/%d "
                                "horizOff %d/%d vertOff %d/%d\n",
           aperture_width.num, aperture_width.den, aperture_height.num, aperture_height.den,
           horiz_off.num, horiz_off.den, vert_off.num, vert_off.den);

    pc_x   = av_mul_q((AVRational) { width  - 1, 1 }, (AVRational) { 1, 2 });
    pc_x   = av_add_q(pc_x, horiz_off);
    pc_y   = av_mul_q((AVRational) { height - 1, 1 }, (AVRational) { 1, 2 });
    pc_y   = av_add_q(pc_y, vert_off);

    aperture_width  = av_sub_q(aperture_width,  (AVRational) { 1, 1 });
    aperture_width  = av_mul_q(aperture_width,  (AVRational) { 1, 2 });
    aperture_height = av_sub_q(aperture_height, (AVRational) { 1, 1 });
    aperture_height = av_mul_q(aperture_height, (AVRational) { 1, 2 });

    left   = av_q2d(av_sub_q(pc_x, aperture_width));
    right  = av_q2d(av_add_q(pc_x, aperture_width));
    top    = av_q2d(av_sub_q(pc_y, aperture_height));
    bottom = av_q2d(av_add_q(pc_y, aperture_height));

    if (top  < 0 || bottom < 0 || bottom > (height - 1) ||
        left < 0 || right  < 0 || right  > (width  - 1)) {
        err = AVERROR_INVALIDDATA;
        goto fail;
    }

    bottom = height - 1 - bottom;
    right  = width  - 1 - right;

    if (!(left | right | top | bottom))
        return 0;

    if ((left + right) >= width ||
        (top + bottom) >= height) {
        err = AVERROR_INVALIDDATA;
        goto fail;
    }

    sd = av_packet_side_data_new(&st->codecpar->coded_side_data,
                                 &st->codecpar->nb_coded_side_data,
                                 AV_PKT_DATA_FRAME_CROPPING,
                                 sizeof(uint32_t) * 4, 0);
    if (!sd)
        return AVERROR(ENOMEM);

    AV_WL32A(sd->data,      top);
    AV_WL32A(sd->data + 4,  bottom);
    AV_WL32A(sd->data + 8,  left);
    AV_WL32A(sd->data + 12, right);

fail:
    if (err < 0) {
        int explode = !!(c->fc->error_recognition & AV_EF_EXPLODE);
        av_log(c->fc, explode ? AV_LOG_ERROR : AV_LOG_WARNING, "Invalid clap box\n");
        if (!explode)
            err = 0;
    }

    return err;
}

/* This atom overrides any previously set aspect ratio */
static int mov_read_pasp(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    const int num = avio_rb32(pb);
    const int den = avio_rb32(pb);
    AVStream *st;
    MOVStreamContext *sc;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    av_log(c->fc, AV_LOG_TRACE, "pasp: hSpacing %d, vSpacing %d\n", num, den);

    if (den != 0) {
        sc->h_spacing = num;
        sc->v_spacing = den;
    }
    return 0;
}

/* this atom contains actual media data */
static int mov_read_mdat(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    if (atom.size == 0) /* wrong one (MP4) */
        return 0;
    c->found_mdat=1;
    return 0; /* now go for moov */
}

#define DRM_BLOB_SIZE 56

static int mov_read_adrm(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    uint8_t intermediate_key[20];
    uint8_t intermediate_iv[20];
    uint8_t input[64];
    uint8_t output[64];
    uint8_t file_checksum[20];
    uint8_t calculated_checksum[20];
    char checksum_string[2 * sizeof(file_checksum) + 1];
    struct AVSHA *sha;
    int i;
    int ret = 0;
    uint8_t *activation_bytes = c->activation_bytes;
    uint8_t *fixed_key = c->audible_fixed_key;

    c->aax_mode = 1;

    sha = av_sha_alloc();
    if (!sha)
        return AVERROR(ENOMEM);
    av_free(c->aes_decrypt);
    c->aes_decrypt = av_aes_alloc();
    if (!c->aes_decrypt) {
        ret = AVERROR(ENOMEM);
        goto fail;
    }

    /* drm blob processing */
    avio_read(pb, output, 8); // go to offset 8, absolute position 0x251
    avio_read(pb, input, DRM_BLOB_SIZE);
    avio_read(pb, output, 4); // go to offset 4, absolute position 0x28d
    ret = ffio_read_size(pb, file_checksum, 20);
    if (ret < 0)
        goto fail;

    // required by external tools
    ff_data_to_hex(checksum_string, file_checksum, sizeof(file_checksum), 1);
    av_log(c->fc, AV_LOG_INFO, "[aax] file checksum == %s\n", checksum_string);

    /* verify activation data */
    if (!activation_bytes) {
        av_log(c->fc, AV_LOG_WARNING, "[aax] activation_bytes option is missing!\n");
        ret = 0;  /* allow ffprobe to continue working on .aax files */
        goto fail;
    }
    if (c->activation_bytes_size != 4) {
        av_log(c->fc, AV_LOG_FATAL, "[aax] activation_bytes value needs to be 4 bytes!\n");
        ret = AVERROR(EINVAL);
        goto fail;
    }

    /* verify fixed key */
    if (c->audible_fixed_key_size != 16) {
        av_log(c->fc, AV_LOG_FATAL, "[aax] audible_fixed_key value needs to be 16 bytes!\n");
        ret = AVERROR(EINVAL);
        goto fail;
    }

    /* AAX (and AAX+) key derivation */
    av_sha_init(sha, 160);
    av_sha_update(sha, fixed_key, 16);
    av_sha_update(sha, activation_bytes, 4);
    av_sha_final(sha, intermediate_key);
    av_sha_init(sha, 160);
    av_sha_update(sha, fixed_key, 16);
    av_sha_update(sha, intermediate_key, 20);
    av_sha_update(sha, activation_bytes, 4);
    av_sha_final(sha, intermediate_iv);
    av_sha_init(sha, 160);
    av_sha_update(sha, intermediate_key, 16);
    av_sha_update(sha, intermediate_iv, 16);
    av_sha_final(sha, calculated_checksum);
    if (memcmp(calculated_checksum, file_checksum, 20)) { // critical error
        av_log(c->fc, AV_LOG_ERROR, "[aax] mismatch in checksums!\n");
        ret = AVERROR_INVALIDDATA;
        goto fail;
    }
    av_aes_init(c->aes_decrypt, intermediate_key, 128, 1);
    av_aes_crypt(c->aes_decrypt, output, input, DRM_BLOB_SIZE >> 4, intermediate_iv, 1);
    for (i = 0; i < 4; i++) {
        // file data (in output) is stored in big-endian mode
        if (activation_bytes[i] != output[3 - i]) { // critical error
            av_log(c->fc, AV_LOG_ERROR, "[aax] error in drm blob decryption!\n");
            ret = AVERROR_INVALIDDATA;
            goto fail;
        }
    }
    memcpy(c->file_key, output + 8, 16);
    memcpy(input, output + 26, 16);
    av_sha_init(sha, 160);
    av_sha_update(sha, input, 16);
    av_sha_update(sha, c->file_key, 16);
    av_sha_update(sha, fixed_key, 16);
    av_sha_final(sha, c->file_iv);

fail:
    av_free(sha);

    return ret;
}

static int mov_aaxc_crypto(MOVContext *c)
{
    if (c->audible_key_size != 16) {
        av_log(c->fc, AV_LOG_FATAL, "[aaxc] audible_key value needs to be 16 bytes!\n");
        return AVERROR(EINVAL);
    }

    if (c->audible_iv_size != 16) {
        av_log(c->fc, AV_LOG_FATAL, "[aaxc] audible_iv value needs to be 16 bytes!\n");
        return AVERROR(EINVAL);
    }

    c->aes_decrypt = av_aes_alloc();
    if (!c->aes_decrypt) {
        return AVERROR(ENOMEM);
    }

    memcpy(c->file_key, c->audible_key, 16);
    memcpy(c->file_iv, c->audible_iv, 16);
    c->aax_mode = 1;

    return 0;
}

// Audible AAX (and AAX+) bytestream decryption
static int aax_filter(uint8_t *input, int size, MOVContext *c)
{
    int blocks = 0;
    unsigned char iv[16];

    memcpy(iv, c->file_iv, 16); // iv is overwritten
    blocks = size >> 4; // trailing bytes are not encrypted!
    av_aes_init(c->aes_decrypt, c->file_key, 128, 1);
    av_aes_crypt(c->aes_decrypt, input, input, blocks, iv, 1);

    return 0;
}

/* read major brand, minor version and compatible brands and store them as metadata */
static int mov_read_ftyp(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    uint32_t minor_ver;
    int comp_brand_size;
    char* comp_brands_str;
    uint8_t type[5] = {0};
    int ret = ffio_read_size(pb, type, 4);
    if (ret < 0)
        return ret;
    if (c->fc->nb_streams) {
        if (c->fc->strict_std_compliance >= FF_COMPLIANCE_STRICT)
            return AVERROR_INVALIDDATA;
        av_log(c->fc, AV_LOG_DEBUG, "Ignoring duplicate FTYP\n");
        return 0;
    }

    if (strcmp(type, "qt  "))
        c->isom = 1;
    av_log(c->fc, AV_LOG_DEBUG, "ISO: File Type Major Brand: %.4s\n",(char *)&type);
    av_dict_set(&c->fc->metadata, "major_brand", type, 0);
    minor_ver = avio_rb32(pb); /* minor version */
    av_dict_set_int(&c->fc->metadata, "minor_version", minor_ver, 0);

    comp_brand_size = atom.size - 8;
    if (comp_brand_size < 0 || comp_brand_size == INT_MAX)
        return AVERROR_INVALIDDATA;
    comp_brands_str = av_malloc(comp_brand_size + 1); /* Add null terminator */
    if (!comp_brands_str)
        return AVERROR(ENOMEM);

    ret = ffio_read_size(pb, comp_brands_str, comp_brand_size);
    if (ret < 0) {
        av_freep(&comp_brands_str);
        return ret;
    }
    comp_brands_str[comp_brand_size] = 0;
    av_dict_set(&c->fc->metadata, "compatible_brands",
                comp_brands_str, AV_DICT_DONT_STRDUP_VAL);

    // Logic for handling Audible's .aaxc files
    if (!strcmp(type, "aaxc")) {
        mov_aaxc_crypto(c);
    }

    return 0;
}

/**
 * Check for an mvex child before reading the tracks. If the scan cannot
 * finish, keep the stored clock. Return an error if the rewind fails.
 */
static int mov_moov_has_mvex(AVIOContext *pb, int64_t size)
{
    int64_t start = avio_tell(pb), ret;
    int found = 1;

    if (!(pb->seekable & AVIO_SEEKABLE_NORMAL) || start < 0)
        return 1;
    while (size >= 8) {
        int64_t box_size = avio_rb32(pb);
        int header_size  = 8;

        if (avio_rl32(pb) == MKTAG('m','v','e','x'))
            break;
        if (box_size == 1) {
            if (size < 16)
                break;
            box_size = avio_rb64(pb);
            header_size = 16;
        }
        if (avio_feof(pb) || box_size < header_size || box_size > size)
            break;
        size -= box_size;
        if (!size) {
            found = 0;
            break;
        }
        if (avio_skip(pb, box_size - header_size) < 0)
            break;
    }
    ret = avio_seek(pb, start, SEEK_SET);
    return ret < 0 ? ret : found;
}

static int mov_read_moov_children(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    // Fragments add their samples in the stored clock, and the tracks are
    // read before the mvex box that announces them.
    if (c->best_fit_ts) {
        int ret = mov_moov_has_mvex(pb, atom.size);
        if (ret < 0)
            return ret;
        if (ret) {
            av_log(c->fc, AV_LOG_VERBOSE, "Could not rule out fragments, "
                   "disabling best_fit_ts.\n");
            c->best_fit_ts = 0;
        }
    }

    return mov_read_default(c, pb, atom);
}

/* this atom should contain all header atoms */
static int mov_read_moov(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int ret;

    if (c->found_moov) {
        av_log(c->fc, AV_LOG_WARNING, "Found duplicated MOOV Atom. Skipped it\n");
        avio_skip(pb, atom.size);
        return 0;
    }

    if ((ret = mov_read_moov_children(c, pb, atom)) < 0)
        return ret;
    /* we parsed the 'moov' atom, we can terminate the parsing as soon as we find the 'mdat' */
    /* so we don't parse the whole file if over a network */
    c->found_moov=1;
    return 0; /* now go for mdat */
}

static MOVFragmentStreamInfo * get_frag_stream_info(
    MOVFragmentIndex *frag_index,
    int index,
    int id)
{
    int i;
    MOVFragmentIndexItem * item;

    if (index < 0 || index >= frag_index->nb_items)
        return NULL;
    item = &frag_index->item[index];
    for (i = 0; i < item->nb_stream_info; i++)
        if (item->stream_info[i].id == id)
            return &item->stream_info[i];

    // This shouldn't happen
    return NULL;
}

static void set_frag_stream(MOVFragmentIndex *frag_index, int id)
{
    int i;
    MOVFragmentIndexItem * item;

    if (frag_index->current < 0 ||
        frag_index->current >= frag_index->nb_items)
        return;

    item = &frag_index->item[frag_index->current];
    for (i = 0; i < item->nb_stream_info; i++)
        if (item->stream_info[i].id == id) {
            item->current = i;
            return;
        }

    // id not found.  This shouldn't happen.
    item->current = -1;
}

static MOVFragmentStreamInfo * get_current_frag_stream_info(
    MOVFragmentIndex *frag_index)
{
    MOVFragmentIndexItem *item;
    if (frag_index->current < 0 ||
        frag_index->current >= frag_index->nb_items)
        return NULL;

    item = &frag_index->item[frag_index->current];
    if (item->current >= 0 && item->current < item->nb_stream_info)
        return &item->stream_info[item->current];

    // This shouldn't happen
    return NULL;
}

static int search_frag_moof_offset(MOVFragmentIndex *frag_index, int64_t offset)
{
    int a, b, m;
    int64_t moof_offset;

    // Optimize for appending new entries
    if (!frag_index->nb_items ||
        frag_index->item[frag_index->nb_items - 1].moof_offset < offset)
        return frag_index->nb_items;

    a = -1;
    b = frag_index->nb_items;

    while (b - a > 1) {
        m = (a + b) >> 1;
        moof_offset = frag_index->item[m].moof_offset;
        if (moof_offset >= offset)
            b = m;
        if (moof_offset <= offset)
            a = m;
    }
    return b;
}

static int64_t get_stream_info_time(MOVFragmentStreamInfo * frag_stream_info)
{
    av_assert0(frag_stream_info);
    if (frag_stream_info->sidx_pts != AV_NOPTS_VALUE)
        return frag_stream_info->sidx_pts;
    if (frag_stream_info->first_tfra_pts != AV_NOPTS_VALUE)
        return frag_stream_info->first_tfra_pts;
    return frag_stream_info->tfdt_dts;
}

static int64_t get_frag_time(AVFormatContext *s, AVStream *dst_st,
                             MOVFragmentIndex *frag_index, int index)
{
    MOVFragmentStreamInfo * frag_stream_info;
    MOVStreamContext *sc = dst_st->priv_data;
    int64_t timestamp;
    int i, j;

    // If the stream is referenced by any sidx, limit the search
    // to fragments that referenced this stream in the sidx
    if (sc->has_sidx) {
        frag_stream_info = get_frag_stream_info(frag_index, index, sc->id);
        if (!frag_stream_info)
            return AV_NOPTS_VALUE;
        if (frag_stream_info->sidx_pts != AV_NOPTS_VALUE)
            return frag_stream_info->sidx_pts;
        if (frag_stream_info->first_tfra_pts != AV_NOPTS_VALUE)
            return frag_stream_info->first_tfra_pts;
        return frag_stream_info->sidx_pts;
    }

    for (i = 0; i < frag_index->item[index].nb_stream_info; i++) {
        if (dst_st->id != frag_index->item[index].stream_info[i].id)
            continue;
        AVStream *frag_stream = NULL;
        frag_stream_info = &frag_index->item[index].stream_info[i];
        for (j = 0; j < s->nb_streams; j++) {
            MOVStreamContext *sc2 = s->streams[j]->priv_data;
            if (sc2->id == frag_stream_info->id)
                frag_stream = s->streams[j];
        }
        if (!frag_stream) {
            av_log(s, AV_LOG_WARNING, "No stream matching sidx ID found.\n");
            continue;
        }
        timestamp = get_stream_info_time(frag_stream_info);
        if (timestamp != AV_NOPTS_VALUE)
            return av_rescale_q(timestamp, frag_stream->time_base, dst_st->time_base);
    }
    return AV_NOPTS_VALUE;
}

static int search_frag_timestamp(AVFormatContext *s, MOVFragmentIndex *frag_index,
                                 AVStream *st, int64_t timestamp)
{
    int a, b, m, m0;
    int64_t frag_time;

    a = -1;
    b = frag_index->nb_items;

    while (b - a > 1) {
        m0 = m = (a + b) >> 1;

        while (m < b &&
               (frag_time = get_frag_time(s, st, frag_index, m)) == AV_NOPTS_VALUE)
            m++;

        if (m < b && frag_time <= timestamp)
            a = m;
        else
            b = m0;
    }

    return a;
}

// Return a fragment index, or -1 when no entry is available.
static int update_frag_index(MOVContext *c, int64_t offset)
{
    int index, i;
    MOVFragmentIndexItem * item;
    MOVFragmentStreamInfo * frag_stream_info;

    // If moof_offset already exists in frag_index, return index to it
    index = search_frag_moof_offset(&c->frag_index, offset);
    if (index < c->frag_index.nb_items &&
        c->frag_index.item[index].moof_offset == offset)
        return index;

    // offset is not yet in frag index.
    // Insert new item at index (sorted by moof offset)
    item = av_fast_realloc(c->frag_index.item,
                           &c->frag_index.allocated_size,
                           (c->frag_index.nb_items + 1) *
                           sizeof(*c->frag_index.item));
    if (!item)
        return -1;
    c->frag_index.item = item;

    frag_stream_info = av_realloc_array(NULL, c->fc->nb_streams,
                                        sizeof(*item->stream_info));
    if (!frag_stream_info)
        return -1;

    for (i = 0; i < c->fc->nb_streams; i++) {
        // Avoid building frag index if streams lack track id.
        MOVStreamContext *sc = c->fc->streams[i]->priv_data;
        if (sc->id < 0) {
            av_free(frag_stream_info);
            return -1;
        }

        frag_stream_info[i].id = sc->id;
        frag_stream_info[i].sidx_pts = AV_NOPTS_VALUE;
        frag_stream_info[i].tfdt_dts = AV_NOPTS_VALUE;
        frag_stream_info[i].next_trun_dts = AV_NOPTS_VALUE;
        frag_stream_info[i].first_tfra_pts = AV_NOPTS_VALUE;
        frag_stream_info[i].index_base = -1;
        frag_stream_info[i].encryption_index = NULL;
        frag_stream_info[i].stsd_id = -1;
    }

    if (index < c->frag_index.nb_items)
        memmove(c->frag_index.item + index + 1, c->frag_index.item + index,
                (c->frag_index.nb_items - index) * sizeof(*c->frag_index.item));
    if (index <= c->frag_index.current)
        c->frag_index.current++;

    item = &c->frag_index.item[index];
    item->headers_read = 0;
    item->current = 0;
    item->nb_stream_info = c->fc->nb_streams;
    item->moof_offset = offset;
    item->moof_end = 0;
    item->stream_info = frag_stream_info;
    c->frag_index.nb_items++;

    return index;
}

static void fix_frag_index_entries(MOVFragmentIndex *frag_index, int index,
                                   int id, int entries)
{
    int i;
    MOVFragmentStreamInfo * frag_stream_info;

    if (index < 0)
        return;
    for (i = index; i < frag_index->nb_items; i++) {
        frag_stream_info = get_frag_stream_info(frag_index, i, id);
        if (frag_stream_info && frag_stream_info->index_base >= 0)
            frag_stream_info->index_base += entries;
    }
}

static int mov_read_moof(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    // Set by mov_read_tfhd(). mov_read_trun() will reject files missing tfhd.
    c->fragment.found_tfhd = 0;
    c->fragment.implicit_offset = c->fragment.moof_offset;
    av_log(c->fc, AV_LOG_TRACE, "moof offset %"PRIx64"\n", c->fragment.moof_offset);

    if (!c->has_looked_for_mfra && c->use_mfra_for > 0) {
        c->has_looked_for_mfra = 1;
        if (pb->seekable & AVIO_SEEKABLE_NORMAL) {
            int ret;
            av_log(c->fc, AV_LOG_VERBOSE, "stream has moof boxes, will look "
                    "for a mfra\n");
            if ((ret = mov_read_mfra(c, pb)) < 0) {
                av_log(c->fc, AV_LOG_VERBOSE, "found a moof box but failed to "
                        "read the mfra (may be a live ismv)\n");
            }
        } else {
            av_log(c->fc, AV_LOG_VERBOSE, "found a moof box but stream is not "
                    "seekable, can not look for mfra\n");
        }
    }
    c->frag_index.current = update_frag_index(c, c->fragment.moof_offset);
    if (c->frag_index.current >= 0) {
        MOVFragmentIndexItem *item = &c->frag_index.item[c->frag_index.current];
        // Its samples are already in the index.
        if (item->headers_read)
            return 0;
        item->moof_end     = av_sat_add64(avio_tell(pb), atom.size);
        item->headers_read = 1;
    }
    return mov_read_default(c, pb, atom);
}

static void mov_metadata_creation_time(MOVContext *c, AVIOContext *pb, AVDictionary **metadata, int version)
{
    int64_t time;
    if (version == 1) {
        time = avio_rb64(pb);
        avio_rb64(pb);
        if (time < 0) {
            av_log(c->fc, AV_LOG_DEBUG, "creation_time is negative\n");
            return;
        }
    } else {
        time = avio_rb32(pb);
        avio_rb32(pb); /* modification time */
        if (time > 0 && time < 2082844800) {
            av_log(c->fc, AV_LOG_WARNING, "Detected creation time before 1970, parsing as unix timestamp.\n");
            time += 2082844800;
        }
    }
    if (time) {
        time -= 2082844800;  /* seconds between 1904-01-01 and Epoch */

        if ((int64_t)(time * 1000000ULL) / 1000000 != time) {
            av_log(c->fc, AV_LOG_DEBUG, "creation_time is not representable\n");
            return;
        }

        ff_dict_set_timestamp(metadata, "creation_time", time * 1000000);
    }
}

static int mov_read_mdhd(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    int version;
    char language[4] = {0};
    unsigned lang;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    if (sc->time_scale) {
        av_log(c->fc, AV_LOG_ERROR, "Multiple mdhd?\n");
        return AVERROR_INVALIDDATA;
    }

    version = avio_r8(pb);
    if (version > 1) {
        avpriv_request_sample(c->fc, "Version %d", version);
        return AVERROR_PATCHWELCOME;
    }
    avio_rb24(pb); /* flags */
    mov_metadata_creation_time(c, pb, &st->metadata, version);

    sc->time_scale = avio_rb32(pb);
    if (sc->time_scale <= 0) {
        av_log(c->fc, AV_LOG_ERROR, "Invalid mdhd time scale %d, defaulting to 1\n", sc->time_scale);
        sc->time_scale = 1;
    }
    st->duration = (version == 1) ? avio_rb64(pb) : avio_rb32(pb); /* duration */

    if ((version == 1 && st->duration == UINT64_MAX) ||
        (version != 1 && st->duration == UINT32_MAX)) {
        st->duration = 0;
    }

    lang = avio_rb16(pb); /* language */
    if (ff_mov_lang_to_iso639(lang, language))
        av_dict_set(&st->metadata, "language", language, 0);
    avio_rb16(pb); /* quality */

    return 0;
}

static int mov_read_mvhd(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int i;
    int version = avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */

    mov_metadata_creation_time(c, pb, &c->fc->metadata, version);
    c->time_scale = avio_rb32(pb); /* time scale */
    if (c->time_scale <= 0) {
        av_log(c->fc, AV_LOG_ERROR, "Invalid mvhd time scale %d, defaulting to 1\n", c->time_scale);
        c->time_scale = 1;
    }
    av_log(c->fc, AV_LOG_TRACE, "time scale = %i\n", c->time_scale);

    c->duration = (version == 1) ? avio_rb64(pb) : avio_rb32(pb); /* duration */
    avio_rb32(pb); /* preferred scale */

    avio_rb16(pb); /* preferred volume */

    avio_skip(pb, 10); /* reserved */

    /* movie display matrix, store it in main context and use it later on */
    for (i = 0; i < 3; i++) {
        c->movie_display_matrix[i][0] = avio_rb32(pb); // 16.16 fixed point
        c->movie_display_matrix[i][1] = avio_rb32(pb); // 16.16 fixed point
        c->movie_display_matrix[i][2] = avio_rb32(pb); //  2.30 fixed point
    }

    avio_rb32(pb); /* preview time */
    avio_rb32(pb); /* preview duration */
    avio_rb32(pb); /* poster time */
    avio_rb32(pb); /* selection time */
    avio_rb32(pb); /* selection duration */
    avio_rb32(pb); /* current time */
    avio_rb32(pb); /* next track ID */

    return 0;
}

static void set_curr_stream_little_endian(MOVContext *c)
{
    AVStream *st = get_curr_st(c);

    if (!st)
        return;

    switch (st->codecpar->codec_id) {
    case AV_CODEC_ID_PCM_S16BE:
        st->codecpar->codec_id = AV_CODEC_ID_PCM_S16LE;
        break;
    case AV_CODEC_ID_PCM_S24BE:
        st->codecpar->codec_id = AV_CODEC_ID_PCM_S24LE;
        break;
    case AV_CODEC_ID_PCM_S32BE:
        st->codecpar->codec_id = AV_CODEC_ID_PCM_S32LE;
        break;
    case AV_CODEC_ID_PCM_F32BE:
        st->codecpar->codec_id = AV_CODEC_ID_PCM_F32LE;
        break;
    case AV_CODEC_ID_PCM_F64BE:
        st->codecpar->codec_id = AV_CODEC_ID_PCM_F64LE;
        break;
    default:
        break;
    }
}

static int mov_read_enda(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int little_endian = avio_rb16(pb) & 0xFF;
    av_log(c->fc, AV_LOG_TRACE, "enda %d\n", little_endian);
    if (little_endian == 1)
        set_curr_stream_little_endian(c);
    return 0;
}

static int mov_read_pcmc(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int format_flags;
    int version, flags;
    int pcm_sample_size;
    AVFormatContext *fc = c->fc;
    AVStream *st;
    MOVStreamContext *sc;

    if (atom.size < 6) {
        av_log(c->fc, AV_LOG_ERROR, "Empty pcmC box\n");
        return AVERROR_INVALIDDATA;
    }

    version = avio_r8(pb);
    flags   = avio_rb24(pb);

    if (version != 0 || flags != 0) {
        av_log(c->fc, AV_LOG_ERROR,
               "Unsupported 'pcmC' box with version %d, flags: %x",
               version, flags);
        return AVERROR_INVALIDDATA;
    }

    format_flags = avio_r8(pb);
    pcm_sample_size = avio_r8(pb);

    st = get_curr_st(c);
    if (!st)
        return 0;
    sc = st->priv_data;

    if (sc->format == MOV_MP4_FPCM_TAG) {
        switch (pcm_sample_size) {
        case 32:
            st->codecpar->codec_id = AV_CODEC_ID_PCM_F32BE;
            break;
        case 64:
            st->codecpar->codec_id = AV_CODEC_ID_PCM_F64BE;
            break;
        default:
            av_log(fc, AV_LOG_ERROR, "invalid pcm_sample_size %d for %s\n",
                                     pcm_sample_size,
                                     av_fourcc2str(sc->format));
            return AVERROR_INVALIDDATA;
        }
    } else if (sc->format == MOV_MP4_IPCM_TAG) {
        switch (pcm_sample_size) {
        case 16:
            st->codecpar->codec_id = AV_CODEC_ID_PCM_S16BE;
            break;
        case 24:
            st->codecpar->codec_id = AV_CODEC_ID_PCM_S24BE;
            break;
        case 32:
            st->codecpar->codec_id = AV_CODEC_ID_PCM_S32BE;
            break;
        default:
            av_log(fc, AV_LOG_ERROR, "invalid pcm_sample_size %d for %s\n",
                                     pcm_sample_size,
                                     av_fourcc2str(sc->format));
            return AVERROR_INVALIDDATA;
        }
    } else {
        av_log(fc, AV_LOG_ERROR, "'pcmC' with invalid sample entry '%s'\n",
                av_fourcc2str(sc->format));
        return AVERROR_INVALIDDATA;
    }

    if (format_flags & 1) // indicates little-endian format. If not present, big-endian format is used
        set_curr_stream_little_endian(c);
    st->codecpar->bits_per_coded_sample = av_get_bits_per_sample(st->codecpar->codec_id);

    return 0;
}

static int mov_read_colr(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    HEIFItem *item = NULL;
    char color_parameter_type[5] = { 0 };
    uint16_t color_primaries, color_trc, color_matrix;
    int ret;

    st = get_curr_st(c);
    if (!st) {
        item = get_heif_item(c, c->cur_item_id);
        if (!item)
            return 0;
    }

    ret = ffio_read_size(pb, color_parameter_type, 4);
    if (ret < 0)
        return ret;
    if (strncmp(color_parameter_type, "nclx", 4) &&
        strncmp(color_parameter_type, "nclc", 4) &&
        strncmp(color_parameter_type, "prof", 4)) {
        av_log(c->fc, AV_LOG_WARNING, "unsupported color_parameter_type %s\n",
               color_parameter_type);
        return 0;
    }

    if (!strncmp(color_parameter_type, "prof", 4)) {
        AVPacketSideData *sd;
        uint8_t *icc_profile;
        if (st) {
            sd = av_packet_side_data_new(&st->codecpar->coded_side_data,
                                         &st->codecpar->nb_coded_side_data,
                                         AV_PKT_DATA_ICC_PROFILE,
                                         atom.size - 4, 0);
            if (!sd)
                return AVERROR(ENOMEM);
            icc_profile = sd->data;
        } else {
            if (c->heif_icc_profile_items >= c->fc->max_streams) {
                av_log(c->fc, AV_LOG_WARNING,
                       "HEIF ICC profile copies exceed cap %d; ignoring further items\n",
                       c->fc->max_streams);
                return 0;
            }
            av_freep(&item->icc_profile);
            icc_profile = item->icc_profile = av_malloc(atom.size - 4);
            if (!icc_profile) {
                item->icc_profile_size = 0;
                return AVERROR(ENOMEM);
            }
            item->icc_profile_size = atom.size - 4;
            c->heif_icc_profile_items++;
        }
        ret = ffio_read_size(pb, icc_profile, atom.size - 4);
        if (ret < 0) {
            if (st) {
                av_packet_side_data_remove(st->codecpar->coded_side_data,
                                           &st->codecpar->nb_coded_side_data,
                                           AV_PKT_DATA_ICC_PROFILE);
            } else {
                av_freep(&item->icc_profile);
                item->icc_profile_size = 0;
            }
            return ret;
        }
        if (st)
            ((MOVStreamContext *)st->priv_data)->stsd_colr_trc = 1;
    } else if (st) {
        color_primaries = avio_rb16(pb);
        color_trc = avio_rb16(pb);
        color_matrix = avio_rb16(pb);

        av_log(c->fc, AV_LOG_TRACE,
               "%s: pri %d trc %d matrix %d",
               color_parameter_type, color_primaries, color_trc, color_matrix);

        if (!strncmp(color_parameter_type, "nclx", 4)) {
            uint8_t color_range = avio_r8(pb) >> 7;
            av_log(c->fc, AV_LOG_TRACE, " full %"PRIu8"", color_range);
            if (color_range)
                st->codecpar->color_range = AVCOL_RANGE_JPEG;
            else
                st->codecpar->color_range = AVCOL_RANGE_MPEG;
        }

        // Reserved and unassigned values carry no colour information
        if (color_primaries == AVCOL_PRI_RESERVED0 ||
            color_primaries == AVCOL_PRI_RESERVED  ||
            !av_color_primaries_name(color_primaries))
            color_primaries = AVCOL_PRI_UNSPECIFIED;
        if (color_trc == AVCOL_TRC_RESERVED0 ||
            color_trc == AVCOL_TRC_RESERVED  ||
            !av_color_transfer_name(color_trc))
            color_trc = AVCOL_TRC_UNSPECIFIED;
        if (color_matrix == AVCOL_SPC_RESERVED ||
            !av_color_space_name(color_matrix))
            color_matrix = AVCOL_SPC_UNSPECIFIED;

        st->codecpar->color_primaries = color_primaries;
        st->codecpar->color_trc       = color_trc;
        ((MOVStreamContext *)st->priv_data)->stsd_colr_trc = color_trc != AVCOL_TRC_UNSPECIFIED;
        st->codecpar->color_space     = color_matrix;
        av_log(c->fc, AV_LOG_TRACE, "\n");
    }
    return 0;
}

static int mov_read_gama(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st = get_curr_st(c);
    MOVStreamContext *sc;
    double gamma;

    if (!st || atom.size < 4)
        return 0;
    sc = st->priv_data;

    gamma = avio_rb32(pb) / 65536.0;
    av_log(c->fc, AV_LOG_TRACE, "gama %f\n", gamma);

    if (fabs(gamma - 2.2) < 0.01)
        sc->stsd_gama_trc = AVCOL_TRC_GAMMA22;
    else if (fabs(gamma - 2.8) < 0.01)
        sc->stsd_gama_trc = AVCOL_TRC_GAMMA28;
    return 0;
}

static int mov_read_fiel(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    unsigned mov_field_order;
    enum AVFieldOrder decoded_field_order = AV_FIELD_UNKNOWN;

    if (c->fc->nb_streams < 1) // will happen with jp2 files
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    if (atom.size < 2)
        return AVERROR_INVALIDDATA;
    mov_field_order = avio_rb16(pb);
    if ((mov_field_order & 0xFF00) == 0x0100)
        decoded_field_order = AV_FIELD_PROGRESSIVE;
    else if ((mov_field_order & 0xFF00) == 0x0200) {
        switch (mov_field_order & 0xFF) {
        case 0x01: decoded_field_order = AV_FIELD_TT;
                   break;
        case 0x06: decoded_field_order = AV_FIELD_BB;
                   break;
        case 0x09: decoded_field_order = AV_FIELD_TB;
                   break;
        case 0x0E: decoded_field_order = AV_FIELD_BT;
                   break;
        }
    }
    if (decoded_field_order == AV_FIELD_UNKNOWN && mov_field_order) {
        av_log(c->fc, AV_LOG_ERROR, "Unknown MOV field order 0x%04x\n", mov_field_order);
    }
    st->codecpar->field_order = decoded_field_order;

    return 0;
}

static int mov_realloc_extradata(AVCodecParameters *par, MOVAtom atom)
{
    int err = 0;
    uint64_t size = (uint64_t)par->extradata_size + atom.size + 8 + AV_INPUT_BUFFER_PADDING_SIZE;
    if (size > INT_MAX || (uint64_t)atom.size > INT_MAX)
        return AVERROR_INVALIDDATA;
    if ((err = av_reallocp(&par->extradata, size)) < 0) {
        par->extradata_size = 0;
        return err;
    }
    par->extradata_size = size - AV_INPUT_BUFFER_PADDING_SIZE;
    return 0;
}

/* Read a whole atom into the extradata return the size of the atom read, possibly truncated if != atom.size */
static int64_t mov_read_atom_into_extradata(MOVContext *c, AVIOContext *pb, MOVAtom atom,
                                        AVCodecParameters *par, uint8_t *buf)
{
    int64_t result = atom.size;
    int err;

    AV_WB32(buf    , atom.size + 8);
    AV_WL32(buf + 4, atom.type);
    err = ffio_read_size(pb, buf + 8, atom.size);
    if (err < 0) {
        par->extradata_size -= atom.size;
        return err;
    } else if (err < atom.size) {
        av_log(c->fc, AV_LOG_WARNING, "truncated extradata\n");
        par->extradata_size -= atom.size - err;
        result = err;
    }
    memset(buf + 8 + err, 0, AV_INPUT_BUFFER_PADDING_SIZE);
    return result;
}

/* FIXME modify QDM2/SVQ3/H.264 decoders to take full atom as extradata */
static int mov_read_extradata(MOVContext *c, AVIOContext *pb, MOVAtom atom,
                              enum AVCodecID codec_id)
{
    AVStream *st;
    uint64_t original_size;
    int err;

    if (c->fc->nb_streams < 1) // will happen with jp2 files
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    if (st->codecpar->codec_id != codec_id)
        return 0; /* unexpected codec_id - don't mess with extradata */

    original_size = st->codecpar->extradata_size;
    err = mov_realloc_extradata(st->codecpar, atom);
    if (err)
        return err;

    err =  mov_read_atom_into_extradata(c, pb, atom, st->codecpar,  st->codecpar->extradata + original_size);
    if (err < 0)
        return err;
    return 0; // Note: this is the original behavior to ignore truncation.
}

/* wrapper functions for reading ALAC/AVS/MJPEG/MJPEG2000 extradata atoms only for those codecs */
static int mov_read_alac(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    return mov_read_extradata(c, pb, atom, AV_CODEC_ID_ALAC);
}

static int mov_read_avss(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    return mov_read_extradata(c, pb, atom, AV_CODEC_ID_CAVS);
}

static int mov_read_jp2h(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    return mov_read_extradata(c, pb, atom, AV_CODEC_ID_JPEG2000);
}

static int mov_read_dpxe(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    return mov_read_extradata(c, pb, atom, AV_CODEC_ID_R10K);
}

static int mov_read_avid(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int ret = mov_read_extradata(c, pb, atom, AV_CODEC_ID_AVUI);
    if (!ret)
        ret = mov_read_extradata(c, pb, atom, AV_CODEC_ID_DNXHD);
    return ret;
}

static int mov_read_targa_y216(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int ret = mov_read_extradata(c, pb, atom, AV_CODEC_ID_TARGA_Y216);

    if (!ret && c->fc->nb_streams >= 1) {
        AVCodecParameters *par = c->fc->streams[c->fc->nb_streams-1]->codecpar;
        if (par->extradata_size >= 40) {
            par->height = AV_RB16(&par->extradata[36]);
            par->width  = AV_RB16(&par->extradata[38]);
        }
    }
    return ret;
}

static int mov_read_ares(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    if (c->fc->nb_streams >= 1) {
        AVStream *const  st = c->fc->streams[c->fc->nb_streams - 1];
        FFStream *const sti = ffstream(st);
        AVCodecParameters *par = st->codecpar;

        if (par->codec_tag == MKTAG('A', 'V', 'i', 'n') &&
            par->codec_id == AV_CODEC_ID_H264 &&
            atom.size > 11) {
            int cid;
            avio_skip(pb, 10);
            cid = avio_rb16(pb);
            /* For AVID AVCI50, force width of 1440 to be able to select the correct SPS and PPS */
            if (cid == 0xd4d || cid == 0xd4e)
                par->width = 1440;
            return 0;
        } else if ((par->codec_tag == MKTAG('A', 'V', 'd', '1') ||
                    par->codec_tag == MKTAG('A', 'V', 'j', '2') ||
                    par->codec_tag == MKTAG('A', 'V', 'd', 'n')) &&
                   atom.size >= 24) {
            int num, den;
            avio_skip(pb, 12);
            num = avio_rb32(pb);
            den = avio_rb32(pb);
            if (num <= 0 || den <= 0)
                return 0;
            switch (avio_rb32(pb)) {
            case 2:
                if (den >= INT_MAX / 2)
                    return 0;
                den *= 2;
                av_fallthrough;
            case 1:
                sti->display_aspect_ratio = (AVRational){ num, den };
                av_fallthrough;
            default:
                return 0;
            }
        }
    }

    return mov_read_avid(c, pb, atom);
}

static int mov_read_aclr(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int ret = 0;
    int length = 0;
    uint64_t original_size;
    if (c->fc->nb_streams >= 1) {
        AVCodecParameters *par = c->fc->streams[c->fc->nb_streams-1]->codecpar;
        if (par->codec_id == AV_CODEC_ID_H264)
            return 0;
        if (atom.size == 16) {
            original_size = par->extradata_size;
            ret = mov_realloc_extradata(par, atom);
            if (!ret) {
                length =  mov_read_atom_into_extradata(c, pb, atom, par, par->extradata + original_size);
                if (length == atom.size) {
                    const uint8_t range_value = par->extradata[original_size + 19];
                    switch (range_value) {
                    case 1:
                        par->color_range = AVCOL_RANGE_MPEG;
                        break;
                    case 2:
                        par->color_range = AVCOL_RANGE_JPEG;
                        break;
                    default:
                        av_log(c->fc, AV_LOG_WARNING, "ignored unknown aclr value (%d)\n", range_value);
                        break;
                    }
                    ff_dlog(c->fc, "color_range: %d\n", par->color_range);
                } else {
                  /* For some reason the whole atom was not added to the extradata */
                  av_log(c->fc, AV_LOG_ERROR, "aclr not decoded - incomplete atom\n");
                }
            } else {
                av_log(c->fc, AV_LOG_ERROR, "aclr not decoded - unable to add atom to extradata\n");
            }
        } else {
            av_log(c->fc, AV_LOG_WARNING, "aclr not decoded - unexpected size %"PRId64"\n", atom.size);
        }
    }

    return ret;
}

static int mov_read_svq3(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    return mov_read_extradata(c, pb, atom, AV_CODEC_ID_SVQ3);
}

static int mov_read_wave(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    int ret;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    if ((uint64_t)atom.size > (1<<30))
        return AVERROR_INVALIDDATA;

    if (st->codecpar->codec_id == AV_CODEC_ID_QDM2 ||
        st->codecpar->codec_id == AV_CODEC_ID_QDMC ||
        st->codecpar->codec_id == AV_CODEC_ID_SPEEX ||
        st->codecpar->codec_id == AV_CODEC_ID_OPUS ||
        st->codecpar->codec_id == AV_CODEC_ID_VORBIS) {
        // Pass the entire wave payload to the decoder.
        ret = ff_get_extradata(c->fc, st->codecpar, pb, atom.size);
        if (ret < 0)
            return ret;
        if (st->codecpar->codec_id == AV_CODEC_ID_OPUS) {
            if (st->codecpar->extradata_size < 19)
                return AVERROR_INVALIDDATA;
            st->codecpar->initial_padding = AV_RL16(st->codecpar->extradata + 10);
        }
    } else if (atom.size > 8) { /* to read frma, esds atoms */
        if (st->codecpar->codec_id == AV_CODEC_ID_ALAC && atom.size >= 24) {
            uint64_t buffer;
            ret = ffio_ensure_seekback(pb, 8);
            if (ret < 0)
                return ret;
            buffer = avio_rb64(pb);
            atom.size -= 8;
            if (  (buffer & 0xFFFFFFFF) == MKBETAG('f','r','m','a')
                && buffer >> 32 <= atom.size
                && buffer >> 32 >= 8) {
                avio_skip(pb, -8);
                atom.size += 8;
            } else if (!st->codecpar->extradata_size) {
#define ALAC_EXTRADATA_SIZE 36
                st->codecpar->extradata = av_mallocz(ALAC_EXTRADATA_SIZE + AV_INPUT_BUFFER_PADDING_SIZE);
                if (!st->codecpar->extradata)
                    return AVERROR(ENOMEM);
                st->codecpar->extradata_size = ALAC_EXTRADATA_SIZE;
                AV_WB32(st->codecpar->extradata    , ALAC_EXTRADATA_SIZE);
                AV_WL32(st->codecpar->extradata + 4, MKTAG('a','l','a','c'));
                AV_WB64(st->codecpar->extradata + 12, buffer);
                avio_read(pb, st->codecpar->extradata + 20, 16);
                avio_skip(pb, atom.size - 24);
                return 0;
            }
        }
        if ((ret = mov_read_default(c, pb, atom)) < 0)
            return ret;
    } else
        avio_skip(pb, atom.size);
    return 0;
}

/**
 * This function reads atom content and puts data in extradata without tag
 * nor size unlike mov_read_extradata.
 */
static int mov_read_glbl(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    int ret;

    st = get_curr_st(c);
    if (!st)
        return 0;

    if ((uint64_t)atom.size > (1<<30))
        return AVERROR_INVALIDDATA;

    if (atom.type == MKTAG('v','v','c','C')) {
        avio_skip(pb, 4);
        atom.size -= 4;
    }

    if (atom.size >= 10) {
        // Broken files created by legacy versions of libavformat will
        // wrap a whole fiel atom inside of a glbl atom.
        unsigned size = avio_rb32(pb);
        unsigned type = avio_rl32(pb);
        if (avio_feof(pb))
            return AVERROR_INVALIDDATA;
        avio_seek(pb, -8, SEEK_CUR);
        if (type == MKTAG('f','i','e','l') && size == atom.size)
            return mov_read_default(c, pb, atom);
    }
    if (st->codecpar->extradata_size > 1 && st->codecpar->extradata) {
        av_log(c->fc, AV_LOG_WARNING, "ignoring multiple glbl\n");
        return 0;
    }
    ret = ff_get_extradata(c->fc, st->codecpar, pb, atom.size);
    if (ret < 0)
        return ret;
    if (atom.type == MKTAG('h','v','c','C') && st->codecpar->codec_tag == MKTAG('d','v','h','1'))
        /* HEVC-based Dolby Vision derived from hvc1.
           Happens to match with an identifier
           previously utilized for DV. Thus, if we have
           the hvcC extradata box available as specified,
           set codec to HEVC */
        st->codecpar->codec_id = AV_CODEC_ID_HEVC;

    return 0;
}

static int mov_read_dvc1(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    uint8_t profile_level;
    int ret;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    if (atom.size >= (1<<28) || atom.size < 7)
        return AVERROR_INVALIDDATA;

    profile_level = avio_r8(pb);
    if ((profile_level & 0xf0) != 0xc0)
        return 0;

    avio_seek(pb, 6, SEEK_CUR);
    ret = ff_get_extradata(c->fc, st->codecpar, pb, atom.size - 7);
    if (ret < 0)
        return ret;

    return 0;
}

static int mov_find_tref_id(const MovTref *tag, uint32_t id)
{
    for (int i = 0; i < tag->nb_id; i++) {
        if (tag->id[i] == id)
            return 1;
    }
    return 0;
}

static int mov_add_tref_id(MovTref *tag, uint32_t id)
{
    int ret = mov_find_tref_id(tag, id);

    if (!ret) {
        uint32_t *tmp = av_realloc_array(tag->id, tag->nb_id + 1, sizeof(*tag->id));
        if (!tmp)
            return AVERROR(ENOMEM);
        tag->id = tmp;
        tag->id[tag->nb_id++] = id;
    }

    return 0;
}

static MovTref *mov_find_tref_tag(const MOVStreamContext *sc, uint32_t name)
{
    for (int i = 0; i < sc->nb_tref_tags; i++) {
        MovTref *entry = &sc->tref_tags[i];

        if (entry->name == name)
            return entry;
    }
    return NULL;
}

static MovTref *mov_add_tref_tag(MOVStreamContext *sc, uint32_t name)
{
    MovTref *tag = mov_find_tref_tag(sc, name);

    if (!tag) {
        MovTref *tmp = av_realloc_array(sc->tref_tags, sc->nb_tref_tags + 1,
                                       sizeof(*sc->tref_tags));
        if (!tmp)
            return NULL;
        sc->tref_tags = tmp;
        tag = &sc->tref_tags[sc->nb_tref_tags++];
        *tag = (MovTref){ .name = name };
    }

    return tag;
}

static int mov_read_cdsc_rndr(MOVContext* c, AVIOContext* pb, MOVAtom atom)
{
    AVStream* st;
    MOVStreamContext* sc;

    if (c->fc->nb_streams < 1)
        return 0;

    if (atom.size > 4) {
        av_log(c->fc, AV_LOG_ERROR, "Only a single tref of type cdsc/rndr is supported\n");
        return AVERROR_PATCHWELCOME;
    }
    if (atom.size < 4)
        return AVERROR_INVALIDDATA;

    st = get_curr_st(c);
    if (!st)
        return 0;
    sc = st->priv_data;

    MovTref *tag = mov_add_tref_tag(sc, atom.type);
    if (!tag)
        return AVERROR(ENOMEM);

    int ret = mov_add_tref_id(tag, avio_rb32(pb));
    if (ret < 0)
        return ret;

    return 0;
}

static int mov_read_sbas(MOVContext* c, AVIOContext* pb, MOVAtom atom)
{
    AVStream* st;
    MOVStreamContext* sc;

    if (c->fc->nb_streams < 1)
        return 0;

    /* For SBAS this should be fine - though beware if someone implements a
     * tref atom processor that doesn't drop down to default then this may
     * be lost. */
    if (atom.size > 4) {
        av_log(c->fc, AV_LOG_ERROR, "Only a single tref of type sbas is supported\n");
        return AVERROR_PATCHWELCOME;
    }
    if (atom.size < 4)
        return AVERROR_INVALIDDATA;

    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    MovTref *tag = mov_add_tref_tag(sc, atom.type);
    if (!tag)
        return AVERROR(ENOMEM);

    int ret = mov_add_tref_id(tag, avio_rb32(pb));
    if (ret < 0)
        return ret;

    return 0;
}

static int mov_read_vdep(MOVContext* c, AVIOContext* pb, MOVAtom atom)
{
    AVStream* st;
    MOVStreamContext* sc;

    if (c->fc->nb_streams < 1)
        return 0;

    if (atom.size > 4)
        av_log(c->fc, AV_LOG_WARNING, "More than one vdep reference is not supported.\n");
    if (atom.size < 4)
        return AVERROR_INVALIDDATA;

    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    MovTref *tag = mov_add_tref_tag(sc, atom.type);
    if (!tag)
        return AVERROR(ENOMEM);

    int ret = mov_add_tref_id(tag, avio_rb32(pb));
    if (ret < 0)
        return ret;

    return 0;
}

/**
 * An strf atom is a BITMAPINFOHEADER struct. This struct is 40 bytes itself,
 * but can have extradata appended at the end after the 40 bytes belonging
 * to the struct.
 */
static int mov_read_strf(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    int ret;

    if (c->fc->nb_streams < 1)
        return 0;
    if (atom.size <= 40)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    if ((uint64_t)atom.size > (1<<30))
        return AVERROR_INVALIDDATA;

    avio_skip(pb, 40);
    ret = ff_get_extradata(c->fc, st->codecpar, pb, atom.size - 40);
    if (ret < 0)
        return ret;

    return 0;
}

static int mov_read_stco(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    unsigned int i, entries;

    if (c->trak_index < 0) {
        av_log(c->fc, AV_LOG_WARNING, "STCO outside TRAK\n");
        return 0;
    }
    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */

    // Clamp allocation size for `chunk_offsets` -- don't throw an error for an
    // invalid count since the EOF path doesn't throw either.
    entries = avio_rb32(pb);
    entries =
        FFMIN(entries,
              FFMAX(0, (atom.size - 8) /
                           (atom.type == MKTAG('s', 't', 'c', 'o') ? 4 : 8)));

    if (!entries)
        return 0;

    if (sc->chunk_offsets) {
        av_log(c->fc, AV_LOG_WARNING, "Ignoring duplicated STCO atom\n");
        return 0;
    }

    av_free(sc->chunk_offsets);
    sc->chunk_count = 0;
    sc->chunk_offsets = av_malloc_array(entries, sizeof(*sc->chunk_offsets));
    if (!sc->chunk_offsets)
        return AVERROR(ENOMEM);
    sc->chunk_count = entries;

    if      (atom.type == MKTAG('s','t','c','o'))
        for (i = 0; i < entries && !pb->eof_reached; i++)
            sc->chunk_offsets[i] = avio_rb32(pb);
    else if (atom.type == MKTAG('c','o','6','4'))
        for (i = 0; i < entries && !pb->eof_reached; i++) {
            sc->chunk_offsets[i] = avio_rb64(pb);
            if (sc->chunk_offsets[i] < 0) {
                av_log(c->fc, AV_LOG_WARNING, "Impossible chunk_offset\n");
                sc->chunk_offsets[i] = 0;
            }
        }
    else
        return AVERROR_INVALIDDATA;

    sc->chunk_count = i;

    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_WARNING, "reached eof, corrupted STCO atom\n");
        return AVERROR_EOF;
    }

    return 0;
}

static int mov_codec_id(AVStream *st, uint32_t format)
{
    int id = ff_codec_get_id(ff_codec_movaudio_tags, format);

    if (id <= 0 &&
        ((format & 0xFFFF) == 'm' + ('s' << 8) ||
         (format & 0xFFFF) == 'T' + ('S' << 8)))
        id = ff_codec_get_id(ff_codec_wav_tags, av_bswap32(format) & 0xFFFF);

    if (st->codecpar->codec_type != AVMEDIA_TYPE_VIDEO && id > 0) {
        st->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
    } else if (st->codecpar->codec_type != AVMEDIA_TYPE_AUDIO &&
               /* skip old ASF MPEG-4 tag */
               format && format != MKTAG('m','p','4','s')) {
        id = ff_codec_get_id(ff_codec_movvideo_tags, format);
        if (id <= 0)
            id = ff_codec_get_id(ff_codec_bmp_tags, format);
        if (id > 0)
            st->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
        else if (st->codecpar->codec_type == AVMEDIA_TYPE_DATA ||
                    (st->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE &&
                    st->codecpar->codec_id == AV_CODEC_ID_NONE)) {
            id = ff_codec_get_id(ff_codec_movsubtitle_tags, format);
            if (id <= 0) {
                id = (format == MOV_MP4_TTML_TAG || format == MOV_ISMV_TTML_TAG) ?
                     AV_CODEC_ID_TTML : id;
            }

            if (id > 0)
                st->codecpar->codec_type = AVMEDIA_TYPE_SUBTITLE;
            else
                id = ff_codec_get_id(ff_codec_movdata_tags, format);
        }
    }

    st->codecpar->codec_tag = format;

    return id;
}

static int mov_parse_stsd_video(MOVContext *c, AVIOContext *pb,
                                AVStream *st, MOVStreamContext *sc, int index)
{
    uint32_t palette[256] = { 0 };
    char codec_name[3 * 31 + 1] = { 0 };
    uint32_t id = 0;

    if (c->isom) {
        avio_skip(pb, 2);  /* pre_defined */
        avio_skip(pb, 2);  /* reserved */
        avio_skip(pb, 12); /* pre_defined */
    } else {
        avio_rb16(pb); /* version */
        avio_rb16(pb); /* revision level */
        id = avio_rl32(pb); /* vendor */
        av_dict_set(&st->metadata, "vendor_id", av_fourcc2str(id), 0);
        avio_rb32(pb); /* temporal quality */
        avio_rb32(pb); /* spatial quality */
    }

    st->codecpar->width  = avio_rb16(pb); /* width */
    st->codecpar->height = avio_rb16(pb); /* height */

    avio_rb32(pb); /* horiz resolution */
    avio_rb32(pb); /* vert resolution */
    avio_rb32(pb); /* data size, always 0 */
    avio_rb16(pb); /* frames per samples */

    mov_read_compressor_name(pb, c->isom || id == MKTAG('F', 'F', 'M', 'P'), codec_name);

    if (codec_name[0])
        av_dict_set(&st->metadata, "encoder", codec_name, 0);

    /* codec_tag YV12 triggers an UV swap in rawdec.c */
    if (!strncmp(codec_name, "Planar Y'CbCr 8-bit 4:2:0", 25)) {
        st->codecpar->codec_tag = MKTAG('I', '4', '2', '0');
        st->codecpar->width &= ~1;
        st->codecpar->height &= ~1;
    }
    /* Flash Media Server uses tag H.263 with Sorenson Spark */
    if (st->codecpar->codec_tag == MKTAG('H','2','6','3') &&
        !strncmp(codec_name, "Sorenson H263", 13))
        st->codecpar->codec_id = AV_CODEC_ID_FLV1;

    if (ff_get_qtpalette(st->codecpar->codec_id, pb,
                         &st->codecpar->bits_per_coded_sample, palette) && sc->stsd_data) {
        sc->stsd_data[index].palette = av_memdup(palette, AVPALETTE_SIZE);
        if (!sc->stsd_data[index].palette)
            return AVERROR(ENOMEM);
    }
    return 0;
}

static int mov_parse_stsd_audio(MOVContext *c, AVIOContext *pb,
                                AVStream *st, MOVStreamContext *sc)
{
    int bits_per_sample, flags;
    uint16_t version = avio_rb16(pb);
    uint32_t id = 0;
    AVDictionaryEntry *compatible_brands = av_dict_get(c->fc->metadata, "compatible_brands", NULL, AV_DICT_MATCH_CASE);
    int channel_count;

    if (c->isom)
        avio_skip(pb, 6); /* reserved */
    else {
        avio_rb16(pb); /* revision level */
        id = avio_rl32(pb); /* vendor */
        av_dict_set(&st->metadata, "vendor_id", av_fourcc2str(id), 0);
    }

    channel_count = avio_rb16(pb);

    av_channel_layout_uninit(&st->codecpar->ch_layout);
    st->codecpar->ch_layout.nb_channels = channel_count;
    st->codecpar->bits_per_coded_sample = avio_rb16(pb); /* sample size */
    av_log(c->fc, AV_LOG_TRACE, "audio channels %d\n", channel_count);

    sc->audio_cid = avio_rb16(pb);
    avio_rb16(pb); /* packet size = 0 */

    st->codecpar->sample_rate = ((avio_rb32(pb) >> 16));

    // Read QT version 1 fields. In version 0 these do not exist.
    av_log(c->fc, AV_LOG_TRACE, "version =%d, isom =%d\n", version, c->isom);
    if (!c->isom ||
        (compatible_brands && strstr(compatible_brands->value, "qt  ")) ||
        (sc->stsd_version == 0 && version > 0)) {
        if (version == 1) {
            sc->samples_per_frame = avio_rb32(pb);
            avio_rb32(pb); /* bytes per packet */
            sc->bytes_per_frame = avio_rb32(pb);
            avio_rb32(pb); /* bytes per sample */
        } else if (version == 2) {
            double sample_rate;

            avio_rb32(pb); /* sizeof struct only */
            sample_rate = av_int2double(avio_rb64(pb));

            if (sample_rate < 0 || sample_rate > INT_MAX ||
                isnan(sample_rate)) {
                av_log(c->fc, AV_LOG_ERROR, "Invalid sample rate %g\n",
                       sample_rate);
                return AVERROR_INVALIDDATA;
            }
            st->codecpar->sample_rate = sample_rate;
            channel_count = avio_rb32(pb);
            st->codecpar->ch_layout.order = AV_CHANNEL_ORDER_UNSPEC;
            st->codecpar->ch_layout.nb_channels = channel_count;
            avio_rb32(pb); /* always 0x7F000000 */
            st->codecpar->bits_per_coded_sample = avio_rb32(pb);

            flags = avio_rb32(pb); /* lpcm format specific flag */
            sc->bytes_per_frame   = avio_rb32(pb);
            sc->samples_per_frame = avio_rb32(pb);
            if (st->codecpar->codec_tag == MKTAG('l','p','c','m'))
                st->codecpar->codec_id =
                    ff_mov_get_lpcm_codec_id(st->codecpar->bits_per_coded_sample,
                                             flags);
        }
        if (version == 0 || (version == 1 && sc->audio_cid != -2)) {
            /* can't correctly handle variable sized packet as audio unit */
            switch (st->codecpar->codec_id) {
            case AV_CODEC_ID_MP2:
            case AV_CODEC_ID_MP3:
                ffstream(st)->need_parsing = AVSTREAM_PARSE_FULL;
                break;
            }
        }
    }

    if (sc->format == 0) {
        if (st->codecpar->bits_per_coded_sample == 8)
            st->codecpar->codec_id = mov_codec_id(st, MKTAG('r','a','w',' '));
        else if (st->codecpar->bits_per_coded_sample == 16)
            st->codecpar->codec_id = mov_codec_id(st, MKTAG('t','w','o','s'));
    }

    switch (st->codecpar->codec_id) {
    case AV_CODEC_ID_PCM_S8:
    case AV_CODEC_ID_PCM_U8:
        if (st->codecpar->bits_per_coded_sample == 16)
            st->codecpar->codec_id = AV_CODEC_ID_PCM_S16BE;
        break;
    case AV_CODEC_ID_PCM_S16LE:
    case AV_CODEC_ID_PCM_S16BE:
        if (st->codecpar->bits_per_coded_sample == 8)
            st->codecpar->codec_id = AV_CODEC_ID_PCM_S8;
        else if (st->codecpar->bits_per_coded_sample == 24)
            st->codecpar->codec_id =
                st->codecpar->codec_id == AV_CODEC_ID_PCM_S16BE ?
                AV_CODEC_ID_PCM_S24BE : AV_CODEC_ID_PCM_S24LE;
        else if (st->codecpar->bits_per_coded_sample == 32)
             st->codecpar->codec_id =
                st->codecpar->codec_id == AV_CODEC_ID_PCM_S16BE ?
                AV_CODEC_ID_PCM_S32BE : AV_CODEC_ID_PCM_S32LE;
        break;
    /* set values for old format before stsd version 1 appeared */
    case AV_CODEC_ID_MACE3:
        sc->samples_per_frame = 6;
        sc->bytes_per_frame   = 2 * st->codecpar->ch_layout.nb_channels;
        break;
    case AV_CODEC_ID_MACE6:
        sc->samples_per_frame = 6;
        sc->bytes_per_frame   = 1 * st->codecpar->ch_layout.nb_channels;
        break;
    case AV_CODEC_ID_ADPCM_IMA_QT:
        sc->samples_per_frame = st->codecpar->frame_size = 64;
        sc->bytes_per_frame   = 34 * st->codecpar->ch_layout.nb_channels;
        break;
    case AV_CODEC_ID_GSM:
        sc->samples_per_frame = 160;
        sc->bytes_per_frame   = 33;
        break;
    default:
        break;
    }

    bits_per_sample = av_get_bits_per_sample(st->codecpar->codec_id);
    if (bits_per_sample && (bits_per_sample >> 3) * (uint64_t)st->codecpar->ch_layout.nb_channels <= INT_MAX) {
        st->codecpar->bits_per_coded_sample = bits_per_sample;
        sc->sample_size = (bits_per_sample >> 3) * st->codecpar->ch_layout.nb_channels;
    }

    return 0;
}

static void mov_parse_stsd_subtitle(MOVContext *c, AVIOContext *pb,
                                    AVStream *st, MOVStreamContext *sc,
                                    int64_t size)
{
    // ttxt stsd contains display flags, justification, background
    // color, fonts, and default styles, so fake an atom to read it
    MOVAtom fake_atom = { .size = size };
    // mp4s contains a regular esds atom, dfxp ISMV TTML has no content
    // in extradata unlike stpp MP4 TTML.
    if (st->codecpar->codec_tag != AV_RL32("mp4s") &&
        st->codecpar->codec_tag != MOV_ISMV_TTML_TAG)
        mov_read_glbl(c, pb, fake_atom);
    st->codecpar->width  = sc->width;
    st->codecpar->height = sc->height;
}

static int mov_parse_stsd_data(MOVContext *c, AVIOContext *pb,
                                AVStream *st, MOVStreamContext *sc,
                                int64_t size)
{
    int ret;

    if (st->codecpar->codec_tag == MKTAG('t','m','c','d')) {
        if ((int)size != size)
            return AVERROR(ENOMEM);

        ret = ff_get_extradata(c->fc, st->codecpar, pb, size);
        if (ret < 0)
            return ret;
        if (size > 16) {
            MOVStreamContext *tmcd_ctx = st->priv_data;
            int val;
            val = AV_RB32(st->codecpar->extradata + 4);
            tmcd_ctx->tmcd_flags = val;
            st->avg_frame_rate.num = AV_RB32(st->codecpar->extradata + 8); /* timescale */
            st->avg_frame_rate.den = AV_RB32(st->codecpar->extradata + 12); /* frameDuration */
            tmcd_ctx->tmcd_nb_frames = st->codecpar->extradata[16]; /* number of frames */
            if (size > 30) {
                uint32_t len = AV_RB32(st->codecpar->extradata + 18); /* name atom length */
                uint32_t format = AV_RB32(st->codecpar->extradata + 22);
                if (format == AV_RB32("name") && (int64_t)size >= (int64_t)len + 18) {
                    uint16_t str_size = AV_RB16(st->codecpar->extradata + 26); /* string length */
                    if (str_size > 0 && size >= (int)str_size + 30 &&
                        st->codecpar->extradata[30] /* Don't add empty string */) {
                        char *reel_name = av_malloc(str_size + 1);
                        if (!reel_name)
                            return AVERROR(ENOMEM);
                        memcpy(reel_name, st->codecpar->extradata + 30, str_size);
                        reel_name[str_size] = 0; /* Add null terminator */
                        av_dict_set(&st->metadata, "reel_name", reel_name,
                                    AV_DICT_DONT_STRDUP_VAL);
                    }
                }
            }
        }
    } else if (st->codecpar->codec_id == AV_CODEC_ID_ITUT_T35) {
        int t35_identifier_length = avio_r8(pb);

        if (t35_identifier_length <= 0 || t35_identifier_length >= size)
            return AVERROR_INVALIDDATA;

        ret = ff_get_extradata(c->fc, st->codecpar, pb, t35_identifier_length);
        if (ret < 0)
            return ret;

        int hrsd_len = size - t35_identifier_length - 1;
        if (hrsd_len > 0) {
            uint8_t *hrsd_str = av_malloc(hrsd_len + 1);
            if (!hrsd_str)
                return AVERROR(ENOMEM);

            ret = ffio_read_size(pb, hrsd_str, hrsd_len);
            if (ret < 0) {
                av_free(hrsd_str);
                return ret;
            }
            if (hrsd_str[0]) {
                hrsd_str[hrsd_len] = 0;
                ret = av_dict_set(&st->metadata, "description", hrsd_str, AV_DICT_DONT_OVERWRITE);
            }
            av_free(hrsd_str);
        }
    } else {
        /* other codec type, just skip (rtp, mp4s ...) */
        avio_skip(pb, size);
    }
    return 0;
}

static int mov_uncv_set_pix_fmt(AVFormatContext *fc, AVStream *st,
                                MOVStreamContext *sc)
{
    const MOVUncc *uncc = sc->uncc;
    const MOVCmpd *cmpd = sc->cmpd;
    const MOVUnccComponent *comp;
    MOVComponentType type;
    uint32_t component_index;

    if (!uncc) {
        av_log(fc, AV_LOG_ERROR, "uncC box is missing\n");
        return AVERROR_INVALIDDATA;
    }

    if (uncc->version == 1) {
        switch (uncc->profile) {
        case MKTAG('r','g','b','3'):
            st->codecpar->format = AV_PIX_FMT_RGB24;
            break;
        case MKTAG('r','g','b','a'):
            st->codecpar->format = AV_PIX_FMT_RGBA;
            break;
        default:
            avpriv_request_sample(fc, "Unknown uncC profile %s",
                av_fourcc2str(uncc->profile));
            return AVERROR_PATCHWELCOME;
        }
    } else if (uncc->version == 0) {
        if (!cmpd) {
            av_log(fc, AV_LOG_ERROR, "cmpd box is missing\n");
            return AVERROR_INVALIDDATA;
        }

        for (uint32_t i = 0; i < uncc->component_count; i++) {
            comp = &uncc->components[i];

            if (comp->component_index >= cmpd->component_count) {
                av_log(fc, AV_LOG_ERROR, "Component index out of range\n");
                return AVERROR_INVALIDDATA;
            }

            component_index = uncc->components[i].component_index;
            type = cmpd->component_types[component_index];

            if (type != MOV_CMPD_TYPE_MONOCHROME) {
                avpriv_request_sample(fc, "cmpd: unsupported component type %u", type);
                return AVERROR_PATCHWELCOME;
            }

            switch (comp->component_format) {
            case 0:
                /* unsigned_integer */
                break;
            case 1:
                avpriv_request_sample(fc, "uncC: floating point component");
                return AVERROR_PATCHWELCOME;
            case 2:
                avpriv_request_sample(fc,
                    "uncC: complex floating point component");
                return AVERROR_PATCHWELCOME;
            case 3:
                avpriv_request_sample(fc, "uncC: signed integer component");
                return AVERROR_PATCHWELCOME;
            default:
                av_log(fc, AV_LOG_ERROR,
                    "uncC: Unknown component format %"PRIu8"\n",
                    comp->component_format);
                return AVERROR_INVALIDDATA;
            }

            if (comp->component_align_size) {
                /* If 0, the component value is coded on bit_depth bits exactly */
                avpriv_request_sample(fc, "uncC: align_size %u",
                    comp->component_align_size);
                return AVERROR_PATCHWELCOME;
            }
        }

        switch (uncc->sampling_type) {
        case 0:
            /* 444 (No subsampling) */
            break;
        case 1:
            avpriv_request_sample(fc, "uncC: 422 sampling");
            return AVERROR_PATCHWELCOME;
        case 2:
            avpriv_request_sample(fc, "uncC: 420 sampling");
            return AVERROR_PATCHWELCOME;
        case 3:
            avpriv_request_sample(fc, "uncC: 411 sampling");
            return AVERROR_PATCHWELCOME;
        default:
            av_log(fc, AV_LOG_ERROR, "uncC: Unknown sampling type %u\n",
                uncc->sampling_type);
            return AVERROR_INVALIDDATA;
        }

        switch (uncc->interleave_type) {
        case 0:
            /* Component Interleaving (planar) */
            break;
        case 1:
            /* Pixel Interleaving (packed) */
            break;
        case 2:
            /* Mixed Interleaving */
            avpriv_request_sample(fc, "uncC: Mixed Interleaving");
            return AVERROR_PATCHWELCOME;
        case 3:
            /* Row Interleaving */
            avpriv_request_sample(fc, "uncC: Row Interleaving");
            return AVERROR_PATCHWELCOME;
        case 4:
            /* Tile-component Interleaving */
            avpriv_request_sample(fc, "uncC: Tile-component Interleaving");
            return AVERROR_PATCHWELCOME;
        case 5:
            /* Multi-Y pixel Interleaving */
            avpriv_request_sample(fc, "uncC: Multi-Y pixel Interleaving");
            return AVERROR_PATCHWELCOME;
        default:
            av_log(fc, AV_LOG_ERROR, "uncC: Unknown interleave type %u\n",
                uncc->interleave_type);
            return AVERROR_INVALIDDATA;
        }

        if (uncc->block_size) {
            /* If block_size is 0, then blocking is not used */
            avpriv_request_sample(fc, "uncC: Block size handling");
            return AVERROR_PATCHWELCOME;
        }

        if (uncc->block_flags) {
            avpriv_request_sample(fc, "uncC: block flags");
            return AVERROR_PATCHWELCOME;
        }

        if (uncc->pixel_size) {
            /* If 0, then no additional padding is present after each pixel */
            avpriv_request_sample(fc, "uncC: Pixel size handling");
            return AVERROR_PATCHWELCOME;
        }
        if (uncc->row_align_size) {
            /* Indicates the padding between rows */
            avpriv_request_sample(fc, "uncC: Row alignment handling");
            return AVERROR_PATCHWELCOME;
        }
        if (uncc->tile_align_size) {
            /* Indicates the padding between tiles */
            avpriv_request_sample(fc, "uncC: Tile alignment handling");
            return AVERROR_PATCHWELCOME;
        }
        if (uncc->num_tile_cols_minus_one || uncc->num_tile_rows_minus_one) {
            avpriv_request_sample(fc, "uncC: tiling");
            return AVERROR_PATCHWELCOME;
        }

        switch (uncc->component_count) {
        case 1:
            comp = &uncc->components[0];
            if (comp->component_bit_depth == 8) {
                st->codecpar->format = AV_PIX_FMT_GRAY8;
            } else {
                avpriv_request_sample(fc,
                    "uncC: Unsupported monochrome format");
                return AVERROR_PATCHWELCOME;
            }
            break;
        case 0:
            av_log(fc, AV_LOG_ERROR, "uncC: component count is 0\n");
            return AVERROR_INVALIDDATA;
        default:
            avpriv_request_sample(fc,
                "uncC: component count: %"PRIu32, uncc->component_count);
            return AVERROR_PATCHWELCOME;
        }
    } else {
        av_log(fc, AV_LOG_ERROR, "uncC version: %"PRIu8"\n", uncc->version);
        return AVERROR_INVALIDDATA;
    }

    return 0;
}

static void mov_finalize_stsd_alac(AVStream *st)
{
    AVCodecParameters *par = st->codecpar;

    if (par->extradata_size >= 36) {
        int channels = par->extradata[21];

        if (channels && par->ch_layout.nb_channels != channels) {
            av_channel_layout_uninit(&par->ch_layout);
            par->ch_layout.nb_channels = channels;
        }
        par->sample_rate = ff_mov_audio_sample_rate(par);
    }
}

/* The sample rate of a description, which some codecs do not store. */
static int mov_stsd_sample_rate(const AVStream *st, const MOVStreamContext *sc)
{
    const AVCodecParameters *par = st->codecpar;
    int rate = ff_mov_audio_sample_rate(par);

    switch (par->codec_id) {
    case AV_CODEC_ID_QCELP:
        if (par->codec_tag != MKTAG('Q','c','l','p'))
            return 8000;
        break;
    case AV_CODEC_ID_AMR_NB:
        return 8000;
    case AV_CODEC_ID_AMR_WB:
        return 16000;
    }
    if (par->codec_type == AVMEDIA_TYPE_AUDIO && !rate && sc->time_scale > 1)
        return sc->time_scale;
    return rate;
}

static int mov_finalize_stsd_codec(MOVContext *c, AVIOContext *pb,
                                   AVStream *st, MOVStreamContext *sc)
{
    FFStream *const sti = ffstream(st);

    st->codecpar->sample_rate = mov_stsd_sample_rate(st, sc);

    /* special codec parameters handling */
    switch (st->codecpar->codec_id) {
#if CONFIG_DV_DEMUXER
    case AV_CODEC_ID_DVAUDIO:
        if (c->dv_fctx) {
            avpriv_request_sample(c->fc, "multiple DV audio streams");
            return AVERROR(ENOSYS);
        }

        c->dv_fctx = avformat_alloc_context();
        if (!c->dv_fctx) {
            av_log(c->fc, AV_LOG_ERROR, "dv demux context alloc error\n");
            return AVERROR(ENOMEM);
        }
        c->dv_demux = avpriv_dv_init_demux(c->dv_fctx);
        if (!c->dv_demux) {
            av_log(c->fc, AV_LOG_ERROR, "dv demux context init error\n");
            return AVERROR(ENOMEM);
        }
        sc->dv_audio_container = 1;
        st->codecpar->codec_id    = AV_CODEC_ID_PCM_S16LE;
        break;
#endif
    /* no ifdef since parameters are always those */
    case AV_CODEC_ID_QCELP:
        av_channel_layout_uninit(&st->codecpar->ch_layout);
        st->codecpar->ch_layout = (AVChannelLayout)AV_CHANNEL_LAYOUT_MONO;
        // Each QCELP frame decodes to 160 samples at every coding rate.
        sc->samples_per_frame = 160;
        // Assume a full-rate frame when the byte count is unset, as in version 0.
        if (!sc->bytes_per_frame)
            sc->bytes_per_frame = 35;
        break;
    case AV_CODEC_ID_AMR_NB:
    case AV_CODEC_ID_AMR_WB:
        av_channel_layout_uninit(&st->codecpar->ch_layout);
        st->codecpar->ch_layout = (AVChannelLayout)AV_CHANNEL_LAYOUT_MONO;
        /* A 3GPP sample can hold several frames. */
        sti->need_parsing = AVSTREAM_PARSE_FULL;
        break;
    case AV_CODEC_ID_MP2:
    case AV_CODEC_ID_MP3:
        /* force type after stsd for m1a hdlr */
        st->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
        break;
    case AV_CODEC_ID_ILBC:
    case AV_CODEC_ID_QDM2:
    case AV_CODEC_ID_QDMC:
        st->codecpar->frame_size = sc->samples_per_frame;
        av_fallthrough;
    case AV_CODEC_ID_GSM:
    case AV_CODEC_ID_ADPCM_G726:
    case AV_CODEC_ID_ADPCM_MS:
    case AV_CODEC_ID_ADPCM_IMA_QT:
    case AV_CODEC_ID_ADPCM_IMA_WAV:
    case AV_CODEC_ID_MACE3:
    case AV_CODEC_ID_MACE6:
        st->codecpar->block_align = sc->bytes_per_frame;
        break;
    case AV_CODEC_ID_ALAC:
        mov_finalize_stsd_alac(st);
        break;
    case AV_CODEC_ID_AC3:
    case AV_CODEC_ID_EAC3:
    case AV_CODEC_ID_MPEG1VIDEO:
    case AV_CODEC_ID_VC1:
    case AV_CODEC_ID_VP8:
    case AV_CODEC_ID_VP9:
        sti->need_parsing = AVSTREAM_PARSE_FULL;
        break;
    case AV_CODEC_ID_PRORES_RAW:
    case AV_CODEC_ID_PRORES:
    case AV_CODEC_ID_APV:
    case AV_CODEC_ID_EVC:
    case AV_CODEC_ID_LCEVC:
    case AV_CODEC_ID_AV1:
        /* field_order detection of H264 requires parsing */
    case AV_CODEC_ID_H264:
        sti->need_parsing = AVSTREAM_PARSE_HEADERS;
        break;
    case AV_CODEC_ID_RAWVIDEO:
        if (st->codecpar->codec_tag == MKTAG('u','n','c','v')) {
            return mov_uncv_set_pix_fmt(c->fc, st, sc);
        }
        break;
    default:
        break;
    }
    return 0;
}

static int mov_skip_multiple_stsd(MOVContext *c, AVIOContext *pb,
                                  int codec_tag, int format,
                                  int64_t size)
{
    if (codec_tag &&
         (codec_tag != format &&
          // AVID 1:1 samples with differing data format and codec tag exist
          (codec_tag != AV_RL32("AV1x") || format != AV_RL32("AVup")) &&
          // prores is allowed to have differing data format and codec tag
          codec_tag != AV_RL32("apcn") && codec_tag != AV_RL32("apch") &&
          // so is dv (sigh)
          codec_tag != AV_RL32("dvpp") && codec_tag != AV_RL32("dvcp") &&
          (c->fc->video_codec_id ? ff_codec_get_id(ff_codec_movvideo_tags, format) != c->fc->video_codec_id
                                 : codec_tag != MKTAG('j','p','e','g')))) {
        /* Multiple fourcc, we skip JPEG. This is not correct, we should
         * export it as a separate AVStream but this needs a few changes
         * in the MOV demuxer, patch welcome. */

        av_log(c->fc, AV_LOG_WARNING, "multiple fourcc not supported\n");
        avio_skip(pb, size);
        return 1;
    }

    return 0;
}

static int mov_finalize_stsd_entry(MOVContext *c, AVStream *st)
{
    int ret;

    /* special codec parameters handling */
    switch (st->codecpar->codec_id) {
    case AV_CODEC_ID_H264:
        // done for ai5q, ai52, ai55, ai1q, ai12 and ai15.
        if (!st->codecpar->extradata_size && TAG_IS_AVCI(st->codecpar->codec_tag)) {
            ret = ff_generate_avci_extradata(st);
            if (ret < 0)
               return ret;
        }
        break;
    case AV_CODEC_ID_DVVIDEO:
        /* The 1080p DVCPRO HD tags signal progressive scan without a fiel atom. */
        if (st->codecpar->field_order == AV_FIELD_UNKNOWN &&
            (st->codecpar->codec_tag == MKTAG('d', 'v', 'h', '2') ||
             st->codecpar->codec_tag == MKTAG('d', 'v', 'h', '3')))
            st->codecpar->field_order = AV_FIELD_PROGRESSIVE;
        break;
    case AV_CODEC_ID_ALAC:
        /* RTP also calls the shared entry parser without the track finalizer. */
        mov_finalize_stsd_alac(st);
        break;
    default:
        break;
    }

    return 0;
}

int ff_mov_read_stsd_entries(MOVContext *c, AVIOContext *pb, int entries)
{
    AVStream *st;
    MOVStreamContext *sc;
    int pseudo_stream_id;
    int gama_trc = -1;
    uint64_t alac_mask = 0;
    int alac_layout_mismatch = 0;

    st = get_curr_st(c);
    if (!st)
        return AVERROR_INVALIDDATA;
    sc = st->priv_data;

    for (pseudo_stream_id = 0;
         pseudo_stream_id < entries && !pb->eof_reached;
         pseudo_stream_id++) {
        //Parsing Sample description table
        enum AVCodecID id;
        int ret, dref_id = 1;
        MOVAtom a = { AV_RL32("stsd") };
        int64_t start_pos = avio_tell(pb);
        int64_t size    = avio_rb32(pb); /* size */
        uint32_t format = avio_rl32(pb); /* data format */

        if (size >= 16) {
            avio_rb32(pb); /* reserved */
            avio_rb16(pb); /* reserved */
            dref_id = avio_rb16(pb);
        } else if (size <= 7) {
            av_log(c->fc, AV_LOG_ERROR,
                   "invalid size %"PRId64" in stsd\n", size);
            return AVERROR_INVALIDDATA;
        }

        if (mov_skip_multiple_stsd(c, pb, st->codecpar->codec_tag, format,
                                   size - (avio_tell(pb) - start_pos))) {
            sc->stsd_count++;
            continue;
        }

        sc->pseudo_stream_id = st->codecpar->codec_tag ? -1 : pseudo_stream_id;
        sc->dref_id= dref_id;
        sc->format = format;
        sc->stsd_gama_trc = AVCOL_TRC_UNSPECIFIED;
        sc->stsd_colr_trc = 0;

        id = mov_codec_id(st, format);

        av_log(c->fc, AV_LOG_TRACE,
               "size=%"PRId64" 4CC=%s codec_type=%d\n", size,
               av_fourcc2str(format), st->codecpar->codec_type);

        st->codecpar->codec_id = id;
        if (st->codecpar->codec_type==AVMEDIA_TYPE_VIDEO) {
            ret = mov_parse_stsd_video(c, pb, st, sc, pseudo_stream_id);
            if (ret < 0)
                return ret;
        } else if (st->codecpar->codec_type==AVMEDIA_TYPE_AUDIO) {
            ret = mov_parse_stsd_audio(c, pb, st, sc);
            if (ret < 0)
                return ret;
            if (st->codecpar->sample_rate < 0) {
                av_log(c->fc, AV_LOG_ERROR, "Invalid sample rate %d\n", st->codecpar->sample_rate);
                return AVERROR_INVALIDDATA;
            }
            if (st->codecpar->ch_layout.nb_channels < 0) {
                av_log(c->fc, AV_LOG_ERROR, "Invalid channels %d\n", st->codecpar->ch_layout.nb_channels);
                return AVERROR_INVALIDDATA;
            }
        } else if (st->codecpar->codec_type==AVMEDIA_TYPE_SUBTITLE){
            mov_parse_stsd_subtitle(c, pb, st, sc,
                                    size - (avio_tell(pb) - start_pos));
        } else {
            ret = mov_parse_stsd_data(c, pb, st, sc,
                                      size - (avio_tell(pb) - start_pos));
            if (ret < 0)
                return ret;
        }
        /* this will read extra atoms at the end (wave, alac, damr, avcC, hvcC, SMI ...) */
        a.size = size - (avio_tell(pb) - start_pos);
        if (a.size > 8) {
            if ((ret = mov_read_default(c, pb, a)) < 0)
                return ret;
        } else if (a.size > 0)
            avio_skip(pb, a.size);

        // Use gama only when colr does not specify the transfer, like QuickTime does
        if (sc->stsd_colr_trc)
            sc->stsd_gama_trc = AVCOL_TRC_UNSPECIFIED;
        if (gama_trc < 0)
            gama_trc = sc->stsd_gama_trc;
        else if (gama_trc != sc->stsd_gama_trc)
            gama_trc = AVCOL_TRC_UNSPECIFIED;

        ret = mov_finalize_stsd_entry(c, st);
        if (ret < 0)
            return ret;

        /* Retain speakers only when the ALAC descriptions agree. */
        if (entries > 1 && st->codecpar->codec_id == AV_CODEC_ID_ALAC) {
            uint64_t mask = av_channel_layout_subset(&st->codecpar->ch_layout, UINT64_MAX);

            if (!pseudo_stream_id)
                alac_mask = mask;
            else if (mask != alac_mask)
                alac_layout_mismatch = 1;
        }

        if (sc->stsd_data) {
            MOVSampleDescription *desc = &sc->stsd_data[pseudo_stream_id];

            desc->sample_rate = mov_stsd_sample_rate(st, sc);
            desc->frame_size  = st->codecpar->frame_size;
            desc->extradata_size = st->codecpar->extradata_size;
            desc->extradata = st->codecpar->extradata;
            if (st->codecpar->codec_id == AV_CODEC_ID_VORBIS)
                desc->vorbis_parse = av_vorbis_parse_init(desc->extradata, desc->extradata_size);
            st->codecpar->extradata      = NULL;
            st->codecpar->extradata_size = 0;
        }
        sc->stsd_count++;
    }

    if (st->codecpar->codec_id == AV_CODEC_ID_ALAC && alac_layout_mismatch) {
        int channels = st->codecpar->ch_layout.nb_channels;

        av_channel_layout_uninit(&st->codecpar->ch_layout);
        st->codecpar->ch_layout.nb_channels = channels;
    }

    // Only when every sample description has the same gamma,
    // and nothing else (e.g. vpcC) set the transfer
    if ((gama_trc == AVCOL_TRC_GAMMA22 || gama_trc == AVCOL_TRC_GAMMA28) &&
        st->codecpar->color_trc == AVCOL_TRC_UNSPECIFIED)
        st->codecpar->color_trc = gama_trc;

    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_WARNING, "reached eof, corrupted STSD atom\n");
        return AVERROR_EOF;
    }

    return 0;
}

static void mov_free_stsd(MOVStreamContext *sc, int count)
{
    if (!sc->stsd_data)
        return;
    for (int i = 0; i < count; i++) {
        av_vorbis_parse_free(&sc->stsd_data[i].vorbis_parse);
        av_free(sc->stsd_data[i].palette);
        av_free(sc->stsd_data[i].extradata);
    }
    av_freep(&sc->stsd_data);
}

static int mov_copy_stsd_extradata(AVCodecParameters *par, const MOVSampleDescription *desc)
{
    if (desc->extradata_size) {
        int ret = ff_alloc_extradata(par, desc->extradata_size);
        if (ret < 0)
            return ret;
        memcpy(par->extradata, desc->extradata, desc->extradata_size);
    } else {
        av_freep(&par->extradata);
        par->extradata_size = 0;
    }
    return 0;
}

static int mov_read_stsd(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    int ret, entries;

    st = get_curr_st(c);
    if (!st)
        return 0;
    sc = st->priv_data;

    if (sc->stsd_data) {
        av_log(c->fc, AV_LOG_ERROR,
               "Duplicate stsd found in this track.\n");
        return AVERROR_INVALIDDATA;
    }

    sc->stsd_version = avio_r8(pb);
    avio_rb24(pb); /* flags */
    entries = avio_rb32(pb);

    /* Each entry contains a size (4 bytes) and format (4 bytes). */
    if (entries <= 0 || entries > atom.size / 8 || entries > 1024) {
        av_log(c->fc, AV_LOG_ERROR, "invalid STSD entries %d\n", entries);
        return AVERROR_INVALIDDATA;
    }

    sc->stsd_data = av_calloc(entries, sizeof(*sc->stsd_data));
    if (!sc->stsd_data)
        return AVERROR(ENOMEM);

    ret = ff_mov_read_stsd_entries(c, pb, entries);
    if (ret < 0) {
        mov_free_stsd(sc, entries);
        sc->stsd_count = 0;
        return ret;
    }

    /* Use the first description as the stream's initial extradata. */
    ret = mov_copy_stsd_extradata(st->codecpar, sc->stsd_data);
    if (ret < 0)
        return ret;

    return mov_finalize_stsd_codec(c, pb, st, sc);
}

static int mov_read_stsc(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    unsigned int i, entries;

    if (c->trak_index < 0) {
        av_log(c->fc, AV_LOG_WARNING, "STSC outside TRAK\n");
        return 0;
    }

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */

    entries = avio_rb32(pb);
    if ((uint64_t)entries * 12 + 4 > atom.size)
        return AVERROR_INVALIDDATA;

    av_log(c->fc, AV_LOG_TRACE, "track[%u].stsc.entries = %u\n", c->fc->nb_streams - 1, entries);

    if (!entries)
        return 0;
    if (sc->stsc_data) {
        av_log(c->fc, AV_LOG_WARNING, "Ignoring duplicated STSC atom\n");
        return 0;
    }
    av_free(sc->stsc_data);
    sc->stsc_count = 0;
    sc->stsc_data = av_malloc_array(entries, sizeof(*sc->stsc_data));
    if (!sc->stsc_data)
        return AVERROR(ENOMEM);

    for (i = 0; i < entries && !pb->eof_reached; i++) {
        sc->stsc_data[i].first = avio_rb32(pb);
        sc->stsc_data[i].count = avio_rb32(pb);
        sc->stsc_data[i].id = avio_rb32(pb);
    }

    sc->stsc_count = i;
    for (i = sc->stsc_count - 1; i < UINT_MAX; i--) {
        int64_t first_min = i + 1;
        if ((i+1 < sc->stsc_count && sc->stsc_data[i].first >= sc->stsc_data[i+1].first) ||
            (i > 0 && sc->stsc_data[i].first <= sc->stsc_data[i-1].first) ||
            sc->stsc_data[i].first < first_min ||
            sc->stsc_data[i].count < 1 ||
            sc->stsc_data[i].id < 1) {
            av_log(c->fc, AV_LOG_WARNING, "STSC entry %d is invalid (first=%d count=%d id=%d)\n", i, sc->stsc_data[i].first, sc->stsc_data[i].count, sc->stsc_data[i].id);
            if (i+1 >= sc->stsc_count) {
                if (sc->stsc_data[i].count == 0 && i > 0) {
                    sc->stsc_count --;
                    continue;
                }
                sc->stsc_data[i].first = FFMAX(sc->stsc_data[i].first, first_min);
                if (i > 0 && sc->stsc_data[i].first <= sc->stsc_data[i-1].first)
                    sc->stsc_data[i].first = FFMIN(sc->stsc_data[i-1].first + 1LL, INT_MAX);
                sc->stsc_data[i].count = FFMAX(sc->stsc_data[i].count, 1);
                sc->stsc_data[i].id    = FFMAX(sc->stsc_data[i].id, 1);
                continue;
            }
            av_assert0(sc->stsc_data[i+1].first >= 2);
            // We replace this entry by the next valid
            sc->stsc_data[i].first = sc->stsc_data[i+1].first - 1;
            sc->stsc_data[i].count = sc->stsc_data[i+1].count;
            sc->stsc_data[i].id    = sc->stsc_data[i+1].id;
        }
    }

    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_WARNING, "reached eof, corrupted STSC atom\n");
        return AVERROR_EOF;
    }

    return 0;
}

static inline int mov_stsc_index_valid(unsigned int index, unsigned int count)
{
    return index < count - 1;
}

static int mov_read_stps(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    unsigned i, entries;

    if (c->trak_index < 0) {
        av_log(c->fc, AV_LOG_WARNING, "STPS outside TRAK\n");
        return 0;
    }

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    avio_rb32(pb); // version + flags

    entries = avio_rb32(pb);
    if (sc->stps_data)
        av_log(c->fc, AV_LOG_WARNING, "Duplicated STPS atom\n");
    av_free(sc->stps_data);
    sc->stps_count = 0;
    sc->stps_data = av_malloc_array(entries, sizeof(*sc->stps_data));
    if (!sc->stps_data)
        return AVERROR(ENOMEM);

    for (i = 0; i < entries && !pb->eof_reached; i++) {
        sc->stps_data[i] = avio_rb32(pb);
    }

    sc->stps_count = i;

    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_WARNING, "reached eof, corrupted STPS atom\n");
        return AVERROR_EOF;
    }

    return 0;
}

static int mov_read_stss(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    FFStream *sti;
    MOVStreamContext *sc;
    unsigned int i, entries;

    if (c->trak_index < 0) {
        av_log(c->fc, AV_LOG_WARNING, "STSS outside TRAK\n");
        return 0;
    }

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sti = ffstream(st);
    sc = st->priv_data;

    avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */

    entries = avio_rb32(pb);

    av_log(c->fc, AV_LOG_TRACE, "keyframe_count = %u\n", entries);

    if (!entries) {
        sc->keyframe_absent = 1;
        if (!sti->need_parsing && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
            sti->need_parsing = AVSTREAM_PARSE_HEADERS;
        return 0;
    }
    if (sc->keyframes)
        av_log(c->fc, AV_LOG_WARNING, "Duplicated STSS atom\n");
    if (entries >= UINT_MAX / sizeof(int))
        return AVERROR_INVALIDDATA;
    av_freep(&sc->keyframes);
    sc->keyframe_count = 0;
    sc->keyframes = av_malloc_array(entries, sizeof(*sc->keyframes));
    if (!sc->keyframes)
        return AVERROR(ENOMEM);

    for (i = 0; i < entries && !pb->eof_reached; i++) {
        sc->keyframes[i] = avio_rb32(pb);
    }

    sc->keyframe_count = i;

    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_WARNING, "reached eof, corrupted STSS atom\n");
        return AVERROR_EOF;
    }

    return 0;
}

static int mov_read_stsz(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    unsigned int i, entries, sample_size, field_size, num_bytes;
    GetBitContext gb;
    unsigned char* buf;
    int ret;

    if (c->trak_index < 0) {
        av_log(c->fc, AV_LOG_WARNING, "STSZ outside TRAK\n");
        return 0;
    }

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */

    if (atom.type == MKTAG('s','t','s','z')) {
        sample_size = avio_rb32(pb);
        if (!sc->sample_size) /* do not overwrite value computed in stsd */
            sc->sample_size = sample_size;
        sc->stsz_sample_size = sample_size;
        field_size = 32;
    } else {
        sample_size = 0;
        avio_rb24(pb); /* reserved */
        field_size = avio_r8(pb);
    }
    entries = avio_rb32(pb);

    av_log(c->fc, AV_LOG_TRACE, "sample_size = %u sample_count = %u\n", sc->sample_size, entries);

    sc->sample_count = entries;
    if (sample_size)
        return 0;

    if (field_size != 4 && field_size != 8 && field_size != 16 && field_size != 32) {
        av_log(c->fc, AV_LOG_ERROR, "Invalid sample field size %u\n", field_size);
        return AVERROR_INVALIDDATA;
    }

    if (!entries)
        return 0;
    if (entries >= (INT_MAX - 4 - 8 * AV_INPUT_BUFFER_PADDING_SIZE) / field_size)
        return AVERROR_INVALIDDATA;
    if (sc->sample_sizes)
        av_log(c->fc, AV_LOG_WARNING, "Duplicated STSZ atom\n");
    av_free(sc->sample_sizes);
    sc->sample_count = 0;
    sc->sample_sizes = av_malloc_array(entries, sizeof(*sc->sample_sizes));
    if (!sc->sample_sizes)
        return AVERROR(ENOMEM);

    num_bytes = (entries*field_size+4)>>3;

    buf = av_malloc(num_bytes+AV_INPUT_BUFFER_PADDING_SIZE);
    if (!buf) {
        av_freep(&sc->sample_sizes);
        return AVERROR(ENOMEM);
    }

    ret = ffio_read_size(pb, buf, num_bytes);
    if (ret < 0) {
        av_freep(&sc->sample_sizes);
        av_free(buf);
        av_log(c->fc, AV_LOG_WARNING, "STSZ atom truncated\n");
        return 0;
    }

    init_get_bits(&gb, buf, 8*num_bytes);

    for (i = 0; i < entries; i++) {
        sc->sample_sizes[i] = get_bits_long(&gb, field_size);
        if (sc->sample_sizes[i] > INT64_MAX - sc->data_size) {
            av_free(buf);
            av_log(c->fc, AV_LOG_ERROR, "Sample size overflow in STSZ\n");
            return AVERROR_INVALIDDATA;
        }
        sc->data_size += sc->sample_sizes[i];
    }

    sc->sample_count = i;

    av_free(buf);

    return 0;
}

static int mov_read_stts(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    unsigned int i, entries;
    int64_t duration = 0;
    int64_t total_sample_count = 0;
    int64_t current_dts = 0;
    int64_t corrected_dts = 0;

    if (c->trak_index < 0) {
        av_log(c->fc, AV_LOG_WARNING, "STTS outside TRAK\n");
        return 0;
    }

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */
    entries = avio_rb32(pb);

    av_log(c->fc, AV_LOG_TRACE, "track[%u].stts.entries = %u\n",
            c->fc->nb_streams-1, entries);

    if (sc->stts_data)
        av_log(c->fc, AV_LOG_WARNING, "Duplicated STTS atom\n");
    av_freep(&sc->stts_data);
    sc->stts_count = 0;
    if (entries >= INT_MAX / sizeof(*sc->stts_data))
        return AVERROR(ENOMEM);

    for (i = 0; i < entries && !pb->eof_reached; i++) {
        unsigned int sample_duration;
        unsigned int sample_count;
        unsigned int min_entries = FFMIN(FFMAX(i + 1, 1024 * 1024), entries);
        MOVStts *stts_data = av_fast_realloc(sc->stts_data, &sc->stts_allocated_size,
                                             min_entries * sizeof(*sc->stts_data));
        if (!stts_data) {
            av_freep(&sc->stts_data);
            sc->stts_count = 0;
            return AVERROR(ENOMEM);
        }
        sc->stts_count = min_entries;
        sc->stts_data = stts_data;

        sample_count    = avio_rb32(pb);
        sample_duration = avio_rb32(pb);

        sc->stts_data[i].count= sample_count;
        sc->stts_data[i].duration= sample_duration;

        av_log(c->fc, AV_LOG_TRACE, "sample_count=%u, sample_duration=%u\n",
                sample_count, sample_duration);

        /* STTS sample offsets are uint32 but some files store it as int32
         * with negative values used to correct DTS delays.
           There may be abnormally large values as well. */
        if (sample_duration > c->max_stts_delta) {
            // assume high delta is a correction if negative when cast as int32
            int32_t delta_magnitude = (int32_t)sample_duration;
            av_log(c->fc, AV_LOG_WARNING, "Too large sample offset %u in stts entry %u with count %u in st:%d. Clipping to 1.\n",
                   sample_duration, i, sample_count, st->index);
            sc->stts_data[i].duration = 1;
            corrected_dts = av_sat_add64(corrected_dts, (delta_magnitude < 0 ? (int64_t)delta_magnitude : 1) * sample_count);
        } else {
            corrected_dts += sample_duration * (uint64_t)sample_count;
        }

        current_dts += sc->stts_data[i].duration * (uint64_t)sample_count;

        if (current_dts > corrected_dts) {
            int64_t drift = av_sat_sub64(current_dts, corrected_dts) / FFMAX(sample_count, 1);
            uint32_t correction = (sc->stts_data[i].duration > drift) ? drift : sc->stts_data[i].duration - 1;
            current_dts -= correction * (uint64_t)sample_count;
            sc->stts_data[i].duration -= correction;
        }

        duration+=(int64_t)sc->stts_data[i].duration*(uint64_t)sc->stts_data[i].count;
        total_sample_count+=sc->stts_data[i].count;
    }

    sc->stts_count = i;

    if (duration > 0 &&
        duration <= INT64_MAX - sc->duration_for_fps &&
        total_sample_count <= INT_MAX - sc->nb_frames_for_fps) {
        sc->duration_for_fps  += duration;
        sc->nb_frames_for_fps += total_sample_count;
    }

    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_WARNING, "reached eof, corrupted STTS atom\n");
        return AVERROR_EOF;
    }

    st->nb_frames= total_sample_count;
    // The media duration can't be shorter than the sample table, so prefer
    // the latter when they differ.
    if (duration)
        st->duration = duration;

    // All samples have zero duration. They have higher chance be chose by
    // mov_find_next_sample, which leads to seek again and again.
    //
    // It's AVERROR_INVALIDDATA actually, but such files exist in the wild.
    // So only mark data stream as discarded for safety.
    if (!duration && sc->stts_count &&
            st->codecpar->codec_type == AVMEDIA_TYPE_DATA) {
        av_log(c->fc, AV_LOG_WARNING,
               "All samples in data stream index:id [%d:%d] have zero "
               "duration, stream set to be discarded by default. Override "
               "using AVStream->discard or -discard for ffmpeg command.\n",
               st->index, sc->id);
        st->discard = AVDISCARD_ALL;
    }
    sc->track_end = duration;
    return 0;
}

static int mov_read_sdtp(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    unsigned int i;
    int64_t entries;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */
    entries = atom.size - 4;

    av_log(c->fc, AV_LOG_TRACE, "track[%u].sdtp.entries = %" PRId64 "\n",
           c->fc->nb_streams - 1, entries);

    if (sc->sdtp_data)
        av_log(c->fc, AV_LOG_WARNING, "Duplicated SDTP atom\n");
    av_freep(&sc->sdtp_data);
    sc->sdtp_count = 0;

    if (entries < 0 || entries > UINT_MAX)
        return AVERROR(ERANGE);

    sc->sdtp_data = av_malloc(entries);
    if (!sc->sdtp_data)
        return AVERROR(ENOMEM);

    for (i = 0; i < entries && !pb->eof_reached; i++)
        sc->sdtp_data[i] = avio_r8(pb);
    sc->sdtp_count = i;

    return 0;
}

static void mov_update_dts_shift(MOVStreamContext *sc, int duration, void *logctx)
{
    if (duration < 0) {
        if (duration == INT_MIN) {
            av_log(logctx, AV_LOG_WARNING, "mov_update_dts_shift(): dts_shift set to %d\n", INT_MAX);
            duration++;
        }
        sc->dts_shift = FFMAX(sc->dts_shift, -duration);
    }
}

static int mov_read_ctts(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    unsigned int i, entries, ctts_count = 0;

    if (c->trak_index < 0) {
        av_log(c->fc, AV_LOG_WARNING, "CTTS outside TRAK\n");
        return 0;
    }

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */
    entries = avio_rb32(pb);

    av_log(c->fc, AV_LOG_TRACE, "track[%u].ctts.entries = %u\n", c->fc->nb_streams - 1, entries);

    if (!entries)
        return 0;
    if (entries >= UINT_MAX / sizeof(*sc->ctts_data))
        return AVERROR_INVALIDDATA;
    av_freep(&sc->ctts_data);
    sc->ctts_allocated_size = 0;
    sc->ctts_data = av_fast_realloc(NULL, &sc->ctts_allocated_size, entries * sizeof(*sc->ctts_data));
    if (!sc->ctts_data)
        return AVERROR(ENOMEM);

    for (i = 0; i < entries && !pb->eof_reached; i++) {
        MOVCtts *ctts_data;
        const size_t min_size_needed = (ctts_count + 1) * sizeof(MOVCtts);
        const size_t requested_size =
            min_size_needed > sc->ctts_allocated_size ?
            FFMAX(min_size_needed, 2 * sc->ctts_allocated_size) :
            min_size_needed;
        int count    = avio_rb32(pb);
        int duration = avio_rb32(pb);

        if (count <= 0) {
            av_log(c->fc, AV_LOG_TRACE,
                   "ignoring CTTS entry with count=%d duration=%d\n",
                   count, duration);
            continue;
        }

        if (ctts_count >= UINT_MAX / sizeof(MOVCtts) - 1)
            return AVERROR(ENOMEM);

        ctts_data = av_fast_realloc(sc->ctts_data, &sc->ctts_allocated_size, requested_size);

        if (!ctts_data)
            return AVERROR(ENOMEM);

        sc->ctts_data = ctts_data;

        ctts_data[ctts_count].count = count;
        ctts_data[ctts_count].offset = duration;
        ctts_count++;

        av_log(c->fc, AV_LOG_TRACE, "count=%d, duration=%d\n",
                count, duration);

        if (i+2<entries)
            mov_update_dts_shift(sc, duration, c->fc);
    }

    sc->ctts_count = ctts_count;

    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_WARNING, "reached eof, corrupted CTTS atom\n");
        return AVERROR_EOF;
    }

    av_log(c->fc, AV_LOG_TRACE, "dts shift %d\n", sc->dts_shift);

    return 0;
}

static int mov_read_sgpd(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    uint8_t version;
    uint32_t grouping_type;
    uint32_t default_length;
    av_unused uint32_t default_group_description_index;
    uint32_t entry_count;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    version = avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */
    grouping_type = avio_rl32(pb);

    /*
     * This function only supports "sync" boxes, but the code is able to parse
     * other boxes (such as "tscl", "tsas" and "stsa")
     */
    if (grouping_type != MKTAG('s','y','n','c'))
        return 0;

    default_length = version >= 1 ? avio_rb32(pb) : 0;
    default_group_description_index = version >= 2 ? avio_rb32(pb) : 0;
    entry_count = avio_rb32(pb);

    if (entry_count > atom.size)
        return AVERROR_INVALIDDATA;

    av_freep(&sc->sgpd_sync);
    sc->sgpd_sync_count = entry_count;
    sc->sgpd_sync = av_calloc(entry_count, sizeof(*sc->sgpd_sync));
    if (!sc->sgpd_sync)
        return AVERROR(ENOMEM);

    for (uint32_t i = 0; i < entry_count && !pb->eof_reached; i++) {
        uint32_t description_length = default_length;
        if (version >= 1 && default_length == 0)
            description_length = avio_rb32(pb);
        if (grouping_type == MKTAG('s','y','n','c')) {
            const uint8_t nal_unit_type = avio_r8(pb) & 0x3f;
            sc->sgpd_sync[i] = nal_unit_type;
            description_length -= 1;
        }
        avio_skip(pb, description_length);
    }

    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_WARNING, "reached eof, corrupted SGPD atom\n");
        return AVERROR_EOF;
    }

    return 0;
}

static int mov_read_sbgp(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    unsigned int i, entries;
    uint8_t version;
    uint32_t grouping_type;
    MOVSbgp *table, **tablep;
    int *table_count;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    version = avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */
    grouping_type = avio_rl32(pb);

    if (grouping_type == MKTAG('r','a','p',' ')) {
        tablep = &sc->rap_group;
        table_count = &sc->rap_group_count;
    } else if (grouping_type == MKTAG('s','y','n','c')) {
        tablep = &sc->sync_group;
        table_count = &sc->sync_group_count;
    } else {
        return 0;
    }

    if (version == 1)
        avio_rb32(pb); /* grouping_type_parameter */

    entries = avio_rb32(pb);
    if (!entries)
        return 0;
    if (*tablep)
        av_log(c->fc, AV_LOG_WARNING, "Duplicated SBGP %s atom\n", av_fourcc2str(grouping_type));
    av_freep(tablep);
    table = av_malloc_array(entries, sizeof(*table));
    if (!table)
        return AVERROR(ENOMEM);
    *tablep = table;

    for (i = 0; i < entries && !pb->eof_reached; i++) {
        table[i].count = avio_rb32(pb); /* sample_count */
        table[i].index = avio_rb32(pb); /* group_description_index */
    }

    *table_count = i;

    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_WARNING, "reached eof, corrupted SBGP atom\n");
        return AVERROR_EOF;
    }

    return 0;
}

static MOVSampleDescription *mov_sample_desc(MOVStreamContext *sc, int64_t index);

/* Fitted media edits use the track clock. Empty edits use the movie clock. */
static int mov_edit_scale(const MOVContext *mov, const MOVStreamContext *sc, int64_t time)
{
    return sc->stored_time_scale && time >= 0 ? sc->time_scale : mov->time_scale;
}

/* Adjacent unit-rate edits with the same mapping are one continuous interval. */
static void mov_join_edits(const MOVContext *mov, MOVStreamContext *sc)
{
    unsigned count = 1;

    if (!sc->elst_count)
        return;
    for (unsigned i = 1; i < sc->elst_count; i++) {
        MOVElst edit = sc->elst_data[i], *prev = &sc->elst_data[count - 1];
        int scale = mov_edit_scale(mov, sc, edit.time);
        int open = !edit.duration && i + 1 == sc->elst_count && !sc->elst_updated &&
                   !sc->stbl_index_entries && mov->trex_count;

        if (prev->time >= 0 && edit.time >= 0 &&
            prev->rate == 1.0 && edit.rate == 1.0 &&
            prev->duration > 0 && (edit.duration > 0 || open) && scale > 0 &&
            prev->duration <= INT64_MAX - edit.duration &&
            !av_compare_ts(edit.time - prev->time, (AVRational){ 1, sc->time_scale },
                           prev->duration, (AVRational){ 1, scale }))
            prev->duration = open ? 0 : prev->duration + edit.duration;
        else
            sc->elst_data[count++] = edit;
    }
    sc->elst_count = count;
}

/* Samples at the stream rate for a skip in track ticks. */
static int mov_skip_samples(const AVStream *st, int rate, int64_t ticks)
{
    const MOVStreamContext *sc = st->priv_data;

    if (rate > 0)
        ticks = av_rescale(ticks, rate, sc->time_scale);
    return av_clip64(ticks, 0, INT_MAX);
}

/* Keep partially covered samples when the edit ends between samples. */
static int64_t mov_edit_samples_to_keep(int64_t start, int64_t duration, int track_scale,
                                        int movie_scale, int64_t rate)
{
    const int64_t whole = av_rescale_rnd(duration, track_scale, movie_scale, AV_ROUND_DOWN);
    const int64_t frac  = duration % movie_scale * track_scale % movie_scale;
    const int64_t diff  = av_sat_sub64(whole, start);
    const int64_t max   = INT64_MAX / movie_scale - 1;

    /* Use the smaller denominator when the end lands on a track tick.
     * Far from the edit end, the fraction does not matter. */
    if (!frac || diff > max || diff < -max)
        return av_rescale_rnd(diff, rate, track_scale, AV_ROUND_UP);
    return av_rescale_rnd(diff * movie_scale + frac, rate,
                          (int64_t)track_scale * movie_scale, AV_ROUND_UP);
}

static const MOVTimeToSample *mov_sample_timing(const MOVStreamContext *sc, int sample)
{
    return sample >= 0 && sample < sc->tts_count ? &sc->tts_data[sample] : NULL;
}

/** The pts of a sample, as mov_finalize_packet() sets it. */
static int64_t mov_sample_pts(const MOVStreamContext *sc, const FFStream *sti,
                              int sample)
{
    const MOVTimeToSample *tts = mov_sample_timing(sc, sample);
    return av_sat_add64(sti->index_entries[sample].timestamp, av_sat_add64(sc->dts_shift, tts ? tts->offset : 0));
}

static int64_t mov_media_end(const MOVStreamContext *sc)
{
    return av_sat_sub64(sc->track_end, sc->dts_shift);
}

/* A sample starting before the edit is visible only if it survives the leading skip. */
static int mov_edit_shows(int64_t pts, int64_t end, int64_t span, int64_t skip, int partial)
{
    return pts < end && (skip <= 0 || (partial && skip < span));
}

static int64_t mov_media_sample_duration(const AVStream *st, int sample, int64_t media_end)
{
    const MOVStreamContext *sc = st->priv_data;
    const FFStream *sti = cffstream(st);
    const MOVTimeToSample *tts = mov_sample_timing(sc, sample);
    int64_t end;

    if (tts && tts->present)
        return tts->duration;
    end = sample + 1 < sti->nb_index_entries ?
          sti->index_entries[sample + 1].timestamp : media_end;
    /* The first fragment can start after a gap. */
    if (sample + 1 == sc->stbl_index_entries && sample + 1 < sti->nb_index_entries)
        end = FFMIN(end, sc->stbl_end);
    return FFMAX(0, av_sat_sub64(end, sti->index_entries[sample].timestamp));
}

#define MAX_REORDER_DELAY 16
static void mov_estimate_video_delay(MOVContext *c, AVStream* st)
{
    MOVStreamContext *msc = st->priv_data;
    FFStream *const sti = ffstream(st);
    int64_t pts_buf[MAX_REORDER_DELAY + 1]; // Circular buffer to sort pts.
    int buf_start = 0;
    int j, r, num_swaps;

    for (j = 0; j < MAX_REORDER_DELAY + 1; j++)
        pts_buf[j] = INT64_MIN;

    if (st->codecpar->video_delay <= 0 && msc->ctts_count &&
        st->codecpar->codec_id == AV_CODEC_ID_H264) {
        st->codecpar->video_delay = 0;
        for (int ind = 0; ind < sti->nb_index_entries && ind < msc->tts_count; ++ind) {
            // Point j to the last elem of the buffer and insert the current pts there.
            j = buf_start;
            buf_start = (buf_start + 1);
            if (buf_start == MAX_REORDER_DELAY + 1)
                buf_start = 0;

            pts_buf[j] = sti->index_entries[ind].timestamp + msc->tts_data[ind].offset;

            // The timestamps that are already in the sorted buffer, and are greater than the
            // current pts, are exactly the timestamps that need to be buffered to output PTS
            // in correct sorted order.
            // Hence the video delay (which is the buffer size used to sort DTS and output PTS),
            // can be computed as the maximum no. of swaps any particular timestamp needs to
            // go through, to keep this buffer in sorted order.
            num_swaps = 0;
            while (j != buf_start) {
                r = j - 1;
                if (r < 0) r = MAX_REORDER_DELAY;
                if (pts_buf[j] < pts_buf[r]) {
                    FFSWAP(int64_t, pts_buf[j], pts_buf[r]);
                    ++num_swaps;
                } else {
                    break;
                }
                j = r;
            }
            st->codecpar->video_delay = FFMAX(st->codecpar->video_delay, num_swaps);
        }
        av_log(c->fc, AV_LOG_DEBUG, "Setting codecpar->delay to %d for stream st: %d\n",
               st->codecpar->video_delay, st->index);
    }
}

static int mov_first_sample(const MOVStreamContext *sc)
{
    return sc->index_ranges ? sc->index_ranges->start : 0;
}

/* The preceding packet of a moved cursor is unknown. */
static void mov_set_current(MOVStreamContext *sc, MOVSampleCursor cursor)
{
    sc->current = cursor;
    sc->vorbis_next_index = -1;
}

static void mov_rewind_samples(MOVStreamContext *sc)
{
    mov_set_current(sc, (MOVSampleCursor){ sc->index_ranges, mov_first_sample(sc) });
}

/* The end of the samples an edit presents, unbounded for an open last edit. */
static int64_t mov_edit_end(const MOVStreamContext *sc, const MOVIndexRange *edit)
{
    return edit == sc->open_edit && !edit->duration && !sc->elst_updated ? INT64_MAX : edit->media_end;
}

static void mov_current_sample_inc(MOVStreamContext *sc)
{
    const MOVIndexRange *range = sc->current.range;

    sc->current.index++;
    if (range && range->end && sc->current.index >= range->end) {
        sc->current.range = range + 1;
        sc->current.index = range[1].start;
    }
}

static const MOVIndexRange *mov_current_edit(const MOVStreamContext *sc)
{
    if (sc->current.range && sc->current.range->end)
        return sc->current.range;
    /* Past the edits, the samples indexed later belong to the last one. */
    return sc->open_edit;
}

static int64_t mov_edit_dts(const MOVStreamContext *sc, const MOVIndexRange *edit, int64_t dts)
{
    return edit ? av_sat_add64(dts, edit->dts_offset) : av_sat_sub64(dts, sc->time_offset);
}

static int64_t mov_sample_dts(const MOVStreamContext *sc, int64_t dts)
{
    return mov_edit_dts(sc, mov_current_edit(sc), dts);
}

/* Look past padding and the random-access index. On a pipe, more can follow. */
static int mov_more_fragments(MOVContext *mov)
{
    AVIOContext *pb = mov->fc->pb;
    int64_t pos;
    int padding_left = 4096;
    int more = 1;

    if (!mov->next_root_atom || !mov->trex_count)
        return 0;
    if (mov->next_root_atom == mov->continued_at ||
        !(pb->seekable & AVIO_SEEKABLE_NORMAL))
        return 1;
    pos = avio_tell(pb);
    if (avio_seek(pb, mov->next_root_atom, SEEK_SET) < 0)
        return 1;

    for (;;) {
        uint64_t size = avio_rb32(pb), header_size = 8;
        uint32_t type = avio_rl32(pb);

        if (avio_feof(pb)) {
            /* A read error, such as EAGAIN, does not end the input. */
            more = !!pb->error;
            break;
        }

        if (type != MKTAG('f','r','e','e') && type != MKTAG('s','k','i','p') &&
            type != MKTAG('m','f','r','a')) {
            mov->continued_at = mov->next_root_atom;
            break;
        }
        if (size == 1) {
            size = avio_rb64(pb);
            if (avio_feof(pb))
                break;
            header_size = 16;
        }
        if (!size || (size >= header_size &&
                      avio_tell(pb) - header_size + size == avio_size(pb))) {
            more = 0;
            break;
        }
        if (size < header_size || size > padding_left) {
            mov->continued_at = mov->next_root_atom;
            break;
        }
        if (avio_skip(pb, size - header_size) < 0)
            break;
        padding_left -= size;
    }
    avio_seek(pb, pos, SEEK_SET);
    return more;
}

/* Decode order need not put the last presented picture last. */
static int64_t mov_fragment_presentation_end(const MOVStreamContext *sc, const FFStream *sti,
                                             int first, int limit, int64_t end)
{
    for (int i = first; i < limit; i++) {
        int64_t sample_end = av_sat_add64(mov_sample_pts(sc, sti, i), sc->tts_data[i].duration);
        end = FFMAX(end, sample_end);
    }
    return end;
}

/* Map the edit intervals over the coded index without rewriting it. */
static void mov_build_edit_timeline(MOVContext *mov, AVStream *st, int has_more)
{
    MOVStreamContext *sc = st->priv_data;
    int64_t media_end = mov_media_end(sc), track_end;
    FFStream *sti = ffstream(st);
    const AVIndexEntry *entries = sti->index_entries;
    int audio = st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO;
    int video = st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO;
    int fragment_media = (audio || video) && !sc->stbl_index_entries;
    int forward_only = !(mov->fc->pb->seekable & AVIO_SEEKABLE_NORMAL);
    int64_t presentation = 0, movie_time = 0, leading_empty = 0, interior_empty = 0;
    int64_t first_pts = INT64_MAX;

    int extended = 0, continue_video = 0, wait_for_fragment = 0;
    MOVIndexRange *range = sc->index_ranges;
    const MOVElst *continuation = NULL;
    const int fragmented = sc->stbl_index_entries < sti->nb_index_entries;
    int can_open = has_more && fragmented;
    int mapped_samples = 0;

    /* A seek can read an earlier fragment after the last one indexed. */
    if (fragmented) {
        const int last = sti->nb_index_entries - 1;
        media_end = FFMAX(media_end, av_sat_add64(entries[last].timestamp,
                                                  mov_media_sample_duration(st, last, media_end)));
    }
    track_end = av_sat_add64(media_end, sc->dts_shift);

    sc->open_edit = NULL;
    sc->edit_read_end = INT64_MIN;
    if (!mov->time_scale)
        avpriv_request_sample(mov->fc, "Support for mvhd.timescale = 0 with editlists");
    for (unsigned i = 0; mov->time_scale && i < sc->elst_count; i++) {
        MOVElst *edit = &sc->elst_data[i];
        const int last = i + 1 == sc->elst_count;
        const int last_media = last && edit->time >= 0 && edit->rate == 1.0;
        /* A replacement QuickTime edit already covers its fragments. */
        const int extend = last_media && !sc->elst_updated && (fragmented || (has_more && forward_only));
        int64_t start = edit->time, duration, search, target = presentation;
        int64_t authored_duration = edit->duration;
        int edit_scale = mov_edit_scale(mov, sc, start);
        int first, next_reference = 0;
        /* Like QuickTime, a later video edit presents its media start at its
         * target, whatever the reorder delay of its first picture. */
        const int own_origin = video && range > sc->index_ranges;
        int64_t end_pts = AV_NOPTS_VALUE;
        int64_t next_start = -1, min_pts = INT64_MAX;

        /* Keep frames starting before the exact end of a video media edit. */
        duration = av_rescale_rnd(authored_duration, sc->time_scale, edit_scale,
                                  audio || (video && start >= 0) ? AV_ROUND_UP : AV_ROUND_NEAR_INF);
        if (duration < 0 || start > INT64_MAX - duration)
            duration = 0;
        // The last edit may have a zero duration, which stands for the
        // accumulated duration of all samples (ISO/IEC 14496-12:2026 8.6.6.1).
        // Specified for fragmented movies, but files flattened from them keep it.
        if (!authored_duration && start >= 0 && last)
            duration = av_clip64(track_end, 0, INT64_MAX - start);
        /* Like QuickTime, the last media edit extends over the fragments. */
        if (extend) {
            /* Before the first fragment, the table's reordered tail counts. */
            int from = fragmented ? sc->stbl_index_entries : 0;
            int64_t end = video ? mov_fragment_presentation_end(sc, sti, from, sti->nb_index_entries,
                                                                track_end)
                                : track_end;
            int64_t available = av_sat_sub64(end, start);

            if (fragment_media || available > duration) {
                duration = FFMAX(available, 0);
                authored_duration = 0;
                extended = 1;
            }
        }
        /* Each edit starts at the rounded sum of the ones before it, so that
         * the rounding of their lengths does not add up. */
        if (movie_time > 0)
            target = FFMIN(target, av_rescale(movie_time, sc->time_scale, mov->time_scale));
        movie_time = authored_duration > 0 && movie_time >= 0 && edit_scale == mov->time_scale ?
                     av_sat_add64(movie_time, authored_duration) : -1;
        presentation = av_sat_add64(target, duration);
        edit->presentation_start = target;
        /* An index can describe the continuation before its first sample is read. */
        if (last_media && (!authored_duration ||
            (!extend && sc->stbl_index_entries && av_sat_add64(start, duration) <= sc->media_duration)))
            continuation = edit;
        /* Edits left for later input still count in the duration. */
        if (wait_for_fragment)
            continue;
        if (start == -1) {
            if (range > sc->index_ranges)
                interior_empty = av_sat_add64(interior_empty, duration);
            else
                leading_empty = av_sat_add64(leading_empty, duration);
            continue;
        }

        /* The first media edit uses the rounded presentation position. */
        if (range == sc->index_ranges)
            leading_empty = target;

        /* Continue decoding the same GOP across forward fragment edits. */
        if (continue_video && range[-1].end == sti->nb_index_entries) {
            wait_for_fragment = 1;
            continue;
        }

        search = start;
        if (audio) {
            search = FFMAX(av_sat_sub64(search, sc->time_scale), entries[0].timestamp);
            /* Forward edits keep decoding from the preceding edit. */
            if (!sc->dts_shift && !sc->ctts_count && range > sc->index_ranges &&
                range[-1].media_end <= start && range[-1].end < sti->nb_index_entries &&
                entries[range[-1].end].timestamp <= start)
                search = FFMAX(search, entries[range[-1].end].timestamp);
        }
        search = av_sat_sub64(search, sc->dts_shift);
        first = av_index_search_timestamp(st, search, AVSEEK_FLAG_BACKWARD);
        if (first < 0)
            first = av_index_search_timestamp(st, search, AVSEEK_FLAG_BACKWARD | AVSEEK_FLAG_ANY);
        first = FFMAX(first, 0);
        while (first > 0 && sc->ctts_count &&
               (mov_sample_pts(sc, sti, first) > start ||
                !(entries[first].flags & AVINDEX_KEYFRAME)))
            first--;

        if (continue_video)
            first = sc->ctts_count ? range[-1].end : FFMAX(first, range[-1].end);

        *range = (MOVIndexRange) {
            .start = first,
            .media_start = start,
            .media_end = av_sat_add64(start, duration),
            .duration = authored_duration,
            .presentation_start = target,
            .dts_offset = av_sat_sub64(target, start),
            .first_dts = INT64_MIN,
        };

        if ((forward_only ? audio || video : video && fragment_media) && edit->rate == 1.0) {
            unsigned next = i + 1;
            while (next < sc->elst_count && sc->elst_data[next].time == -1)
                next++;
            if (next < sc->elst_count && sc->elst_data[next].rate == 1.0 &&
                sc->elst_data[next].time >= range->media_end) {
                if (audio)
                    range->buffer_preroll = 1;
                else
                    next_start = sc->elst_data[next].time;
            }
        }

        for (int j = first; j < sti->nb_index_entries; j++) {
            int64_t pts = mov_sample_pts(sc, sti, j);
            int64_t span = mov_media_sample_duration(st, j, media_end);
            int64_t skip = FFMAX(av_sat_sub64(start, pts), 0);

            /* Keep decoding from this reference across a forward cut. Later
             * B-pictures in decode order can still belong to this edit. */
            if (next_start >= 0 && sc->ctts_count && j > first && pts >= range->media_end) {
                next_reference = 1;
                break;
            }

            if (audio && range == sc->index_ranges && j == first) {
                /* A frame thread cannot carry the skip to the next packet. */
                sc->packet_skip = span > 0 && skip > span;
                if (skip > 0) {
                    const MOVSampleDescription *desc = mov_sample_desc(sc, j);
                    int rate = desc && sc->stsd_count > 1 ? desc->sample_rate : st->codecpar->sample_rate;

                    st->codecpar->initial_padding = mov_skip_samples(st, rate, skip);
                }
                sti->skip_samples = sc->packet_skip ? 0 : st->codecpar->initial_padding;
            }
            if (mov_edit_shows(pts, range->media_end, span, skip, audio || video)) {
                if (min_pts == INT64_MAX && !own_origin && (!video || !skip) &&
                    !(pts > start && j >= sc->stbl_index_entries))
                    range->dts_offset = av_sat_sub64(av_sat_sub64(target, sc->dts_shift),
                                                    av_sat_add64(entries[j].timestamp, skip));
                min_pts = FFMIN(min_pts, video ? FFMAX(pts, start) : pts);
            }
            range->end = j + 1;
            if (span >= av_sat_sub64(range->media_end, pts) &&
                (audio || (next_start >= 0 && !sc->ctts_count) || (entries[j].flags & AVINDEX_KEYFRAME))) {
                /* Reordered pictures need a second keyframe at a distinct PTS. */
                if (audio || !sc->ctts_count || (end_pts != AV_NOPTS_VALUE && pts != end_pts))
                    break;
                end_pts = pts;
            }
        }
        /* A fragment may start with a later reference picture or a real
         * presentation gap. In either case keep the authored origin. */
        if (min_pts != INT64_MAX && !own_origin && !(video && fragment_media && min_pts > start))
            first_pts = FFMIN(first_pts, av_sat_add64(min_pts, range->dts_offset));
        if (range->end - range->start >
            FFMIN(INT_MAX - sti->nb_index_entries, sti->nb_index_entries * 16LL + (1 << 16)) -
            mapped_samples)
            break;
        /* The next edit starts before a frame kept past the end of this one. */
        if (video && range > sc->index_ranges)
            range[-1].media_end = FFMIN(range[-1].media_end,
                                        av_sat_add64(range[-1].media_start,
                                                     av_sat_sub64(target, range[-1].presentation_start)));
        mapped_samples += range->end - range->start;
        /* Later samples belong to the last media edit only if every earlier
         * range ended before the indexed samples ran out.
         * A reordered range also needs its first presented frame for the offset. */
        if (can_open && last_media &&
            !(continue_video && sc->ctts_count && min_pts == INT64_MAX))
            sc->open_edit = range;
        else if (range->end == sti->nb_index_entries)
            can_open = 0;
        continue_video = next_start >= 0;
        range++;
        /* Finish this edit before mapping the next one from partial input.
         * Seekable IAMF substreams need their shared edit map before packet
         * selection. */
        if (has_more && (forward_only || !sc->iamf) && !next_reference &&
            (range[-1].media_end > media_end ||
             (range[-1].end == sti->nb_index_entries && !last && edit[1].time >= media_end)))
            wait_for_fragment = 1;
    }

    *range = (MOVIndexRange){ .start = sti->nb_index_entries };
    sc->index_tail = range;
    sc->min_corrected_pts = first_pts == INT64_MAX ? 0 : av_sat_sub64(first_pts, leading_empty);
    for (MOVIndexRange *e = sc->index_ranges; e < range; e++) {
        if (e->duration)
            sc->edit_read_end = FFMAX(sc->edit_read_end, e->media_end);
        if (video && sc->min_corrected_pts > 0 && e == sc->index_ranges)
            e->dts_offset = av_sat_sub64(e->dts_offset, sc->min_corrected_pts);
        if (video && e > sc->index_ranges && e[-1].end == e->start &&
            e[-1].media_end <= e->media_start)
            e->first_dts = FFMAX(av_sat_add64(av_sat_add64(entries[e[-1].end - 1].timestamp,
                                                           e[-1].dts_offset), 1),
                                 av_sat_add64(e[-1].first_dts, e[-1].end - e[-1].start));
    }
    /* Replayed edits trim their boundary packets independently. */
    if (range - sc->index_ranges > 1) {
        sc->packet_skip = 1;
        sti->skip_samples = 0;
    }
    st->start_time = leading_empty;
    if (continuation && sc->has_sidx && !sc->elst_updated) {
        int i = search_frag_moof_offset(&mov->frag_index, sc->first_frag_offset);
        const MOVFragmentStreamInfo *first = get_frag_stream_info(&mov->frag_index, i, sc->id);
        int64_t offset = av_sat_sub64(continuation->presentation_start, continuation->time);
        int64_t indexed = sc->sidx_end;

        /* Only map the index through the edit when it uses media time. */
        if (first && first->sidx_pts == continuation->time && first->sidx_pts == first->tfdt_dts)
            indexed = av_sat_add64(indexed, offset);
        st->duration = FFMAX(indexed, av_sat_add64(sc->media_duration, offset));
    } else if (extended)
        st->duration = presentation;
    else if (sc->media_duration != AV_NOPTS_VALUE)
        st->duration = FFMIN(av_sat_add64(sc->media_duration, interior_empty), presentation);
}

/* Return 1 if the sample selection must be retried, 0 if unchanged, or an error. */
static int mov_update_edit_timeline(MOVContext *mov, AVStream *st)
{
    MOVStreamContext *sc = st->priv_data;
    int has_more;
    FFStream *sti = ffstream(st);
    const int nb_samples = sti->nb_index_entries;
    const MOVIndexRange *at = sc->current.range;
    const int mapped = !!at, skip = sti->skip_samples;
    const int grown = mapped && sc->elst_samples >= 0;
    int sample = sc->current.index;

    if (!sc->elst_data || sc->elst_samples >= nb_samples)
        return 0;
    has_more = mov_more_fragments(mov);
    /* A track may not have any samples in the opening fragment. */
    if (!nb_samples) {
        if (!has_more)
            av_freep(&sc->elst_data);
        return 0;
    }
    if (sc->elst_samples < 0) {
        MOVIndexRange *ranges;

        mov_join_edits(mov, sc);
        /* Reuse the mapping until a new edit list arrives. Leave room for
         * a fragment continuation and the terminating range. */
        ranges = av_realloc_array(sc->index_ranges, (size_t)sc->elst_count + 2, sizeof(*ranges));
        if (!ranges)
            return AVERROR(ENOMEM);
        sc->index_ranges = ranges;
    }

    /* Past the edits, the position is at the end of the last one, which can grow. */
    if (grown) {
        const int64_t media_end = mov_media_end(sc);
        int pending;

        if (at == sc->index_tail && at > sc->index_ranges) {
            sample = at[-1].end + (sample - at->start);
            at--;
        }

        /* While a later forward edit is still beyond the available media,
         * append only samples that end before its presentation starts. */
        pending = !at->duration && at->first_dts != INT64_MIN &&
                  at->media_start == at->media_end;
        /* Extend an unfinished edit without rescanning its mapped prefix.
         * Check reordered samples against both boundaries before appending. */
        if (has_more &&
            (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO ||
             st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) && !sc->iamf &&
            at + 1 == sc->index_tail &&
            at->end == sc->index_tail->start && at->end == sc->current.index &&
            nb_samples > at->end && nb_samples <= INT_MAX / 2 &&
            (pending || (at->duration && at->media_end > media_end &&
                         mov_sample_pts(sc, sti, at->end - 1) >= at->media_start))) {
            int j;

            for (j = at->end; j < nb_samples; j++) {
                int64_t pts = mov_sample_pts(sc, sti, j);
                int64_t end = av_sat_add64(pts, mov_media_sample_duration(st, j, media_end));

                if (pending ? end > at->media_start :
                    pts < at->media_start || end >= at->media_end ||
                    av_sat_add64(pts, at->dts_offset) < st->start_time)
                    break;
            }
            if (j == nb_samples) {
                if (!pending)
                    st->duration = FFMAX(st->duration, av_sat_add64(at->presentation_start,
                                                                    av_sat_sub64(media_end, at->media_start)));
                sc->index_tail[-1].end = sc->index_tail->start = sc->elst_samples = nb_samples;
                sc->current.range = at;
                return 1;
            }
        }
    }

    mov_build_edit_timeline(mov, st, has_more);
    if (!mapped && (!sc->elst_updated || !sample)) {
        mov_rewind_samples(sc);
    } else {
        const MOVIndexRange *edit = sc->index_ranges;

        if (grown) {
            edit = FFMIN(at, sc->index_tail);
            /* New keyframes can move the preroll start of this edit. */
            if (edit->end && sample >= edit->end) {
                edit++;
                if (!edit->end || edit->first_dts == INT64_MIN)
                    sample = edit->start;
            }
        } else {
            /* A fragment replaced the edits while the track plays. */
            while (edit->end && ((mapped && sample < edit->start) || sample >= edit->end))
                edit++;
            sc->vorbis_next_index = -1;
        }
        sample = edit->end ? FFMAX(sample, edit->start) : edit->start;
        sc->current = (MOVSampleCursor){ edit, sample };
        sti->skip_samples = skip;
    }
    /* IAMF substreams share this track. */
    for (unsigned i = 0; sc->iamf && i < mov->fc->nb_streams; i++) {
        AVStream *sub = mov->fc->streams[i];
        if (sub->priv_data == sc) {
            sub->start_time = st->start_time;
            sub->duration   = st->duration;
        }
    }

    /* Map the samples indexed later again while an earlier edit can take them.
     * Sparse seeks can insert samples into an already mapped edit. */
    sc->elst_samples = has_more && !sc->open_edit ? nb_samples : INT_MAX;
    if (sc->elst_samples == INT_MAX && !mov->frag_index.complete)
        av_freep(&sc->elst_data);
    return 1;
}

static uint32_t get_sgpd_sync_index(const MOVStreamContext *sc, int nal_unit_type)
{
    for (uint32_t i = 0; i < sc->sgpd_sync_count; i++)
        if (sc->sgpd_sync[i] == nal_unit_type)
            return i + 1;
    return 0;
}

static int build_open_gop_key_points(AVStream *st)
{
    int k;
    int sample_id = 0;
    int open_key_samples_count = 0;
    uint32_t cra_index;
    MOVStreamContext *sc = st->priv_data;

    if (st->codecpar->codec_id != AV_CODEC_ID_HEVC || !sc->sync_group_count ||
        sc->tts_count)
        return 0;

    av_freep(&sc->open_key_samples);
    sc->open_key_samples_count = 0;

    /* The following HEVC NAL type reveal the use of open GOP sync points
     * (TODO: BLA types may also be concerned) */
    cra_index = get_sgpd_sync_index(sc, HEVC_NAL_CRA_NUT); /* Clean Random Access */
    if (!cra_index)
        return 0;

    /* Build a list of open-GOP key samples */
    for (uint32_t i = 0; i < sc->sync_group_count; i++)
        if (sc->sync_group[i].index == cra_index) {
            if (sc->sync_group[i].count > INT_MAX - open_key_samples_count)
                return AVERROR(ENOMEM);
            open_key_samples_count += sc->sync_group[i].count;
        }
    if (open_key_samples_count) {
        sc->open_key_samples = av_calloc(open_key_samples_count, sizeof(*sc->open_key_samples));
        if (!sc->open_key_samples)
            return AVERROR(ENOMEM);
    }
    k = 0;
    for (uint32_t i = 0; i < sc->sync_group_count; i++) {
        const MOVSbgp *sg = &sc->sync_group[i];
        if (sg->index == cra_index)
            for (uint32_t j = 0; j < sg->count; j++)
                sc->open_key_samples[k++] = sample_id;
        if (sg->count > INT_MAX - sample_id) {
            av_freep(&sc->open_key_samples);
            return AVERROR_PATCHWELCOME;
        }
        sample_id += sg->count;
    }
    sc->open_key_samples_count = open_key_samples_count;

    /* Identify the minimal time step between samples */
    sc->min_sample_duration = UINT_MAX;
    for (uint32_t i = 0; i < sc->stts_count; i++)
        sc->min_sample_duration = FFMIN(sc->min_sample_duration, sc->stts_data[i].duration);

    return 0;
}

/* Expand CTTS and, for packet-based tables, STTS over the same coded samples. */
static int mov_merge_tts_data(MOVStreamContext *sc, int use_stts)
{
    int offsets = 0, durations = 0;

    if (!sc->ctts_data && !sc->stts_data)
        return 0;
    if (!sc->sample_count || sc->sample_count >= UINT_MAX / sizeof(*sc->tts_data))
        return AVERROR_INVALIDDATA;

    if (!sc->ctts_data)
        sc->ctts_count = 0;
    if (!use_stts || !sc->stts_data)
        sc->stts_count = 0;
    if (sc->ctts_count || sc->stts_count) {
        av_fast_mallocz(&sc->tts_data, &sc->tts_allocated_size,
                        sc->sample_count * sizeof(*sc->tts_data));
        if (!sc->tts_data)
            return AVERROR(ENOMEM);
    }

    for (unsigned i = 0; i < sc->ctts_count && offsets < sc->sample_count; i++)
        for (unsigned j = 0; j < sc->ctts_data[i].count && offsets < sc->sample_count; j++)
            sc->tts_data[offsets++].offset = sc->ctts_data[i].offset;
    for (unsigned i = 0; i < sc->stts_count && durations < sc->sample_count; i++)
        for (unsigned j = 0; j < sc->stts_data[i].count && durations < sc->sample_count; j++) {
            sc->tts_data[durations].duration = sc->stts_data[i].duration;
            sc->tts_data[durations++].present = 1;
        }
    sc->sample_offsets_count = offsets;
    sc->tts_count = FFMAX(offsets, durations);
    av_freep(&sc->ctts_data);
    av_freep(&sc->stts_data);
    sc->ctts_allocated_size = sc->stts_allocated_size = 0;
    return 0;
}

static int mov_alloc_index(FFStream *sti, unsigned int count)
{
    int ret;

    if (count >= UINT_MAX / sizeof(*sti->index_entries) - sti->nb_index_entries)
        return AVERROR(ENOMEM);
    count += sti->nb_index_entries;
    ret = av_reallocp_array(&sti->index_entries, count, sizeof(*sti->index_entries));
    if (ret < 0) {
        sti->nb_index_entries = 0;
        return ret;
    }
    sti->index_entries_allocated_size = count * sizeof(*sti->index_entries);
    return 0;
}

static int mov_build_index(MOVContext *mov, AVStream *st)
{
    MOVStreamContext *sc = st->priv_data;
    FFStream *const sti = ffstream(st);
    int64_t current_offset;
    int64_t current_dts = 0;
    unsigned int stsc_index = 0;
    unsigned int stss_index = 0;
    unsigned int stps_index = 0;
    unsigned int i, j;
    uint64_t stream_size = 0;
    int64_t first_pts = INT64_MAX, last_pts = INT64_MIN;
    int reordered = 0;

    int ret = build_open_gop_key_points(st);

    for (i = 0; i < sc->stsc_count; i++)
        sc->stsc_data[i].index = INT_MAX;
    if (ret < 0)
        goto fail;

    if (sc->elst_count) {
        const MOVElst *edits = sc->elst_data;
        int first = edits[0].time == -1;
        int64_t empty_duration = first ? edits[0].duration : 0;
        int64_t start_time = first < sc->elst_count ? FFMAX(edits[first].time, 0) : 0;

        /* A media edit replaces priming from the sample description. */
        if (sc->sample_count && st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
            for (unsigned i = first; i < sc->elst_count; i++)
                if (edits[i].time >= 0)
                    st->codecpar->initial_padding = 0;

        /* adjust first dts according to edit list */
        if ((empty_duration || start_time) && mov->time_scale > 0) {
            if (empty_duration)
                empty_duration = av_rescale(empty_duration, sc->time_scale, mov->time_scale);

            if (av_sat_sub64(start_time, empty_duration) != start_time - (uint64_t)empty_duration)
                av_log(mov->fc, AV_LOG_WARNING, "start_time - empty_duration is not representable\n");

            sc->time_offset = start_time -  (uint64_t)empty_duration;
            sc->min_corrected_pts = start_time;
        }
    }

    /* A packet-based sample table can store a whole coded block at one tick. */
    const int block_sample_table = sc->audio_cid == -2 && sc->samples_per_frame > 1 &&
                                   sc->stsz_sample_size == sc->bytes_per_frame &&
                                   sc->stsz_sample_size;

    if (!(st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && !block_sample_table &&
          sc->stts_count == 1 && sc->stts_data && sc->stts_data[0].duration == 1)) {
        unsigned int current_sample = 0;
        unsigned int sample_size;
        unsigned int distance = 0;
        unsigned int rap_group_index = 0;
        unsigned int rap_group_sample = 0;
        int rap_group_present = sc->rap_group_count && sc->rap_group;
        int key_off = (sc->keyframe_count && sc->keyframes[0] > 0) || (sc->stps_count && sc->stps_data[0] > 0);

        av_assert0(sc->dts_shift >= 0);
        current_dts -= sc->dts_shift;
        if (!sc->sample_count || sti->nb_index_entries || sc->tts_count)
            return 0;
        ret = mov_alloc_index(sti, sc->sample_count);
        if (ret < 0)
            return ret;

        ret = mov_merge_tts_data(sc, 1);
        if (ret < 0)
            goto fail;

        for (i = 0; i < sc->chunk_count; i++) {
            int64_t next_offset = i+1 < sc->chunk_count ? sc->chunk_offsets[i+1] : INT64_MAX;
            current_offset = sc->chunk_offsets[i];
            while (mov_stsc_index_valid(stsc_index, sc->stsc_count) &&
                i + 1 == sc->stsc_data[stsc_index + 1].first)
                stsc_index++;
            if (sc->stsc_data[stsc_index].index == INT_MAX)
                sc->stsc_data[stsc_index].index = sti->nb_index_entries;

            if (next_offset > current_offset && sc->sample_size>0 && sc->sample_size < sc->stsz_sample_size &&
                sc->stsc_data[stsc_index].count * (int64_t)sc->stsz_sample_size > next_offset - current_offset) {
                av_log(mov->fc, AV_LOG_WARNING, "STSZ sample size %d invalid (too large), ignoring\n", sc->stsz_sample_size);
                sc->stsz_sample_size = sc->sample_size;
            }
            if (sc->stsz_sample_size>0 && sc->stsz_sample_size < sc->sample_size) {
                av_log(mov->fc, AV_LOG_WARNING, "STSZ sample size %d invalid (too small), ignoring\n", sc->stsz_sample_size);
                sc->stsz_sample_size = sc->sample_size;
            }

            for (j = 0; j < sc->stsc_data[stsc_index].count; j++) {
                int keyframe = 0;
                if (current_sample >= sc->sample_count) {
                    av_log(mov->fc, AV_LOG_ERROR, "wrong sample count\n");
                    return 0;
                }

                if (!sc->keyframe_absent && (!sc->keyframe_count || current_sample+key_off == sc->keyframes[stss_index])) {
                    keyframe = 1;
                    if (stss_index + 1 < sc->keyframe_count)
                        stss_index++;
                } else if (sc->stps_count && current_sample+key_off == sc->stps_data[stps_index]) {
                    keyframe = 1;
                    if (stps_index + 1 < sc->stps_count)
                        stps_index++;
                }
                if (rap_group_present && rap_group_index < sc->rap_group_count) {
                    if (sc->rap_group[rap_group_index].index > 0)
                        keyframe = 1;
                    if (++rap_group_sample == sc->rap_group[rap_group_index].count) {
                        rap_group_sample = 0;
                        rap_group_index++;
                    }
                }
                if (sc->keyframe_absent
                    && !sc->stps_count
                    && !rap_group_present
                    && (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO || (i==0 && j==0)))
                     keyframe = 1;
                if (keyframe)
                    distance = 0;
                sample_size = sc->stsz_sample_size > 0 ? sc->stsz_sample_size : sc->sample_sizes[current_sample];
                if (current_offset > INT64_MAX - sample_size) {
                    av_log(mov->fc, AV_LOG_ERROR, "Current offset %"PRId64" or sample size %u is too large\n",
                           current_offset,
                           sample_size);
                    return 0;
                }

                if (sc->pseudo_stream_id == -1 ||
                   sc->stsc_data[stsc_index].id - 1 == sc->pseudo_stream_id) {
                    AVIndexEntry *e;
                    if (sample_size > 0x3FFFFFFF) {
                        av_log(mov->fc, AV_LOG_ERROR, "Sample size %u is too large\n", sample_size);
                        return 0;
                    }
                    e = &sti->index_entries[sti->nb_index_entries++];
                    e->pos = current_offset;
                    e->timestamp = current_dts;
                    e->size = sample_size;
                    e->min_distance = distance;
                    e->flags = keyframe ? AVINDEX_KEYFRAME : 0;
                    sc->has_nonkey |= !keyframe;
                    av_log(mov->fc, AV_LOG_TRACE, "AVIndex stream %d, sample %u, offset %"PRIx64", dts %"PRId64", "
                            "size %u, distance %u, keyframe %d\n", st->index, current_sample,
                            current_offset, current_dts, sample_size, distance, keyframe);
                    if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && sti->nb_index_entries < 100)
                        ff_rfps_add_frame(mov->fc, st, current_dts);
                    if (sc->sample_offsets_count) {
                        int64_t pts = mov_sample_pts(sc, sti, sti->nb_index_entries - 1);
                        reordered |= pts < last_pts;
                        first_pts = FFMIN(first_pts, pts);
                        last_pts  = FFMAX(last_pts, pts);
                    }
                }

                current_offset += sample_size;
                stream_size += sample_size;

                /* For a short timing table, continue with its last delta. */
                unsigned int duration = sc->tts_count ? sc->tts_data[FFMIN(current_sample, sc->tts_count - 1)].duration : 0;
                if (current_dts > INT64_MAX - duration)
                    return 0;
                current_dts += duration;
                sc->stbl_end = current_dts;

                distance++;
                current_sample++;
            }
        }
        if (st->duration > 0)
            st->codecpar->bit_rate = stream_size*8*sc->time_scale/st->duration;
    } else {
        unsigned chunk_samples, total = 0;

        if (!sc->chunk_count || sc->tts_count)
            return 0;

        // compute total chunk count
        for (i = 0; i < sc->stsc_count; i++) {
            unsigned count, chunk_count;

            chunk_samples = sc->stsc_data[i].count;
            if (i != sc->stsc_count - 1 &&
                sc->samples_per_frame && chunk_samples % sc->samples_per_frame) {
                av_log(mov->fc, AV_LOG_ERROR, "error unaligned chunk\n");
                return 0;
            }

            if (sc->samples_per_frame >= 160) { // gsm
                count = chunk_samples / sc->samples_per_frame;
            } else if (sc->samples_per_frame > 1) {
                unsigned samples = (1024/sc->samples_per_frame)*sc->samples_per_frame;
                count = (chunk_samples+samples-1) / samples;
            } else {
                count = (chunk_samples+1023) / 1024;
            }

            if (mov_stsc_index_valid(i, sc->stsc_count))
                chunk_count = sc->stsc_data[i+1].first - sc->stsc_data[i].first;
            else
                chunk_count = sc->chunk_count - (sc->stsc_data[i].first - 1);
            total += chunk_count * count;
        }

        av_log(mov->fc, AV_LOG_TRACE, "chunk count %u\n", total);
        ret = mov_alloc_index(sti, total);
        if (ret < 0)
            return ret;

        // populate index
        for (i = 0; i < sc->chunk_count; i++) {
            current_offset = sc->chunk_offsets[i];
            if (mov_stsc_index_valid(stsc_index, sc->stsc_count) &&
                i + 1 == sc->stsc_data[stsc_index + 1].first)
                stsc_index++;
            if (sc->stsc_data[stsc_index].index == INT_MAX)
                sc->stsc_data[stsc_index].index = sti->nb_index_entries;
            chunk_samples = sc->stsc_data[stsc_index].count;

            while (chunk_samples > 0) {
                AVIndexEntry *e;
                unsigned size, samples;

                if (sc->samples_per_frame > 1 && !sc->bytes_per_frame) {
                    avpriv_request_sample(mov->fc,
                           "Zero bytes per frame, but %d samples per frame",
                           sc->samples_per_frame);
                    return 0;
                }

                if (sc->samples_per_frame >= 160) { // gsm
                    samples = sc->samples_per_frame;
                    size = sc->bytes_per_frame;
                } else {
                    if (sc->samples_per_frame > 1) {
                        samples = FFMIN((1024 / sc->samples_per_frame)*
                                        sc->samples_per_frame, chunk_samples);
                        size = (samples / sc->samples_per_frame) * sc->bytes_per_frame;
                    } else {
                        samples = FFMIN(1024, chunk_samples);
                        size = samples * sc->sample_size;
                    }
                }

                if (sti->nb_index_entries >= total) {
                    av_log(mov->fc, AV_LOG_ERROR, "wrong chunk count %u\n", total);
                    return 0;
                }
                if (size > 0x3FFFFFFF) {
                    av_log(mov->fc, AV_LOG_ERROR, "Sample size %u is too large\n", size);
                    return 0;
                }
                e = &sti->index_entries[sti->nb_index_entries++];
                e->pos = current_offset;
                e->timestamp = current_dts;
                e->size = size;
                e->min_distance = 0;
                e->flags = AVINDEX_KEYFRAME;
                av_log(mov->fc, AV_LOG_TRACE, "AVIndex stream %d, chunk %u, offset %"PRIx64", dts %"PRId64", "
                       "size %u, duration %u\n", st->index, i, current_offset, current_dts,
                       size, samples);

                current_offset += size;
                stream_size += size;
                if (current_dts > INT64_MAX - samples)
                    return 0;
                current_dts += samples;
                chunk_samples -= samples;
            }
        }

        ret = mov_merge_tts_data(sc, 0);
        if (ret < 0)
            goto fail;
    }
    if (sc->stsz_sample_size > 0) /* not counted in mov_read_stsz() */
        sc->data_size = stream_size;

    // Update start time of the stream.
    if (st->start_time == AV_NOPTS_VALUE && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && sti->nb_index_entries > 0) {
        st->start_time = av_sat_add64(sti->index_entries[0].timestamp, sc->dts_shift);
        if (sc->tts_data) {
            st->start_time = av_sat_add64(st->start_time, sc->tts_data[0].offset);
        }
    }

    /* The deltas of reordered video need not add up to its presented duration.
     * QuickTime can extend the last one to the end of the last frame. */
    if (reordered && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
        sc->stts_count && sc->tts_count == sti->nb_index_entries) {
        /* Not with pictures before the first decode time: the deltas then
         * end after the last frame. */
        if (sc->track_end > last_pts && first_pts >= 0)
            last_pts = sc->track_end;
        else
            last_pts = av_sat_add64(last_pts, sc->tts_data[sc->tts_count - 1].duration);
        st->duration = sc->media_duration = av_sat_sub64(last_pts, first_pts);
    }

    mov_estimate_video_delay(mov, st);
    return 0;

fail:
    /* Keep accepting incomplete sample tables, but report allocation failures. */
    return ret == AVERROR(ENOMEM) ? ret : 0;
}

typedef struct MOVPresentationSample {
    int index;
    int64_t pts;
} MOVPresentationSample;

static int mov_compare_presentation_samples(const void *a, const void *b)
{
    const MOVPresentationSample *sa = a;
    const MOVPresentationSample *sb = b;

    return (sa->pts > sb->pts) - (sa->pts < sb->pts);
}

/*
 * Set sample durations from adjacent presentation timestamps.
 */
static void mov_update_sample_durations(MOVContext *mov, AVStream *st)
{
    MOVStreamContext *sc = st->priv_data;
    FFStream *const sti = ffstream(st);
    MOVPresentationSample *samples = NULL;
    int count = sti->nb_index_entries;

    /* A single STTS entry describes a fixed sample delta. */
    if (st->codecpar->codec_type != AVMEDIA_TYPE_VIDEO ||
        !sc->ctts_count || sc->stts_count < 2 ||
        count < 2 || sc->tts_count != count)
        return;

    samples = av_malloc_array(count, sizeof(*samples));
    if (!samples)
        return;

    for (int i = 0; i < count; i++) {
        if (!sc->tts_data[i].present)
            goto fail;
        samples[i].index = i;
        samples[i].pts = mov_sample_pts(sc, sti, i);
    }

    qsort(samples, count, sizeof(*samples), mov_compare_presentation_samples);

    /* Validate all intervals before changing the sample table. */
    for (int i = 1; i < count; i++)
        if ((uint64_t)samples[i].pts - samples[i - 1].pts > UINT_MAX)
            goto fail;

    /* Samples sharing a PTS last until the next distinct PTS. The last
     * group keeps its stored durations. */
    for (int first = 0, i = 1; i < count; i++) {
        uint64_t duration = (uint64_t)samples[i].pts - samples[first].pts;
        if (duration)
            for (; first < i; first++)
                sc->tts_data[samples[first].index].duration = duration;
    }

    av_log(mov->fc, AV_LOG_DEBUG,
           "Updated sample durations in presentation order for stream %d\n",
           st->index);

fail:
    av_free(samples);
}

static int test_same_origin(const char *src, const char *ref) {
    char src_proto[64];
    char ref_proto[64];
    char src_auth[256];
    char ref_auth[256];
    char src_host[256];
    char ref_host[256];
    int src_port=-1;
    int ref_port=-1;

    av_url_split(src_proto, sizeof(src_proto), src_auth, sizeof(src_auth), src_host, sizeof(src_host), &src_port, NULL, 0, src);
    av_url_split(ref_proto, sizeof(ref_proto), ref_auth, sizeof(ref_auth), ref_host, sizeof(ref_host), &ref_port, NULL, 0, ref);

    if (strlen(src) == 0) {
        return -1;
    } else if (strlen(src_auth) + 1 >= sizeof(src_auth) ||
        strlen(ref_auth) + 1 >= sizeof(ref_auth) ||
        strlen(src_host) + 1 >= sizeof(src_host) ||
        strlen(ref_host) + 1 >= sizeof(ref_host)) {
        return 0;
    } else if (strcmp(src_proto, ref_proto) ||
               strcmp(src_auth, ref_auth) ||
               strcmp(src_host, ref_host) ||
               src_port != ref_port) {
        return 0;
    } else
        return 1;
}

static int mov_open_dref(MOVContext *c, AVIOContext **pb, const char *src, MOVDref *ref)
{
    /* try relative path, we do not try the absolute because it can leak information about our
       system to an attacker */
    if (ref->nlvl_to > 0 && ref->nlvl_from > 0) {
        char filename[1025];
        const char *src_path;
        int i, l;

        /* find a source dir */
        src_path = strrchr(src, '/');
        if (src_path)
            src_path++;
        else
            src_path = src;

        /* find a next level down to target */
        for (i = 0, l = strlen(ref->path) - 1; l >= 0; l--)
            if (ref->path[l] == '/') {
                if (i == ref->nlvl_to - 1)
                    break;
                else
                    i++;
            }

        /* compose filename if next level down to target was found */
        if (i == ref->nlvl_to - 1 && src_path - src  < sizeof(filename)) {
            memcpy(filename, src, src_path - src);
            filename[src_path - src] = 0;

            for (i = 1; i < ref->nlvl_from; i++)
                av_strlcat(filename, "../", sizeof(filename));

            av_strlcat(filename, ref->path + l + 1, sizeof(filename));
            if (!c->use_absolute_path) {
                int same_origin = test_same_origin(src, filename);

                if (!same_origin) {
                    av_log(c->fc, AV_LOG_ERROR,
                        "Reference with mismatching origin, %s not tried for security reasons, "
                        "set demuxer option use_absolute_path to allow it anyway\n",
                        ref->path);
                    return AVERROR(ENOENT);
                }

                if (strstr(ref->path + l + 1, "..") ||
                    strstr(ref->path + l + 1, ":") ||
                    (ref->nlvl_from > 1 && same_origin < 0) ||
                    (filename[0] == '/' && src_path == src))
                    return AVERROR(ENOENT);
            }

            if (strlen(filename) + 1 == sizeof(filename))
                return AVERROR(ENOENT);
            if (!c->fc->io_open(c->fc, pb, filename, AVIO_FLAG_READ, NULL))
                return 0;
        }
    } else if (c->use_absolute_path) {
        av_log(c->fc, AV_LOG_WARNING, "Using absolute path on user request, "
               "this is a possible security issue\n");
        if (!c->fc->io_open(c->fc, pb, ref->path, AVIO_FLAG_READ, NULL))
            return 0;
    } else {
        av_log(c->fc, AV_LOG_ERROR,
               "Absolute path %s not tried for security reasons, "
               "set demuxer option use_absolute_path to allow absolute paths\n",
               ref->path);
    }

    return AVERROR(ENOENT);
}

static void fix_timescale(MOVContext *c, MOVStreamContext *sc)
{
    if (sc->time_scale <= 0) {
        av_log(c->fc, AV_LOG_WARNING, "stream %d, timescale not set\n", sc->ffindex);
        sc->time_scale = c->time_scale;
        if (sc->time_scale <= 0)
            sc->time_scale = 1;
    }
}

#if CONFIG_IAMFDEC
static int mov_update_iamf_streams(MOVContext *c, const AVStream *st)
{
    const MOVStreamContext *sc = st->priv_data;
    const IAMFContext *iamf = &sc->iamf->iamf;

    for (int i = 0; i < iamf->nb_audio_elements; i++) {
        const AVStreamGroup *stg = NULL;

        for (int j = 0; j < c->fc->nb_stream_groups; j++)
            if (c->fc->stream_groups[j]->type == AV_STREAM_GROUP_PARAMS_IAMF_AUDIO_ELEMENT &&
                c->fc->stream_groups[j]->id   == iamf->audio_elements[i]->audio_element_id)
                stg = c->fc->stream_groups[j];
        av_assert0(stg);

        for (int j = 0; j < stg->nb_entries; j++) {
            const FFStream *sti = cffstream(st);
            AVStream *out = stg->entries[j]->stream;
            FFStream *out_sti = ffstream(stg->entries[j]->stream);

            out->codecpar->bit_rate = 0;

            if (out == st)
                continue;

            out->time_base           = st->time_base;
            out->start_time          = st->start_time;
            out->duration            = st->duration;
            out->nb_frames           = st->nb_frames;
            out->discard             = st->discard;

            av_assert0(!out_sti->index_entries);
            out_sti->index_entries = av_malloc(sti->index_entries_allocated_size);
            if (!out_sti->index_entries)
                return AVERROR(ENOMEM);

            out_sti->index_entries_allocated_size = sti->index_entries_allocated_size;
            out_sti->nb_index_entries = sti->nb_index_entries;
            out_sti->skip_samples = sti->skip_samples;
            if (sti->index_entries_allocated_size)
                memcpy(out_sti->index_entries, sti->index_entries, sti->index_entries_allocated_size);
        }
    }

    return 0;
}
#endif

static int sanity_checks(void *log_obj, MOVStreamContext *sc, int index)
{
    if ((sc->chunk_count && (!sc->stts_count || !sc->stsc_count ||
                            (!sc->sample_size && !sc->sample_count))) ||
        (sc->sample_count && (!sc->chunk_count ||
                             (!sc->sample_size && !sc->sample_sizes)))) {
        av_log(log_obj, AV_LOG_ERROR, "stream %d, missing mandatory atoms, broken header\n",
               index);
        return 1;
    }

    if (sc->stsc_count && sc->stsc_data[ sc->stsc_count - 1 ].first > sc->chunk_count) {
        av_log(log_obj, AV_LOG_ERROR, "stream %d, contradictionary STSC and STCO\n",
               index);
        return 2;
    }
    return 0;
}

typedef struct MOVFitPoint {
    int64_t ticks;   ///< start of a sample table entry in the track clock
    int64_t samples; ///< start of the same entry in audio samples
} MOVFitPoint;

typedef struct MOVBestFit {
    int samples;        ///< samples in a packet
    int rate;           ///< sample rate, the clock the track is moved to
    int time_scale;     ///< clock of the sample table
    int64_t min_ticks;  ///< shortest duration a packet may be stored with
    int64_t max_ticks;  ///< longest duration a packet may be stored with
    MOVFitPoint *point; ///< start of each stts entry, then the table's end
} MOVBestFit;

/**
 * Number of samples each packet of an audio track decodes to, 0 if unknown.
 */
static int mov_fit_packet_samples(MOVContext *c, const AVStream *st)
{
    const AVCodecParameters *par = st->codecpar;
    const MOVStreamContext *sc = st->priv_data;
    MPEG4AudioConfig cfg = { 0 };

    if (par->codec_type != AVMEDIA_TYPE_AUDIO || par->sample_rate <= 0 ||
        par->frame_size <= 0)
        return 0;
    if (par->codec_id != AV_CODEC_ID_AAC)
        return par->frame_size;
    if (avpriv_mpeg4audio_get_config2(&cfg, par->extradata,
                                      par->extradata_size, 1, c->fc) < 0)
        return 0;
    // A clock at twice the core rate hints at implicit SBR, which the
    // configuration cannot confirm.
    if (cfg.sbr < 0 && sc->time_scale == 2LL * cfg.sample_rate)
        return 0;
    return par->frame_size;
}

/**
 * Fill fit->point from the sample table. A duration within one tick of the
 * packet length is that length. Other durations are gaps, rescaled with the
 * rounding carried from gap to gap so that it does not accumulate.
 *
 * @return 0 if the table fits, AVERROR(EINVAL) if it does not
 */
static int mov_fit_points(const MOVStreamContext *sc, MOVBestFit *fit)
{
    int64_t gap_ticks = 0, gap_samples = 0, previous = -1;

    for (unsigned i = 0; i < sc->stts_count; i++) {
        int64_t duration = sc->stts_data[i].duration;
        int64_t count    = sc->stts_data[i].count;
        int64_t fitted   = fit->samples;
        int last = i + 1 == sc->stts_count;

        if (count > INT_MAX)
            return AVERROR(EINVAL);
        // At the sample rate a short final packet can carry an exact trim.
        if (fit->time_scale == fit->rate && last && count == 1 &&
            duration < fit->samples) {
            fitted = duration;
        } else if (count && (duration < fit->min_ticks ||
                             duration > fit->max_ticks)) {
            // A repeated duration that is not the packet length means the
            // packets are not what the codec parameters say.
            if (count > 1 || duration == previous)
                return AVERROR(EINVAL);
            gap_ticks += duration;
            fitted = av_rescale(gap_ticks, fit->rate, fit->time_scale) -
                     gap_samples;
            if (fitted > UINT32_MAX)
                return AVERROR(EINVAL);
            gap_samples += fitted;
        }
        if (count)
            previous = duration;
        fit->point[i + 1].ticks   = av_sat_add64(fit->point[i].ticks,
                                                 duration * count);
        fit->point[i + 1].samples = av_sat_add64(fit->point[i].samples,
                                                 fitted * count);
    }
    if (!fit->point[sc->stts_count].ticks ||
        fit->point[sc->stts_count].ticks   == INT64_MAX ||
        fit->point[sc->stts_count].samples == INT64_MAX)
        return AVERROR(EINVAL);
    return 0;
}

/**
 * Convert a media time to audio samples: the fitted start of the packet it
 * falls in, plus the offset into that packet. Past the table, the excess is
 * rescaled from its end.
 */
static int64_t mov_fit_media_time(const MOVStreamContext *sc,
                                  const MOVBestFit *fit, int64_t time)
{
    const MOVFitPoint *end = &fit->point[sc->stts_count];
    unsigned lo = 0, hi = sc->stts_count;
    int64_t duration, fitted, packets, offset;

    if (time >= end->ticks) {
        offset = av_rescale(time - end->ticks, fit->rate, fit->time_scale);
        return offset < 0 ? INT64_MAX : av_sat_add64(end->samples, offset);
    }
    while (hi - lo > 1) {
        unsigned mid = lo + (hi - lo) / 2;
        if (fit->point[mid].ticks <= time)
            lo = mid;
        else
            hi = mid;
    }
    duration = sc->stts_data[lo].duration;
    fitted   = (fit->point[lo + 1].samples - fit->point[lo].samples) /
               sc->stts_data[lo].count;
    packets  = (time - fit->point[lo].ticks) / duration;
    offset   = av_rescale(time - fit->point[lo].ticks - packets * duration,
                          fit->rate, fit->time_scale);
    return fit->point[lo].samples + packets * fitted + FFMIN(offset, fitted);
}

/**
 * Convert an edit to audio samples. Its end is a media time like its start,
 * so a duration the clock overstates or understates follows the packets.
 */
static void mov_fit_edit(const MOVContext *c, const MOVStreamContext *sc,
                         const MOVBestFit *fit, MOVElst *edit)
{
    int64_t start = edit->time, ticks, end;

    if (start < 0)
        return;
    edit->time = mov_fit_media_time(sc, fit, start);
    if (c->time_scale <= 0 || edit->duration <= 0)
        return;
    ticks   = av_rescale(edit->duration, fit->time_scale, c->time_scale);
    end     = ticks < 0 ? INT64_MAX : av_sat_add64(start, ticks);
    edit->duration = av_sat_sub64(mov_fit_media_time(sc, fit, end),
                                  edit->time);
}

/**
 * best_fit_ts: move the sample table of an audio track to a clock of one
 * tick per sample, before the index is built from it.
 *
 * Called from mov_read_trak() once the track's boxes are read. The index,
 * the edit list handling and the packet durations all derive from the
 * sample table and the track time scale, so they follow without knowing
 * about the option.
 */
static int mov_fit_sample_table(MOVContext *c, AVStream *st)
{
    MOVStreamContext *sc = st->priv_data;
    const FFStream *const sti = cffstream(st);
    MOVBestFit fit = {
        .samples    = mov_fit_packet_samples(c, st),
        .rate       = st->codecpar->sample_rate,
        .time_scale = sc->time_scale,
    };
    int64_t end_ticks, end;

    // A full parser re-times the packets it splits or merges. The sample
    // rate may come from a sample description the packets do not use. A
    // single duration of 1 selects the chunk demuxing of mov_build_index().
    if (fit.samples <= 0 || !sc->stts_count || sc->ctts_count || sc->iamf ||
        sc->stsd_count != 1 || sc->tts_count ||
        sti->need_parsing == AVSTREAM_PARSE_FULL ||
        sti->need_parsing == AVSTREAM_PARSE_FULL_RAW ||
        (sc->stts_count == 1 && sc->stts_data[0].duration == 1))
        return 0;

    fit.min_ticks = av_rescale_rnd(fit.samples, fit.time_scale, fit.rate,
                                   AV_ROUND_UP) - 1;
    fit.max_ticks = av_rescale_rnd(fit.samples, fit.time_scale, fit.rate,
                                   AV_ROUND_DOWN) + 1;

    fit.point = av_calloc(sc->stts_count + 1LL, sizeof(*fit.point));
    if (!fit.point)
        return AVERROR(ENOMEM);
    if (mov_fit_points(sc, &fit) < 0)
        goto end;

    for (unsigned i = 0; i < sc->elst_count; i++)
        mov_fit_edit(c, sc, &fit, &sc->elst_data[i]);
    for (unsigned i = 0; i < sc->stts_count; i++)
        if (sc->stts_data[i].count)
            sc->stts_data[i].duration = (fit.point[i + 1].samples -
                                         fit.point[i].samples) /
                                        sc->stts_data[i].count;
        else
            sc->stts_data[i].duration = av_rescale(sc->stts_data[i].duration,
                                                   fit.rate, fit.time_scale);

    end_ticks = fit.point[sc->stts_count].ticks;
    end       = fit.point[sc->stts_count].samples;
    if (sc->duration_for_fps == end_ticks)
        sc->duration_for_fps = end;
    st->duration = end;
    sc->track_end = end;
    sc->stored_time_scale = sc->time_scale;
    sc->time_scale = fit.rate;
end:
    av_free(fit.point);
    return 0;
}

static int mov_read_trak(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    int ret;

    st = avformat_new_stream(c->fc, NULL);
    if (!st) return AVERROR(ENOMEM);
    st->id = -1;
    sc = av_mallocz(sizeof(MOVStreamContext));
    if (!sc) return AVERROR(ENOMEM);

    st->priv_data = sc;
    st->codecpar->codec_type = AVMEDIA_TYPE_DATA;
    sc->ffindex = st->index;
    sc->last_edit_dts = sc->last_shown_dts = AV_NOPTS_VALUE;
    c->trak_index = st->index;
    sc->refcount = 1;

    if ((ret = mov_read_default(c, pb, atom)) < 0)
        return ret;

    c->trak_index = -1;

    // Here stsc refers to a chunk not described in stco. This is technically invalid,
    // but we can overlook it (clearing stsc) whenever stts_count == 0 (indicating no samples).
    if (!sc->chunk_count && !sc->stts_count && sc->stsc_count &&
        !sc->stsc_fragment_count) {
        sc->stsc_count = 0;
        av_freep(&sc->stsc_data);
    }

    ret = sanity_checks(c->fc, sc, st->index);
    if (ret)
        return ret > 1 ? AVERROR_INVALIDDATA : 0;

    fix_timescale(c, sc);

    if (c->best_fit_ts) {
        ret = mov_fit_sample_table(c, st);
        if (ret < 0)
            return ret;
    }

    avpriv_set_pts_info(st, 64, 1, sc->time_scale);

    sc->media_duration = st->duration;
    ret = mov_build_index(c, st);
    if (ret < 0)
        return ret;
    sc->stbl_index_entries = ffstream(st)->nb_index_entries;
    /*
     * Fragment samples are appended later by mov_read_trun() and are not
     * covered by this non-fragmented track update.
     */
    mov_update_sample_durations(c, st);

#if CONFIG_IAMFDEC
    if (sc->iamf) {
        ret = mov_update_iamf_streams(c, st);
        if (ret < 0)
            return ret;
    }
#endif

    if (sc->dref_id-1 < sc->drefs_count && sc->drefs[sc->dref_id-1].path) {
        MOVDref *dref = &sc->drefs[sc->dref_id - 1];
        if (c->enable_drefs) {
            if (mov_open_dref(c, &sc->pb, c->fc->url, dref) < 0)
                av_log(c->fc, AV_LOG_ERROR,
                       "stream %d, error opening alias: path='%s', dir='%s', "
                       "filename='%s', volume='%s', nlvl_from=%d, nlvl_to=%d\n",
                       st->index, dref->path, dref->dir, dref->filename,
                       dref->volume, dref->nlvl_from, dref->nlvl_to);
        } else {
            av_log(c->fc, AV_LOG_WARNING,
                   "Skipped opening external track: "
                   "stream %d, alias: path='%s', dir='%s', "
                   "filename='%s', volume='%s', nlvl_from=%d, nlvl_to=%d."
                   "Set enable_drefs to allow this.\n",
                   st->index, dref->path, dref->dir, dref->filename,
                   dref->volume, dref->nlvl_from, dref->nlvl_to);
        }
    } else {
        sc->pb = c->fc->pb;
        sc->pb_is_copied = 1;
    }

    if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
        int stts_constant = sc->stts_count && sc->tts_count;
        if (sc->h_spacing && sc->v_spacing)
            av_reduce(&st->sample_aspect_ratio.num, &st->sample_aspect_ratio.den,
                      sc->h_spacing, sc->v_spacing, INT_MAX);
        if (!st->sample_aspect_ratio.num && st->codecpar->width && st->codecpar->height &&
            sc->height && sc->width &&
            (st->codecpar->width != sc->width || st->codecpar->height != sc->height)) {
            av_reduce(&st->sample_aspect_ratio.num, &st->sample_aspect_ratio.den,
                      (int64_t)st->codecpar->height * sc->width,
                      (int64_t)st->codecpar->width  * sc->height, INT_MAX);
        }

#if FF_API_R_FRAME_RATE
        for (unsigned int i = 1; sc->stts_count && i + 1 < sc->tts_count; i++) {
            if (sc->tts_data[i].duration == sc->tts_data[0].duration)
                continue;
            stts_constant = 0;
        }
        if (stts_constant)
            av_reduce(&st->r_frame_rate.num, &st->r_frame_rate.den,
                      sc->time_scale, sc->tts_data[0].duration, INT_MAX);
#endif
    }

#if CONFIG_H261_DECODER || CONFIG_H263_DECODER || CONFIG_MPEG4_DECODER
    switch (st->codecpar->codec_id) {
#if CONFIG_H261_DECODER
    case AV_CODEC_ID_H261:
#endif
#if CONFIG_H263_DECODER
    case AV_CODEC_ID_H263:
#endif
#if CONFIG_MPEG4_DECODER
    case AV_CODEC_ID_MPEG4:
#endif
        st->codecpar->width = 0; /* let decoder init width/height */
        st->codecpar->height= 0;
        break;
    }
#endif

    // If the duration of the mp3 packets is not constant, then they could need a parser
    if (st->codecpar->codec_id == AV_CODEC_ID_MP3
        && sc->time_scale == st->codecpar->sample_rate) {
        int stts_constant = 1;
        for (int i = 1; sc->stts_count && i < sc->tts_count; i++) {
            if (sc->tts_data[i].duration == sc->tts_data[0].duration)
                continue;
            stts_constant = 0;
        }
        if (!stts_constant)
            ffstream(st)->need_parsing = AVSTREAM_PARSE_FULL;
    }
    /* Do not need those anymore. */
    av_freep(&sc->chunk_offsets);
    av_freep(&sc->sample_sizes);
    av_freep(&sc->keyframes);
    av_freep(&sc->stps_data);
    av_freep(&sc->rap_group);
    av_freep(&sc->sync_group);
    av_freep(&sc->sgpd_sync);

    return 0;
}

static int mov_read_ilst(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int ret;
    c->itunes_metadata = 1;
    ret = mov_read_default(c, pb, atom);
    c->itunes_metadata = 0;
    return ret;
}

static int mov_read_keys(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    uint32_t count;
    uint32_t i;

    if (atom.size < 8)
        return 0;

    avio_skip(pb, 4);
    count = avio_rb32(pb);
    atom.size -= 8;
    if (count > atom.size / 8 || count >= UINT_MAX / sizeof(*c->meta_keys)) {
        av_log(c->fc, AV_LOG_ERROR,
               "The 'keys' atom with the invalid key count: %"PRIu32"\n", count);
        return AVERROR_INVALIDDATA;
    }

    c->meta_keys = av_malloc_array(count + 1, sizeof(*c->meta_keys));
    if (!c->meta_keys)
        return AVERROR(ENOMEM);

    c->meta_keys[0] = NULL;
    c->meta_keys_count = 1;
    for (i = 1; i <= count; ++i) {
        uint32_t key_size = avio_rb32(pb);
        uint32_t type = avio_rl32(pb);
        c->meta_keys[i] = NULL;
        c->meta_keys_count = i + 1;
        if (key_size < 8 || key_size > atom.size) {
            av_log(c->fc, AV_LOG_ERROR,
                   "The key# %"PRIu32" in meta has invalid size:"
                   "%"PRIu32"\n", i, key_size);
            return AVERROR_INVALIDDATA;
        }
        atom.size -= key_size;
        key_size -= 8;
        if (type != MKTAG('m','d','t','a')) {
            avio_skip(pb, key_size);
            continue;
        }
        c->meta_keys[i] = av_malloc(key_size + 1);
        if (!c->meta_keys[i])
            return AVERROR(ENOMEM);
        int ret = ffio_read_size(pb, c->meta_keys[i], key_size);
        if (ret < 0) {
            av_freep(&c->meta_keys[i]);
            return ret;
        }
        c->meta_keys[i][key_size] = 0;
    }

    return 0;
}

static void mov_free_meta_keys(MOVContext *c)
{
    if (c->meta_keys) {
        for (unsigned i = 1; i < c->meta_keys_count; i++)
            av_freep(&c->meta_keys[i]);
        av_freep(&c->meta_keys);
    }
    c->meta_keys_count = 0;
}

static int mov_read_custom(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int64_t end = av_sat_add64(avio_tell(pb), atom.size);
    uint8_t *key = NULL, *val = NULL, *mean = NULL;
    int i;
    int ret = 0;
    AVStream *st;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    for (i = 0; i < 3; i++) {
        uint8_t **p;
        uint32_t len, tag;

        if (end - avio_tell(pb) <= 12)
            break;

        len = avio_rb32(pb);
        tag = avio_rl32(pb);
        avio_skip(pb, 4); // flags

        if (len < 12 || len - 12 > end - avio_tell(pb))
            break;
        len -= 12;

        if (tag == MKTAG('m', 'e', 'a', 'n'))
            p = &mean;
        else if (tag == MKTAG('n', 'a', 'm', 'e'))
            p = &key;
        else if (tag == MKTAG('d', 'a', 't', 'a') && len > 4) {
            avio_skip(pb, 4);
            len -= 4;
            p = &val;
        } else
            break;

        if (*p)
            break;

        *p = av_malloc(len + 1);
        if (!*p) {
            ret = AVERROR(ENOMEM);
            break;
        }
        ret = ffio_read_size(pb, *p, len);
        if (ret < 0) {
            av_freep(p);
            break;
        }
        (*p)[len] = 0;
    }

    if (mean && key && val) {
        MOVStreamContext *sc = st->priv_data;
        AVCodecParameters *par = st->codecpar;

        if (sc->smpb_count && !av_strcasecmp(key, "iTunSMPB"))
            goto end;
        if (c->trak_index < 0 && par->sample_rate > 0 &&
            !strcmp(mean, "com.apple.iTunes") && !strcmp(key, "iTunSMPB")) {
            int64_t priming, remainder, samples;
            const AVRational sample_tb = { 1, par->sample_rate };
            // By default the counts are in the clock the sample table is stored with.
            AVRational tag_tb = sc->stored_time_scale ?
                (AVRational){ 1, sc->stored_time_scale } : st->time_base;
            if (ff_itunes_parse_smpb(val, &priming, &remainder, &samples) >= 0) {
                int64_t total = priming + samples + remainder;
                /* Fragments can add samples after the sample table. */
                int64_t coded = !c->trex_count && sc->stbl_index_entries == sc->sample_count ?
                                (int64_t)sc->sample_count * par->frame_size : 0;
                int64_t duration = av_rescale_q(st->duration, st->time_base, sample_tb);

                /* Counts of all coded samples, or of all HE-AAC core samples, are not in ticks. */
                if (total && (coded == total || coded == total * 2))
                    tag_tb = (AVRational){ coded / total, par->sample_rate };
                /* Use the first tag with a valid sample count. */
                sc->smpb_count = samples;
                sc->smpb_end = 0;
                ffstream(st)->first_discard_sample = ffstream(st)->last_discard_sample = 0;
                if (priming < 16384 && (priming || (!sc->elst_count && par->codec_id == AV_CODEC_ID_AAC)))
                    par->initial_padding = av_rescale_q(priming, tag_tb, sample_tb);
                remainder = av_rescale_q(remainder, tag_tb, sample_tb);
                samples   = av_rescale_q(samples, tag_tb, sample_tb);
                if (remainder > 0) {
                    /* Without an edit list, stts can already leave out padding. */
                    if (!sc->elst_count && coded) {
                        if (coded > remainder && coded > samples)
                            sc->smpb_end = coded - remainder;
                        sc->smpb_frame_size = par->frame_size;
                    } else if (duration > remainder && duration > samples) {
                        ffstream(st)->first_discard_sample = duration - remainder;
                        ffstream(st)->last_discard_sample = duration;
                    }
                }
                av_log(c->fc, AV_LOG_DEBUG, "Parsed iTunSMPB: priming %"PRId64", "
                       "remainder %"PRId64" samples %"PRId64"\n",
                       priming, remainder, samples);
            }
        }
        if (strcmp(mean, "com.apple.iTunes") == 0 &&
            strcmp(key, "DISCSUBTITLE") == 0) {
            av_dict_set(&c->fc->metadata, "disc_subtitle", val,
                        AV_DICT_DONT_STRDUP_VAL);
            val = NULL;
        }
        if (strcmp(key, "cdec") != 0) {
            av_dict_set(&c->fc->metadata, key, val,
                        AV_DICT_DONT_STRDUP_KEY | AV_DICT_DONT_STRDUP_VAL);
            key = val = NULL;
        }
    } else {
        av_log(c->fc, AV_LOG_VERBOSE,
               "Unhandled or malformed custom metadata of size %"PRId64"\n", atom.size);
    }

end:
    avio_seek(pb, end, SEEK_SET);
    av_freep(&key);
    av_freep(&val);
    av_freep(&mean);
    return ret;
}

static int heif_add_stream(MOVContext *c, HEIFItem *item)
{
    MOVStreamContext *sc;
    AVStream *st;

    st = avformat_new_stream(c->fc, NULL);
    if (!st)
        return AVERROR(ENOMEM);
    sc = av_mallocz(sizeof(MOVStreamContext));
    if (!sc)
        goto fail;

    item->st = st;
    st->id = item->item_id;
    st->priv_data = sc;
    st->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    st->codecpar->codec_id = mov_codec_id(st, item->type);
    sc->id = st->id;
    sc->ffindex = st->index;
    st->avg_frame_rate.num = st->avg_frame_rate.den = 1;
    st->time_base.num = st->time_base.den = 1;
    st->nb_frames = 1;
    sc->time_scale = 1;
    sc->pb = c->fc->pb;
    sc->pb_is_copied = 1;
    sc->refcount = 1;

    if (item->name)
        av_dict_set(&st->metadata, "title", item->name, 0);

    // Populate the necessary fields used by mov_build_index.
    sc->stsc_data = av_malloc_array(1, sizeof(*sc->stsc_data));
    if (!sc->stsc_data)
        goto fail;
    sc->stsc_count = 1;
    sc->stsc_data[0].first = 1;
    sc->stsc_data[0].count = 1;
    sc->stsc_data[0].id = 1;
    sc->chunk_offsets = av_malloc_array(1, sizeof(*sc->chunk_offsets));
    if (!sc->chunk_offsets)
        goto fail;
    sc->chunk_count = 1;
    sc->stts_data = av_malloc_array(1, sizeof(*sc->stts_data));
    if (!sc->stts_data)
        goto fail;
    sc->stts_count = 1;
    sc->stts_data[0].count = 1;
    // Not used for still images. But needed by mov_build_index.
    sc->stts_data[0].duration = 0;

    return 0;
fail:
    mov_free_stream_context(c->fc, st);
    ff_remove_stream(c->fc, st);
    item->st = NULL;

    return AVERROR(ENOMEM);
}

static int mov_read_meta(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    char **meta_keys = NULL;
    unsigned meta_keys_count = 0;
    int found_hdlr_mdta = 0;
    int ret = 0;

    FFSWAP(char **, c->meta_keys, meta_keys);
    FFSWAP(unsigned, c->meta_keys_count, meta_keys_count);
    FFSWAP(int, c->found_hdlr_mdta, found_hdlr_mdta);

    while (atom.size > 8) {
        uint32_t tag;
        if (avio_feof(pb)) {
            ret = AVERROR_EOF;
            break;
        }
        tag = avio_rl32(pb);
        atom.size -= 4;
        if (tag == MKTAG('h','d','l','r')) {
            avio_seek(pb, -8, SEEK_CUR);
            atom.size += 8;
            ret = mov_read_default(c, pb, atom);
            break;
        }
    }

    mov_free_meta_keys(c);
    FFSWAP(char **, c->meta_keys, meta_keys);
    FFSWAP(unsigned, c->meta_keys_count, meta_keys_count);
    FFSWAP(int, c->found_hdlr_mdta, found_hdlr_mdta);

    return ret;
}

// return 1 when matrix is identity, 0 otherwise
#define IS_MATRIX_IDENT(matrix)            \
    ( (matrix)[0][0] == (1 << 16) &&       \
      (matrix)[1][1] == (1 << 16) &&       \
      (matrix)[2][2] == (1 << 30) &&       \
     !(matrix)[0][1] && !(matrix)[0][2] && \
     !(matrix)[1][0] && !(matrix)[1][2] && \
     !(matrix)[2][0] && !(matrix)[2][1])

static int mov_read_tkhd(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int i, j, e;
    int width;
    int height;
    int display_matrix[3][3];
    int res_display_matrix[3][3] = { { 0 } };
    AVStream *st;
    MOVStreamContext *sc;
    int version;
    int flags;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    // Each stream (trak) should have exactly 1 tkhd. This catches bad files and
    // avoids corrupting AVStreams mapped to an earlier tkhd.
    if (st->id != -1)
        return AVERROR_INVALIDDATA;

    version = avio_r8(pb);
    flags = avio_rb24(pb);
    st->disposition |= (flags & MOV_TKHD_FLAG_ENABLED) ? AV_DISPOSITION_DEFAULT : 0;

    if (version == 1) {
        avio_rb64(pb);
        avio_rb64(pb);
    } else {
        avio_rb32(pb); /* creation time */
        avio_rb32(pb); /* modification time */
    }
    st->id = (int)avio_rb32(pb); /* track id (NOT 0 !)*/
    sc->id = st->id;
    avio_rb32(pb); /* reserved */

    /* highlevel (considering edits) duration in movie timebase */
    (version == 1) ? avio_rb64(pb) : avio_rb32(pb);
    avio_rb32(pb); /* reserved */
    avio_rb32(pb); /* reserved */

    avio_rb16(pb); /* layer */
    avio_rb16(pb); /* alternate group */
    avio_rb16(pb); /* volume */
    avio_rb16(pb); /* reserved */

    //read in the display matrix (outlined in ISO 14496-12, Section 6.2.2)
    // they're kept in fixed point format through all calculations
    // save u,v,z to store the whole matrix in the AV_PKT_DATA_DISPLAYMATRIX
    // side data, but the scale factor is not needed to calculate aspect ratio
    for (i = 0; i < 3; i++) {
        display_matrix[i][0] = avio_rb32(pb);   // 16.16 fixed point
        display_matrix[i][1] = avio_rb32(pb);   // 16.16 fixed point
        display_matrix[i][2] = avio_rb32(pb);   //  2.30 fixed point
    }

    width = avio_rb32(pb);       // 16.16 fixed point track width
    height = avio_rb32(pb);      // 16.16 fixed point track height
    sc->width = width >> 16;
    sc->height = height >> 16;

    // apply the moov display matrix (after the tkhd one)
    for (i = 0; i < 3; i++) {
        const int sh[3] = { 16, 16, 30 };
        for (j = 0; j < 3; j++) {
            for (e = 0; e < 3; e++) {
                res_display_matrix[i][j] +=
                    ((int64_t) display_matrix[i][e] *
                     c->movie_display_matrix[e][j]) >> sh[e];
            }
        }
    }

    // save the matrix when it is not the default identity
    if (!IS_MATRIX_IDENT(res_display_matrix)) {
        av_freep(&sc->display_matrix);
        sc->display_matrix = av_malloc(sizeof(int32_t) * 9);
        if (!sc->display_matrix)
            return AVERROR(ENOMEM);

        for (i = 0; i < 3; i++)
            for (j = 0; j < 3; j++)
                sc->display_matrix[i * 3 + j] = res_display_matrix[i][j];
    }

    // transform the display width/height according to the matrix
    // to keep the same scale, use [width height 1<<16]
    if (width && height && sc->display_matrix) {
        double disp_transform[2];

        for (i = 0; i < 2; i++)
            disp_transform[i] = hypot(sc->display_matrix[0 + i],
                                      sc->display_matrix[3 + i]);

        if (disp_transform[0] > 1       && disp_transform[1] > 1 &&
            disp_transform[0] < (1<<24) && disp_transform[1] < (1<<24) &&
            fabs((disp_transform[0] / disp_transform[1]) - 1.0) > 0.01)
            st->sample_aspect_ratio = av_d2q(
                disp_transform[0] / disp_transform[1],
                INT_MAX);
    }
    return 0;
}

static int mov_read_tfhd(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVFragment *frag = &c->fragment;
    MOVTrackExt *trex = NULL;
    int flags, track_id, i;
    MOVFragmentStreamInfo * frag_stream_info;

    avio_r8(pb); /* version */
    flags = avio_rb24(pb);

    track_id = avio_rb32(pb);
    if (!track_id)
        return AVERROR_INVALIDDATA;
    for (i = 0; i < c->trex_count; i++)
        if (c->trex_data[i].track_id == track_id) {
            trex = &c->trex_data[i];
            break;
        }
    if (!trex) {
        av_log(c->fc, AV_LOG_WARNING, "could not find corresponding trex (id %u)\n", track_id);
        return 0;
    }
    c->fragment.found_tfhd = 1;
    frag->track_id = track_id;
    set_frag_stream(&c->frag_index, track_id);

    frag->base_data_offset = flags & MOV_TFHD_BASE_DATA_OFFSET ?
                             avio_rb64(pb) : flags & MOV_TFHD_DEFAULT_BASE_IS_MOOF ?
                             frag->moof_offset : frag->implicit_offset;
    frag->stsd_id  = flags & MOV_TFHD_STSD_ID ? avio_rb32(pb) : trex->stsd_id;

    frag->duration = flags & MOV_TFHD_DEFAULT_DURATION ?
                     avio_rb32(pb) : trex->duration;
    frag->size     = flags & MOV_TFHD_DEFAULT_SIZE ?
                     avio_rb32(pb) : trex->size;
    frag->flags    = flags & MOV_TFHD_DEFAULT_FLAGS ?
                     avio_rb32(pb) : trex->flags;
    av_log(c->fc, AV_LOG_TRACE, "frag flags 0x%x\n", frag->flags);

    frag_stream_info = get_current_frag_stream_info(&c->frag_index);
    if (frag_stream_info) {
        frag_stream_info->next_trun_dts = AV_NOPTS_VALUE;
        frag_stream_info->stsd_id = frag->stsd_id;
    }
    return 0;
}

static int mov_read_chap(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    unsigned i, num;
    void *new_tracks;

    num = atom.size / 4;
    if (!(new_tracks = av_malloc_array(num, sizeof(int))))
        return AVERROR(ENOMEM);

    av_free(c->chapter_tracks);
    c->chapter_tracks = new_tracks;
    c->nb_chapter_tracks = num;

    for (i = 0; i < num && !pb->eof_reached; i++)
        c->chapter_tracks[i] = avio_rb32(pb);

    c->nb_chapter_tracks = i;

    return 0;
}

static int mov_read_trex(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVTrackExt *trex;
    int err;

    if ((uint64_t)c->trex_count+1 >= UINT_MAX / sizeof(*c->trex_data))
        return AVERROR_INVALIDDATA;
    if ((err = av_reallocp_array(&c->trex_data, c->trex_count + 1,
                                 sizeof(*c->trex_data))) < 0) {
        c->trex_count = 0;
        return err;
    }

    c->fc->duration = AV_NOPTS_VALUE; // the duration from mvhd is not representing the whole file when fragments are used.

    trex = &c->trex_data[c->trex_count++];
    avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */
    trex->track_id = avio_rb32(pb);
    trex->stsd_id  = avio_rb32(pb);
    trex->duration = avio_rb32(pb);
    trex->size     = avio_rb32(pb);
    trex->flags    = avio_rb32(pb);
    return 0;
}

/* Fragment headers and track references use the container track ID. */
static AVStream *mov_find_track(const AVFormatContext *s, uint32_t track_id)
{
    for (unsigned i = 0; i < s->nb_streams; i++) {
        const MOVStreamContext *sc = s->streams[i]->priv_data;
        if (sc->id == track_id)
            return s->streams[i];
    }
    return NULL;
}

static int mov_read_tfdt(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVFragment *frag = &c->fragment;
    AVStream *st = mov_find_track(c->fc, frag->track_id);
    MOVStreamContext *sc;
    int version;
    MOVFragmentStreamInfo * frag_stream_info;
    int64_t base_media_decode_time;

    if (!st) {
        av_log(c->fc, AV_LOG_WARNING, "could not find corresponding track id %u\n", frag->track_id);
        return 0;
    }
    sc = st->priv_data;
    if (sc->pseudo_stream_id + 1 != frag->stsd_id && sc->pseudo_stream_id != -1)
        return 0;
    version = avio_r8(pb);
    avio_rb24(pb); /* flags */
    if (version) {
        base_media_decode_time = avio_rb64(pb);
    } else {
        base_media_decode_time = avio_rb32(pb);
    }

    frag_stream_info = get_current_frag_stream_info(&c->frag_index);
    if (frag_stream_info)
        frag_stream_info->tfdt_dts = base_media_decode_time;
    sc->track_end = base_media_decode_time;

    return 0;
}

/**
 * Return the end time of the fragment of the track that precedes the current
 * one in the file, or AV_NOPTS_VALUE when it has not been read.
 */
static int64_t frag_prev_end(MOVFragmentIndex *frag_index, int track_id)
{
    for (int i = frag_index->current - 1; i >= 0 && frag_index->item[i].headers_read; i--) {
        MOVFragmentStreamInfo *info = get_frag_stream_info(frag_index, i, track_id);
        if (info && info->index_base >= 0)
            return info->next_trun_dts;
    }
    return AV_NOPTS_VALUE;
}

static int mov_read_trun(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVFragment *frag = &c->fragment;
    AVStream *st = NULL;
    FFStream *sti = NULL;
    MOVStreamContext *sc;
    MOVTimeToSample *tts_data;
    uint64_t offset;
    int64_t dts = AV_NOPTS_VALUE, pts = AV_NOPTS_VALUE, prev_end;
    int data_offset = 0;
    unsigned entries, first_sample_flags = frag->flags;
    int flags, distance, i, ret = 0;
    int64_t prev_dts = AV_NOPTS_VALUE, dts_origin;
    int next_frag_index = -1, index_entry_pos;
    size_t requested_size;
    AVIndexEntry *new_entries;
    MOVFragmentStreamInfo * frag_stream_info;

    if (!frag->found_tfhd) {
        av_log(c->fc, AV_LOG_ERROR, "trun track id unknown, no tfhd was found\n");
        return AVERROR_INVALIDDATA;
    }

    st = mov_find_track(c->fc, frag->track_id);
    if (!st) {
        av_log(c->fc, AV_LOG_WARNING, "could not find corresponding track id %u\n", frag->track_id);
        return 0;
    }
    sti = ffstream(st);
    sc = st->priv_data;
    if (sc->pseudo_stream_id+1 != frag->stsd_id && sc->pseudo_stream_id != -1)
        return 0;

    /* Later fragments can increase dts_shift but cannot move the first DTS. */
    dts_origin = sc->stbl_index_entries ? FFMIN(sti->index_entries[0].timestamp, 0) : 0;

    // Find the next frag_index index that has a valid index_entry for
    // the current track_id.
    //
    // A valid index_entry means the trun for the fragment was read
    // and it's samples are in index_entries at the given position.
    // New index entries will be inserted before the index_entry found.
    index_entry_pos = sti->nb_index_entries;
    for (i = c->frag_index.current + 1; i < c->frag_index.nb_items; i++) {
        frag_stream_info = get_frag_stream_info(&c->frag_index, i, frag->track_id);
        if (frag_stream_info && frag_stream_info->index_base >= 0) {
            next_frag_index = i;
            index_entry_pos = frag_stream_info->index_base;
            break;
        }
    }
    av_assert0(index_entry_pos <= sti->nb_index_entries);

    avio_r8(pb); /* version */
    flags = avio_rb24(pb);
    entries = avio_rb32(pb);
    av_log(c->fc, AV_LOG_TRACE, "flags 0x%x entries %u\n", flags, entries);

    /* Explicit zero sizes are bounded by the trun payload. Reject a zero
     * default size before allocating or updating the sample index. */
    if (entries && !frag->size && !(flags & MOV_TRUN_SAMPLE_SIZE))
        return AVERROR_INVALIDDATA;

    if ((uint64_t)entries+sc->tts_count >= UINT_MAX/sizeof(*sc->tts_data))
        return AVERROR_INVALIDDATA;
    if (flags & MOV_TRUN_DATA_OFFSET)        data_offset        = avio_rb32(pb);
    if (flags & MOV_TRUN_FIRST_SAMPLE_FLAGS) first_sample_flags = avio_rb32(pb);

    int entry_size =  !!(flags & MOV_TRUN_SAMPLE_DURATION) * 4
                    + !!(flags & MOV_TRUN_SAMPLE_SIZE)     * 4
                    + !!(flags & MOV_TRUN_SAMPLE_FLAGS)    * 4
                    + !!(flags & MOV_TRUN_SAMPLE_CTS)      * 4;
    int64_t sample_data_size = avio_size(sc->pb);
    int64_t max_entries = INT64_MAX;

    if (sample_data_size > 0)
        max_entries = sample_data_size - sti->nb_index_entries;
    if (entry_size) {
        int64_t size = sc->pb == pb ? sample_data_size : avio_size(pb);
        int64_t pos  = avio_tell(pb);
        int64_t left = atom.size - 8 - !!(flags & MOV_TRUN_DATA_OFFSET)        * 4
                                     - !!(flags & MOV_TRUN_FIRST_SAMPLE_FLAGS) * 4;

        if (pos >= 0 && size >= pos)
            left = FFMIN(left, size - pos);
        max_entries = FFMIN(max_entries, left / entry_size);
    }
    if (entries > max_entries) {
        av_log(c->fc, AV_LOG_ERROR, "trun sample count %u exceeds the %"PRId64" "
               "samples the input can hold\n", entries, max_entries);
        return AVERROR_INVALIDDATA;
    }

    frag_stream_info = get_current_frag_stream_info(&c->frag_index);
    if (frag_stream_info) {
        int has_tfdt = frag_stream_info->tfdt_dts != AV_NOPTS_VALUE;
        // The tfdt is the decode time of the fragment. The time of a tfra
        // entry is a presentation time, which is only needed to place the
        // fragments that have no tfdt.
        int use_tfra = frag_stream_info->first_tfra_pts != AV_NOPTS_VALUE &&
                       !(has_tfdt && c->use_tfdt);

        if (has_tfdt && c->use_mfra_for == FF_MOV_FLAG_MFRA_DTS &&
            frag_stream_info->first_tfra_pts != AV_NOPTS_VALUE)
            sc->tfra_uses_edit_offset = av_sat_add64(frag_stream_info->first_tfra_pts, sc->time_offset) ==
                                        frag_stream_info->tfdt_dts;

        if (frag_stream_info->next_trun_dts != AV_NOPTS_VALUE) {
            dts = frag_stream_info->next_trun_dts;
        } else if (use_tfra && c->use_mfra_for == FF_MOV_FLAG_MFRA_PTS) {
            pts = frag_stream_info->first_tfra_pts;
            av_log(c->fc, AV_LOG_DEBUG, "found mfra time %"PRId64
                    ", using it for pts\n", pts);
        } else if (use_tfra && c->use_mfra_for == FF_MOV_FLAG_MFRA_DTS) {
            dts = frag_stream_info->first_tfra_pts;
            if (has_tfdt && sc->tfra_uses_edit_offset)
                dts = frag_stream_info->tfdt_dts;
            av_log(c->fc, AV_LOG_DEBUG, "found mfra time %"PRId64
                    ", using it for dts\n", dts);
        } else {
            int has_sidx = frag_stream_info->sidx_pts != AV_NOPTS_VALUE;
            int fallback_tfdt = !c->use_tfdt && !has_sidx && has_tfdt;
            int fallback_sidx =  c->use_tfdt && !has_tfdt && has_sidx;

            if (fallback_sidx) {
                av_log(c->fc, AV_LOG_DEBUG, "use_tfdt set but no tfdt found, using sidx instead\n");
            }
            if (fallback_tfdt) {
                av_log(c->fc, AV_LOG_DEBUG, "use_tfdt not set but no sidx found, using tfdt instead\n");
            }

            if (has_tfdt && c->use_tfdt || fallback_tfdt) {
                dts = frag_stream_info->tfdt_dts;
                av_log(c->fc, AV_LOG_DEBUG, "found tfdt time %"PRId64
                        ", using it for dts\n", dts);
            } else if (has_sidx && !c->use_tfdt || fallback_sidx) {
                // FIXME: sidx earliest_presentation_time is *PTS*, s.b.
                // pts = frag_stream_info->sidx_pts;
                dts = av_sat_add64(frag_stream_info->sidx_pts, sc->time_offset);
                av_log(c->fc, AV_LOG_DEBUG, "found sidx time %"PRId64
                        ", using it for dts\n", frag_stream_info->sidx_pts);
            } else if (frag_stream_info->index_base < 0 &&
                       (prev_end = frag_prev_end(&c->frag_index, frag->track_id)) != AV_NOPTS_VALUE) {
                // The first run of the track in this moof follows the
                // fragment before it in the file, which may not be the last
                // one read.
                dts = prev_end;
                av_log(c->fc, AV_LOG_DEBUG, "found previous fragment end time %"PRId64
                        ", using it for dts\n", dts);
            }
        }
        if (dts != AV_NOPTS_VALUE)
            dts = av_sat_add64(dts, dts_origin);
    }
    if (dts == AV_NOPTS_VALUE && pts == AV_NOPTS_VALUE) {
        const MOVTimeToSample *previous = mov_sample_timing(sc, index_entry_pos - 1);

        dts = av_sat_add64(sc->track_end, dts_origin);
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && c->found_moov && previous) {
            /* The last stbl sample may now carry a presentation duration. */
            if (index_entry_pos == sc->stbl_index_entries)
                dts = sc->stbl_end;
            else if (previous->duration)
                dts = av_sat_add64(sti->index_entries[index_entry_pos - 1].timestamp, previous->duration);
        }
        av_log(c->fc, AV_LOG_DEBUG, "using track continuation time %"PRId64" for dts\n", dts);
    }
    offset   = frag->base_data_offset + data_offset;
    distance = 0;
    av_log(c->fc, AV_LOG_TRACE, "first sample flags 0x%x\n", first_sample_flags);

    // realloc space for new index entries
    if ((uint64_t)sti->nb_index_entries + entries >= UINT_MAX / sizeof(AVIndexEntry)) {
        entries = UINT_MAX / sizeof(AVIndexEntry) - sti->nb_index_entries;
        av_log(c->fc, AV_LOG_ERROR, "Failed to add index entry\n");
    }
    if (entries == 0)
        return 0;

    int add_stsc_run = sc->stsd_count > 1 && sc->pseudo_stream_id < 0;
    unsigned int stsc_count = sc->stsc_count + sc->stsc_fragment_count;
    if (add_stsc_run) {
        MOVStsc *stsc = av_fast_realloc(sc->stsc_data, &sc->stsc_allocated_size,
                                        (stsc_count + 1) * sizeof(*stsc));
        if (!stsc)
            return AVERROR(ENOMEM);
        sc->stsc_data = stsc;
    }

    requested_size = (sti->nb_index_entries + entries) * sizeof(AVIndexEntry);
    new_entries = av_fast_realloc(sti->index_entries,
                                  &sti->index_entries_allocated_size,
                                  requested_size);
    if (!new_entries)
        return AVERROR(ENOMEM);
    sti->index_entries= new_entries;

    requested_size = (sti->nb_index_entries + entries) * sizeof(*sc->tts_data);
    tts_data = av_fast_realloc(sc->tts_data, &sc->tts_allocated_size,
                                requested_size);
    if (!tts_data)
        return AVERROR(ENOMEM);
    sc->tts_data = tts_data;

    if (sc->cenc.default_encrypted_sample) {
        MOVFragmentStreamInfo **sample_frags =
            av_fast_realloc(sc->cenc.sample_frags, &sc->cenc.sample_frags_allocated_size,
                            (sti->nb_index_entries + entries) * sizeof(*sample_frags));
        if (!sample_frags)
            return AVERROR(ENOMEM);
        sc->cenc.sample_frags = sample_frags;
    }

    // In case there were samples without time to sample entries, ensure they get
    // zero valued entries. This ensures clips which mix boxes with and
    // without time to sample entries don't pickup uninitialized data.
    if (sc->tts_count < sti->nb_index_entries)
        memset(sc->tts_data + sc->tts_count, 0,
               sizeof(*sc->tts_data) * (sti->nb_index_entries - sc->tts_count));
    if (sc->cenc.sample_frags && sc->cenc.sample_frags_count < sti->nb_index_entries)
        memset(sc->cenc.sample_frags + sc->cenc.sample_frags_count, 0,
               sizeof(*sc->cenc.sample_frags) *
               (sti->nb_index_entries - sc->cenc.sample_frags_count));

    if (index_entry_pos < sti->nb_index_entries) {
        // Make hole in index_entries and tts_data for new samples
        memmove(sti->index_entries + index_entry_pos + entries,
                sti->index_entries + index_entry_pos,
                sizeof(*sti->index_entries) *
                (sti->nb_index_entries - index_entry_pos));
        memmove(sc->tts_data + index_entry_pos + entries,
                sc->tts_data + index_entry_pos,
                sizeof(*sc->tts_data) * (sti->nb_index_entries - index_entry_pos));
        if (sc->cenc.sample_frags)
            memmove(sc->cenc.sample_frags + index_entry_pos + entries,
                    sc->cenc.sample_frags + index_entry_pos,
                    sizeof(*sc->cenc.sample_frags) *
                    (sti->nb_index_entries - index_entry_pos));
        /* Preserve a pending seek. Otherwise samples inserted at the
         * cursor are the next ones to read. */
        if (index_entry_pos < sc->current.index ||
            (index_entry_pos == sc->current.index && sc->seek_pending))
            sc->current.index += entries;
        if (sc->index_tail && index_entry_pos < sc->index_tail->start)
            sc->elst_samples = -1;
    }

    sti->nb_index_entries += entries;
    sc->tts_count = sti->nb_index_entries;
    sc->stts_count = sti->nb_index_entries;
    if (sc->cenc.sample_frags) {
        memset(sc->cenc.sample_frags + index_entry_pos, 0,
               sizeof(*sc->cenc.sample_frags) * entries);
        sc->cenc.sample_frags_count = sti->nb_index_entries;
    }
    if (flags & MOV_TRUN_SAMPLE_CTS)
        sc->ctts_count = sti->nb_index_entries;

    if (frag_stream_info && frag_stream_info->index_base < 0)
        frag_stream_info->index_base = index_entry_pos;

    if (index_entry_pos > 0)
        prev_dts = sti->index_entries[index_entry_pos-1].timestamp;

    for (i = 0; i < entries && !pb->eof_reached; i++) {
        unsigned sample_size = frag->size;
        int sample_flags = i ? frag->flags : first_sample_flags;
        unsigned sample_duration = frag->duration;
        unsigned ctts_duration = 0;
        int keyframe = 0;
        int index_entry_flags = 0;

        if (flags & MOV_TRUN_SAMPLE_DURATION) sample_duration = avio_rb32(pb);
        if (flags & MOV_TRUN_SAMPLE_SIZE)     sample_size     = avio_rb32(pb);
        if (flags & MOV_TRUN_SAMPLE_FLAGS)    sample_flags    = avio_rb32(pb);
        if (flags & MOV_TRUN_SAMPLE_CTS)      ctts_duration   = avio_rb32(pb);

        if (sample_duration > c->max_stts_delta) {
            av_log(c->fc, AV_LOG_WARNING,
                   "Too large sample duration %u in trun entry %u in st:%d. Clipping to 1.\n",
                   sample_duration, i, st->index);
            sample_duration = 1;
        }

        mov_update_dts_shift(sc, ctts_duration, c->fc);
        if (pts != AV_NOPTS_VALUE) {
            dts = av_sat_add64(av_sat_sub64(av_sat_add64(pts, sc->time_offset), (int)ctts_duration),
                               dts_origin);
            av_log(c->fc, AV_LOG_DEBUG,
                   "pts %"PRId64" calculated dts %"PRId64
                   " sc->dts_shift %d ctts.duration %d"
                   " sc->time_offset %"PRId64
                   " flags & MOV_TRUN_SAMPLE_CTS %d\n",
                   pts, dts,
                   sc->dts_shift, ctts_duration,
                   sc->time_offset, flags & MOV_TRUN_SAMPLE_CTS);
            pts = AV_NOPTS_VALUE;
        }

        if (av_sat_add64(dts, sample_duration) != dts + (uint64_t)sample_duration) {
            ret = AVERROR_INVALIDDATA;
            break;
        }

        keyframe =
                !(sample_flags & (MOV_FRAG_SAMPLE_FLAG_IS_NON_SYNC |
                                  MOV_FRAG_SAMPLE_FLAG_DEPENDS_YES));
        if (keyframe) {
            distance = 0;
            index_entry_flags |= AVINDEX_KEYFRAME;
        }
        sc->has_nonkey |= !keyframe;
        // Fragments can overlap in time.  Discard overlapping frames after
        // decoding.
        if (prev_dts >= dts)
            index_entry_flags |= AVINDEX_DISCARD_FRAME;

        sti->index_entries[index_entry_pos].pos   = offset;
        sti->index_entries[index_entry_pos].timestamp = dts;
        sti->index_entries[index_entry_pos].size  = sample_size;
        sti->index_entries[index_entry_pos].min_distance = distance;
        sti->index_entries[index_entry_pos].flags = index_entry_flags;

        sc->tts_data[index_entry_pos] = (MOVTimeToSample){ .present = 1, .run_start = !i,
                                                           .duration = sample_duration,
                                                           .offset = ctts_duration };
        if (sc->cenc.sample_frags)
            sc->cenc.sample_frags[index_entry_pos] = frag_stream_info;
        index_entry_pos++;

        av_log(c->fc, AV_LOG_TRACE, "AVIndex stream %d, sample %d, offset %"PRIx64", dts %"PRId64", "
                "size %u, distance %d, keyframe %d\n", st->index,
                index_entry_pos, offset, dts, sample_size, distance, keyframe);
        distance++;
        dts += sample_duration;
        offset += sample_size;
        sc->data_size += sample_size;

        if (sample_duration <= INT64_MAX - sc->duration_for_fps &&
            1 <= INT_MAX - sc->nb_frames_for_fps
        ) {
            sc->duration_for_fps += sample_duration;
            sc->nb_frames_for_fps ++;
        }
    }
    dts = av_sat_sub64(dts, dts_origin);
    if (!ret && frag_stream_info)
        frag_stream_info->next_trun_dts = dts;
    if (i < entries) {
        // Remove the unused reservation and retain any later indexed samples.
        // This covers both a short read and a rejected sample.
        int gap = entries - i;
        memmove(sti->index_entries + index_entry_pos,
                sti->index_entries + index_entry_pos + gap,
                sizeof(*sti->index_entries) *
                (sti->nb_index_entries - (index_entry_pos + gap)));
        memmove(sc->tts_data + index_entry_pos,
                sc->tts_data + index_entry_pos + gap,
                sizeof(*sc->tts_data) *
                (sc->tts_count - (index_entry_pos + gap)));
        if (sc->cenc.sample_frags)
            memmove(sc->cenc.sample_frags + index_entry_pos,
                    sc->cenc.sample_frags + index_entry_pos + gap,
                    sizeof(*sc->cenc.sample_frags) *
                    (sti->nb_index_entries - (index_entry_pos + gap)));

        sti->nb_index_entries -= gap;
        sc->tts_count -= gap;
        sc->stts_count -= gap;
        if (flags & MOV_TRUN_SAMPLE_CTS)
            sc->ctts_count -= gap;
        if (sc->cenc.sample_frags)
            sc->cenc.sample_frags_count -= gap;
        if (index_entry_pos < sc->current.index)
            sc->current.index -= gap;
        entries = i;
    }

    if (add_stsc_run && entries) {
        int first = index_entry_pos - entries;
        MOVStsc *stsc = sc->stsc_data;

        /* Keep fragment runs in coded sample order after the initial stsc runs. */
        for (i = stsc_count; i > sc->stsc_count && stsc[i - 1].index >= first; i--) {
            stsc[i] = stsc[i - 1];
            stsc[i].index += entries;
        }
        stsc[i] = (MOVStsc){ .index = first, .id = frag->stsd_id };
        sc->stsc_fragment_count++;
    }

    // The end of this new fragment may overlap in time with the start
    // of the next fragment in index_entries. Mark the samples in the next
    // fragment that overlap with AVINDEX_DISCARD_FRAME
    prev_dts = AV_NOPTS_VALUE;
    if (index_entry_pos > 0)
        prev_dts = sti->index_entries[index_entry_pos-1].timestamp;
    for (int i = index_entry_pos; i < sti->nb_index_entries; i++) {
        if (prev_dts < sti->index_entries[i].timestamp)
            break;
        sti->index_entries[i].flags |= AVINDEX_DISCARD_FRAME;
    }

    // If a hole was created to insert the new index_entries into,
    // the index_entry recorded for all subsequent moof must
    // be incremented by the number of entries inserted.
    fix_frag_index_entries(&c->frag_index, next_frag_index,
                           frag->track_id, entries);

    if (ret < 0)
        return ret;

    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_WARNING, "reached eof, corrupted TRUN atom\n");
        return AVERROR_EOF;
    }

    frag->implicit_offset = offset;

    sc->track_end = dts;
    sc->media_duration = FFMAX(sc->media_duration, dts);
    /* A kept edit list maps the samples again, from the coded end. */
    if (!sc->index_ranges || (sc->elst_data && sc->elst_samples != INT_MAX)) {
        st->duration = FFMAX(st->duration, dts);
    } else if (sc->open_edit) {
        /* The last edit presents these samples, up to its authored end. */
        const MOVIndexRange *edit = sc->open_edit;
        int64_t end = mov_fragment_presentation_end(sc, sti, index_entry_pos - entries, index_entry_pos, INT64_MIN);

        end = FFMIN(end, mov_edit_end(sc, edit));
        end = av_sat_add64(edit->presentation_start, av_sat_sub64(end, edit->media_start));
        st->duration = FFMAX(st->duration, end);
    }

    return 0;
}

static int mov_read_sidx(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int64_t stream_size = avio_size(pb);
    int64_t offset = av_sat_add64(avio_tell(pb), atom.size), pts, timestamp;
    uint8_t version, is_complete;
    int64_t offadd;
    unsigned i, j, track_id, item_count;
    AVStream *st = NULL;
    AVStream *ref_st = NULL;
    MOVStreamContext *sc, *ref_sc = NULL;
    AVRational timescale;

    version = avio_r8(pb);
    if (version > 1) {
        avpriv_request_sample(c->fc, "sidx version %u", version);
        return 0;
    }

    avio_rb24(pb); // flags

    track_id = avio_rb32(pb); // Reference ID
    st = mov_find_track(c->fc, track_id);
    if (!st) {
        av_log(c->fc, AV_LOG_WARNING, "could not find corresponding track id %d\n", track_id);
        return 0;
    }

    sc = st->priv_data;

    timescale = av_make_q(1, avio_rb32(pb));

    if (timescale.den <= 0) {
        av_log(c->fc, AV_LOG_ERROR, "Invalid sidx timescale 1/%d\n", timescale.den);
        return AVERROR_INVALIDDATA;
    }

    if (version == 0) {
        pts = avio_rb32(pb);
        offadd= avio_rb32(pb);
    } else {
        pts = avio_rb64(pb);
        offadd= avio_rb64(pb);
    }
    if (av_sat_add64(offset, offadd) != offset + (uint64_t)offadd)
        return AVERROR_INVALIDDATA;

    offset += (uint64_t)offadd;

    avio_rb16(pb); // reserved

    item_count = avio_rb16(pb);
    if (item_count == 0)
        return AVERROR_INVALIDDATA;

    if (!sc->first_frag_offset || offset < sc->first_frag_offset)
        sc->first_frag_offset = offset;

    for (i = 0; i < item_count; i++) {
        int index;
        MOVFragmentStreamInfo * frag_stream_info;
        uint32_t size = avio_rb32(pb);
        uint32_t duration = avio_rb32(pb);
        if (size & 0x80000000) {
            avpriv_request_sample(c->fc, "sidx reference_type 1");
            return AVERROR_PATCHWELCOME;
        }
        avio_rb32(pb); // sap_flags
        timestamp = av_rescale_q(pts, timescale, st->time_base);

        index = update_frag_index(c, offset);
        frag_stream_info = get_frag_stream_info(&c->frag_index, index, track_id);
        if (frag_stream_info)
            frag_stream_info->sidx_pts = timestamp;

        if (av_sat_add64(offset, size) != offset + (uint64_t)size ||
            av_sat_add64(pts, duration) != pts + (uint64_t)duration
        )
            return AVERROR_INVALIDDATA;
        offset += size;
        pts += duration;
    }

    st->duration = sc->track_end = av_rescale_q(pts, timescale, st->time_base);
    sc->sidx_end = FFMAX(sc->sidx_end, st->duration);

    sc->has_sidx = 1;

    // See if the remaining bytes are just an mfra which we can ignore.
    is_complete = offset == stream_size;
    if (!is_complete && (pb->seekable & AVIO_SEEKABLE_NORMAL) && stream_size > 0 ) {
        int64_t ret;
        int64_t original_pos = avio_tell(pb);
        if (!c->have_read_mfra_size) {
            if ((ret = avio_seek(pb, stream_size - 4, SEEK_SET)) < 0)
                return ret;
            c->mfra_size = avio_rb32(pb);
            c->have_read_mfra_size = 1;
            if ((ret = avio_seek(pb, original_pos, SEEK_SET)) < 0)
                return ret;
        }
        if (offset == stream_size - c->mfra_size)
            is_complete = 1;
    }

    if (is_complete) {
        // Find first entry in fragment index that came from an sidx.
        // This will pretty much always be the first entry.
        for (i = 0; i < c->frag_index.nb_items; i++) {
            MOVFragmentIndexItem * item = &c->frag_index.item[i];
            for (j = 0; ref_st == NULL && j < item->nb_stream_info; j++) {
                MOVFragmentStreamInfo * si;
                si = &item->stream_info[j];
                if (si->sidx_pts != AV_NOPTS_VALUE) {
                    ref_st = c->fc->streams[j];
                    ref_sc = ref_st->priv_data;
                    break;
                }
            }
        }
        if (ref_st) for (i = 0; i < c->fc->nb_streams; i++) {
            st = c->fc->streams[i];
            sc = st->priv_data;
            if (!sc->has_sidx) {
                st->duration = sc->track_end = av_rescale(ref_st->duration, sc->time_scale, ref_sc->time_scale);
                sc->media_duration = FFMAX(sc->media_duration, st->duration);
            }
        }

        if (offadd == 0)
            c->frag_index.complete = 1;
    }

    return 0;
}

/* this atom should be null (from specs), but some buggy files put the 'moov' atom inside it... */
/* like the files created with Adobe Premiere 5.0, for samples see */
/* http://graphics.tudelft.nl/~wouter/publications/soundtests/ */
static int mov_read_wide(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int err;

    if (atom.size < 8)
        return 0; /* continue */
    if (avio_rb32(pb) != 0) { /* 0 sized mdat atom... use the 'wide' atom size */
        avio_skip(pb, atom.size - 4);
        return 0;
    }
    atom.type = avio_rl32(pb);
    atom.size -= 8;
    if (atom.type != MKTAG('m','d','a','t')) {
        avio_skip(pb, atom.size);
        return 0;
    }
    err = mov_read_mdat(c, pb, atom);
    return err;
}

static int mov_read_cmov(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
#if CONFIG_ZLIB
    FFIOContext ctx;
    uint8_t *cmov_data;
    uint8_t *moov_data; /* uncompressed data */
    long cmov_len, moov_len;
    int ret = -1;

    avio_rb32(pb); /* dcom atom */
    if (avio_rl32(pb) != MKTAG('d','c','o','m'))
        return AVERROR_INVALIDDATA;
    if (avio_rl32(pb) != MKTAG('z','l','i','b')) {
        av_log(c->fc, AV_LOG_ERROR, "unknown compression for cmov atom !\n");
        return AVERROR_INVALIDDATA;
    }
    avio_rb32(pb); /* cmvd atom */
    if (avio_rl32(pb) != MKTAG('c','m','v','d'))
        return AVERROR_INVALIDDATA;
    moov_len = avio_rb32(pb); /* uncompressed size */
    cmov_len = atom.size - 6 * 4;

    cmov_data = av_malloc(cmov_len);
    if (!cmov_data)
        return AVERROR(ENOMEM);
    moov_data = av_malloc(moov_len);
    if (!moov_data) {
        av_free(cmov_data);
        return AVERROR(ENOMEM);
    }
    ret = ffio_read_size(pb, cmov_data, cmov_len);
    if (ret < 0)
        goto free_and_return;

    ret = AVERROR_INVALIDDATA;
    if (uncompress (moov_data, (uLongf *) &moov_len, (const Bytef *)cmov_data, cmov_len) != Z_OK)
        goto free_and_return;
    ffio_init_read_context(&ctx, moov_data, moov_len);
    ctx.pub.seekable = AVIO_SEEKABLE_NORMAL;
    atom.type = MKTAG('m','o','o','v');
    atom.size = moov_len;
    ret = mov_read_moov_children(c, &ctx.pub, atom);
free_and_return:
    av_free(moov_data);
    av_free(cmov_data);
    return ret;
#else
    av_log(c->fc, AV_LOG_ERROR, "this file requires zlib support compiled in\n");
    return AVERROR(ENOSYS);
#endif
}

static int mov_read_traf(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int ret;
    c->fragment.found_tfhd = 0;
    ret = mov_read_default(c, pb, atom);
    c->fragment.track_id = 0;
    return ret;
}

/* edit list atom */
static int mov_read_elst(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVStreamContext *sc;
    MOVElst *elst;
    int i, edit_count, version, ret = 0;
    int64_t elst_entry_size;

    if (c->fc->nb_streams < 1 || c->ignore_editlist)
        return 0;
    version = avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */
    edit_count = avio_rb32(pb); /* entries */
    atom.size -= 8;

    elst_entry_size = version == 1 ? 20 : 12;
    if (atom.size != edit_count * elst_entry_size) {
        if (c->fc->strict_std_compliance >= FF_COMPLIANCE_STRICT) {
            av_log(c->fc, AV_LOG_ERROR, "Invalid edit list entry_count: %d for elst atom of size: %"PRId64" bytes.\n",
                   edit_count, atom.size + 8);
            return AVERROR_INVALIDDATA;
        } else {
            edit_count = atom.size / elst_entry_size;
            if (edit_count * elst_entry_size != atom.size) {
                av_log(c->fc, AV_LOG_WARNING, "ELST atom of %"PRId64" bytes, bigger than %d entries.\n", atom.size, edit_count);
            }
        }
    }

    if (edit_count <= 0)
        return edit_count < 0 ? AVERROR_INVALIDDATA : 0;
    if (c->trak_index < 0) {
        /* A QuickTime fragment carries the complete edit list for the
         * track named by its fragment header. */
        AVStream *st = c->isom || !c->fragment.track_id ? NULL :
                       mov_find_track(c->fc, c->fragment.track_id);
        if (!st)
            return 0;
        sc = st->priv_data;
    } else {
        sc = c->fc->streams[c->fc->nb_streams-1]->priv_data;
        if (sc->elst_data)
            av_log(c->fc, AV_LOG_WARNING, "Duplicated ELST atom\n");
    }
    /* Fragments may continue after the last authored edit. */
    elst = av_malloc_array((size_t)edit_count + 1, sizeof(*elst));
    if (!elst)
        return AVERROR(ENOMEM);

    av_log(c->fc, AV_LOG_TRACE, "track[%d].edit_count = %i\n", sc->ffindex, edit_count);
    for (i = 0; i < edit_count && atom.size > 0 && !pb->eof_reached; i++) {
        MOVElst *e = &elst[i];

        if (version == 1) {
            e->duration = avio_rb64(pb);
            e->time     = avio_rb64(pb);
            atom.size -= 16;
        } else {
            e->duration = avio_rb32(pb); /* segment duration */
            e->time     = (int32_t)avio_rb32(pb); /* media time */
            atom.size -= 8;
        }
        e->presentation_start = INT64_MAX;
        e->rate = avio_rb32(pb) / 65536.0;
        /* Like QuickTime, present no media during a dwell. */
        if (!e->rate)
            e->time = -1;
        atom.size -= 4;
        av_log(c->fc, AV_LOG_TRACE, "duration=%"PRId64" time=%"PRId64" rate=%f\n",
               e->duration, e->time, e->rate);

        if (e->time < 0 && e->time != -1 &&
            c->fc->strict_std_compliance >= FF_COMPLIANCE_STRICT) {
            av_log(c->fc, AV_LOG_ERROR, "Track %d, edit %d: Invalid edit list media time=%"PRId64"\n",
                   sc->ffindex, i, e->time);
            ret = AVERROR_INVALIDDATA;
            break;
        }
        if (e->duration < 0) {
            av_log(c->fc, AV_LOG_ERROR, "Track %d, edit %d: Invalid edit list duration=%"PRId64"\n",
                   sc->ffindex, i, e->duration);
            ret = AVERROR_INVALIDDATA;
            break;
        }
    }
    /* An invalid list keeps the edits read before it. */
    if (ret < 0 || !i) {
        av_free(elst);
        return ret;
    }
    av_free(sc->elst_data);
    sc->elst_data = elst;
    sc->elst_count = i;
    sc->elst_updated |= c->trak_index < 0;
    sc->elst_samples = -1;
    return 0;
}

static int mov_read_tmcd(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVStreamContext *sc;
    int err;

    if (c->fc->nb_streams < 1)
        return AVERROR_INVALIDDATA;
    sc = c->fc->streams[c->fc->nb_streams - 1]->priv_data;

    if (atom.size % sizeof(uint32_t))
        return AVERROR_INVALIDDATA;

    MovTref *tag = mov_add_tref_tag(sc, atom.type);
    if (!tag)
        return AVERROR(ENOMEM);

    int nb_timecode_track = atom.size >> 2;
    for (int i = 0; i < nb_timecode_track; i++) {
        if (avio_feof(pb))
            return AVERROR_INVALIDDATA;
        err = mov_add_tref_id(tag, avio_rb32(pb));
        if (err < 0)
            return err;
    }

    return 0;
}

static int mov_read_vpcc(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    int version, color_range, color_primaries, color_trc, color_space;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams - 1];

    if (atom.size < 5) {
        av_log(c->fc, AV_LOG_ERROR, "Empty VP Codec Configuration box\n");
        return AVERROR_INVALIDDATA;
    }

    version = avio_r8(pb);
    if (version != 1) {
        av_log(c->fc, AV_LOG_WARNING, "Unsupported VP Codec Configuration box version %d\n", version);
        return 0;
    }
    avio_skip(pb, 3); /* flags */

    avio_skip(pb, 2); /* profile + level */
    color_range     = avio_r8(pb); /* bitDepth, chromaSubsampling, videoFullRangeFlag */
    color_primaries = avio_r8(pb);
    color_trc       = avio_r8(pb);
    color_space     = avio_r8(pb);
    if (avio_rb16(pb)) /* codecIntializationDataSize */
        return AVERROR_INVALIDDATA;

    // Reserved and unassigned values carry no colour information
    if (color_primaries == AVCOL_PRI_RESERVED0 ||
        color_primaries == AVCOL_PRI_RESERVED  ||
        !av_color_primaries_name(color_primaries))
        color_primaries = AVCOL_PRI_UNSPECIFIED;
    if (color_trc == AVCOL_TRC_RESERVED0 ||
        color_trc == AVCOL_TRC_RESERVED  ||
        !av_color_transfer_name(color_trc))
        color_trc = AVCOL_TRC_UNSPECIFIED;
    if (color_space == AVCOL_SPC_RESERVED ||
        !av_color_space_name(color_space))
        color_space = AVCOL_SPC_UNSPECIFIED;

    st->codecpar->color_range     = (color_range & 1) ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
    st->codecpar->color_primaries = color_primaries;
    st->codecpar->color_trc       = color_trc;
    st->codecpar->color_space     = color_space;

    return 0;
}

static int mov_read_smdm(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVStreamContext *sc;
    int i, version;

    if (c->fc->nb_streams < 1)
        return AVERROR_INVALIDDATA;

    sc = c->fc->streams[c->fc->nb_streams - 1]->priv_data;

    if (atom.size < 5) {
        av_log(c->fc, AV_LOG_ERROR, "Empty Mastering Display Metadata box\n");
        return AVERROR_INVALIDDATA;
    }

    version = avio_r8(pb);
    if (version) {
        av_log(c->fc, AV_LOG_WARNING, "Unsupported Mastering Display Metadata box version %d\n", version);
        return 0;
    }
    if (sc->mastering) {
        av_log(c->fc, AV_LOG_WARNING, "Ignoring duplicate Mastering Display Metadata\n");
        return 0;
    }

    avio_skip(pb, 3); /* flags */

    sc->mastering = av_mastering_display_metadata_alloc_size(&sc->mastering_size);
    if (!sc->mastering)
        return AVERROR(ENOMEM);

    for (i = 0; i < 3; i++) {
        sc->mastering->display_primaries[i][0] = av_make_q(avio_rb16(pb), 1 << 16);
        sc->mastering->display_primaries[i][1] = av_make_q(avio_rb16(pb), 1 << 16);
    }
    sc->mastering->white_point[0] = av_make_q(avio_rb16(pb), 1 << 16);
    sc->mastering->white_point[1] = av_make_q(avio_rb16(pb), 1 << 16);

    sc->mastering->max_luminance = av_make_q(avio_rb32(pb), 1 << 8);
    sc->mastering->min_luminance = av_make_q(avio_rb32(pb), 1 << 14);

    sc->mastering->has_primaries = 1;
    sc->mastering->has_luminance = 1;

    return 0;
}

static int mov_read_mdcv(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVStreamContext *sc;
    const int mapping[3] = {1, 2, 0};
    const int chroma_den = 50000;
    const int luma_den = 10000;
    int i;

    if (c->fc->nb_streams < 1)
        return AVERROR_INVALIDDATA;

    sc = c->fc->streams[c->fc->nb_streams - 1]->priv_data;

    if (atom.size < 24) {
        av_log(c->fc, AV_LOG_ERROR, "Invalid Mastering Display Color Volume box\n");
        return AVERROR_INVALIDDATA;
    }

    if (sc->mastering) {
        av_log(c->fc, AV_LOG_WARNING, "Ignoring duplicate Mastering Display Color Volume\n");
        return 0;
    }

    sc->mastering = av_mastering_display_metadata_alloc_size(&sc->mastering_size);
    if (!sc->mastering)
        return AVERROR(ENOMEM);

    for (i = 0; i < 3; i++) {
        const int j = mapping[i];
        sc->mastering->display_primaries[j][0] = av_make_q(avio_rb16(pb), chroma_den);
        sc->mastering->display_primaries[j][1] = av_make_q(avio_rb16(pb), chroma_den);
    }
    sc->mastering->white_point[0] = av_make_q(avio_rb16(pb), chroma_den);
    sc->mastering->white_point[1] = av_make_q(avio_rb16(pb), chroma_den);

    sc->mastering->max_luminance = av_make_q(avio_rb32(pb), luma_den);
    sc->mastering->min_luminance = av_make_q(avio_rb32(pb), luma_den);

    sc->mastering->has_luminance = 1;
    sc->mastering->has_primaries = 1;

    return 0;
}

static int mov_read_coll(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVStreamContext *sc;
    int version;

    if (c->fc->nb_streams < 1)
        return AVERROR_INVALIDDATA;

    sc = c->fc->streams[c->fc->nb_streams - 1]->priv_data;

    if (atom.size < 5) {
        av_log(c->fc, AV_LOG_ERROR, "Empty Content Light Level box\n");
        return AVERROR_INVALIDDATA;
    }

    version = avio_r8(pb);
    if (version) {
        av_log(c->fc, AV_LOG_WARNING, "Unsupported Content Light Level box version %d\n", version);
        return 0;
    }
    avio_skip(pb, 3); /* flags */

    if (sc->coll){
        av_log(c->fc, AV_LOG_WARNING, "Ignoring duplicate COLL\n");
        return 0;
    }

    sc->coll = av_content_light_metadata_alloc(&sc->coll_size);
    if (!sc->coll)
        return AVERROR(ENOMEM);

    sc->coll->MaxCLL  = avio_rb16(pb);
    sc->coll->MaxFALL = avio_rb16(pb);

    return 0;
}

static int mov_read_clli(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVStreamContext *sc;

    if (c->fc->nb_streams < 1)
        return AVERROR_INVALIDDATA;

    sc = c->fc->streams[c->fc->nb_streams - 1]->priv_data;

    if (atom.size < 4) {
        av_log(c->fc, AV_LOG_ERROR, "Empty Content Light Level Info box\n");
        return AVERROR_INVALIDDATA;
    }

    if (sc->coll){
        av_log(c->fc, AV_LOG_WARNING, "Ignoring duplicate CLLI/COLL\n");
        return 0;
    }

    sc->coll = av_content_light_metadata_alloc(&sc->coll_size);
    if (!sc->coll)
        return AVERROR(ENOMEM);

    sc->coll->MaxCLL  = avio_rb16(pb);
    sc->coll->MaxFALL = avio_rb16(pb);

    return 0;
}

static int mov_read_amve(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVStreamContext *sc;
    const int illuminance_den = 10000;
    const int ambient_den = 50000;
    if (c->fc->nb_streams < 1)
        return AVERROR_INVALIDDATA;
    sc = c->fc->streams[c->fc->nb_streams - 1]->priv_data;
    if (atom.size < 6) {
        av_log(c->fc, AV_LOG_ERROR, "Empty Ambient Viewing Environment Info box\n");
        return AVERROR_INVALIDDATA;
    }
    if (sc->ambient){
        av_log(c->fc, AV_LOG_WARNING, "Ignoring duplicate AMVE\n");
        return 0;
    }
    sc->ambient = av_ambient_viewing_environment_alloc(&sc->ambient_size);
    if (!sc->ambient)
        return AVERROR(ENOMEM);
    sc->ambient->ambient_illuminance  = av_make_q(avio_rb32(pb), illuminance_den);
    sc->ambient->ambient_light_x = av_make_q(avio_rb16(pb), ambient_den);
    sc->ambient->ambient_light_y = av_make_q(avio_rb16(pb), ambient_den);
    return 0;
}

static int mov_read_st3d(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    enum AVStereo3DType type;
    int mode;

    if (c->fc->nb_streams < 1)
        return 0;

    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    if (atom.size < 5) {
        av_log(c->fc, AV_LOG_ERROR, "Empty stereoscopic video box\n");
        return AVERROR_INVALIDDATA;
    }

    if (sc->stereo3d)
        return AVERROR_INVALIDDATA;

    avio_skip(pb, 4); /* version + flags */

    mode = avio_r8(pb);
    switch (mode) {
    case 0:
        type = AV_STEREO3D_2D;
        break;
    case 1:
        type = AV_STEREO3D_TOPBOTTOM;
        break;
    case 2:
        type = AV_STEREO3D_SIDEBYSIDE;
        break;
    default:
        av_log(c->fc, AV_LOG_WARNING, "Unknown st3d mode value %d\n", mode);
        return 0;
    }

    sc->stereo3d = av_stereo3d_alloc_size(&sc->stereo3d_size);
    if (!sc->stereo3d)
        return AVERROR(ENOMEM);

    sc->stereo3d->type = type;
    return 0;
}

static int mov_read_pack(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    int size = 0;
    int64_t remaining;
    uint32_t tag = 0;
    enum AVStereo3DType type = AV_STEREO3D_2D;

    if (c->fc->nb_streams < 1)
        return 0;

    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    remaining = atom.size;
    while (remaining > 0) {
        size = avio_rb32(pb);
        if (size < 8 || size > remaining ) {
            av_log(c->fc, AV_LOG_ERROR, "Invalid child size in pack box\n");
            return AVERROR_INVALIDDATA;
        }

        tag = avio_rl32(pb);
        switch (tag) {
        case MKTAG('p','k','i','n'): {
            if (size != 16) {
                av_log(c->fc, AV_LOG_ERROR, "Invalid size of pkin box: %d\n", size);
                return AVERROR_INVALIDDATA;
            }
            avio_skip(pb, 1); // version
            avio_skip(pb, 3); // flags

            tag = avio_rl32(pb);
            switch (tag) {
            case MKTAG('s','i','d','e'):
                type = AV_STEREO3D_SIDEBYSIDE;
                break;
            case MKTAG('o','v','e','r'):
                type = AV_STEREO3D_TOPBOTTOM;
                break;
            case 0:
                // This means value will be set in another layer
                break;
            default:
                av_log(c->fc, AV_LOG_WARNING, "Unknown tag in pkin: %s\n",
                       av_fourcc2str(tag));
                avio_skip(pb, size - 8);
                break;
            }

            break;
        }
        default:
            av_log(c->fc, AV_LOG_WARNING, "Unknown tag in pack: %s\n",
                   av_fourcc2str(tag));
            avio_skip(pb, size - 8);
            break;
        }
        remaining -= size;
    }

    if (remaining != 0) {
        av_log(c->fc, AV_LOG_ERROR, "Broken pack box\n");
        return AVERROR_INVALIDDATA;
    }

    if (type == AV_STEREO3D_2D)
        return 0;

    if (!sc->stereo3d) {
        sc->stereo3d = av_stereo3d_alloc_size(&sc->stereo3d_size);
        if (!sc->stereo3d)
            return AVERROR(ENOMEM);
    }

    sc->stereo3d->type = type;

    return 0;
}

static int mov_read_sv3d(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    int size, version, layout;
    int32_t yaw, pitch, roll;
    uint32_t l = 0, t = 0, r = 0, b = 0;
    uint32_t tag, padding = 0;
    enum AVSphericalProjection projection;

    if (c->fc->nb_streams < 1)
        return 0;

    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    if (atom.size < 8) {
        av_log(c->fc, AV_LOG_ERROR, "Empty spherical video box\n");
        return AVERROR_INVALIDDATA;
    }

    size = avio_rb32(pb);
    if (size <= 12 || size > atom.size)
        return AVERROR_INVALIDDATA;

    tag = avio_rl32(pb);
    if (tag != MKTAG('s','v','h','d')) {
        av_log(c->fc, AV_LOG_ERROR, "Missing spherical video header\n");
        return 0;
    }
    version = avio_r8(pb);
    if (version != 0) {
        av_log(c->fc, AV_LOG_WARNING, "Unknown spherical version %d\n",
               version);
        return 0;
    }
    avio_skip(pb, 3); /* flags */
    avio_skip(pb, size - 12); /* metadata_source */

    size = avio_rb32(pb);
    if (size > atom.size)
        return AVERROR_INVALIDDATA;

    tag = avio_rl32(pb);
    if (tag != MKTAG('p','r','o','j')) {
        av_log(c->fc, AV_LOG_ERROR, "Missing projection box\n");
        return 0;
    }

    size = avio_rb32(pb);
    if (size > atom.size)
        return AVERROR_INVALIDDATA;

    tag = avio_rl32(pb);
    if (tag != MKTAG('p','r','h','d')) {
        av_log(c->fc, AV_LOG_ERROR, "Missing projection header box\n");
        return 0;
    }
    version = avio_r8(pb);
    if (version != 0) {
        av_log(c->fc, AV_LOG_WARNING, "Unknown spherical version %d\n",
               version);
        return 0;
    }
    avio_skip(pb, 3); /* flags */

    /* 16.16 fixed point */
    yaw   = avio_rb32(pb);
    pitch = avio_rb32(pb);
    roll  = avio_rb32(pb);

    size = avio_rb32(pb);
    if (size > atom.size)
        return AVERROR_INVALIDDATA;

    tag = avio_rl32(pb);
    version = avio_r8(pb);
    if (version != 0) {
        av_log(c->fc, AV_LOG_WARNING, "Unknown spherical version %d\n",
               version);
        return 0;
    }
    avio_skip(pb, 3); /* flags */
    switch (tag) {
    case MKTAG('c','b','m','p'):
        layout = avio_rb32(pb);
        if (layout) {
            av_log(c->fc, AV_LOG_WARNING,
                   "Unsupported cubemap layout %d\n", layout);
            return 0;
        }
        projection = AV_SPHERICAL_CUBEMAP;
        padding = avio_rb32(pb);
        break;
    case MKTAG('e','q','u','i'):
        t = avio_rb32(pb);
        b = avio_rb32(pb);
        l = avio_rb32(pb);
        r = avio_rb32(pb);

        if (b >= UINT_MAX - t || r >= UINT_MAX - l) {
            av_log(c->fc, AV_LOG_ERROR,
                   "Invalid bounding rectangle coordinates "
                   "%"PRIu32",%"PRIu32",%"PRIu32",%"PRIu32"\n", l, t, r, b);
            return AVERROR_INVALIDDATA;
        }

        if (l || t || r || b)
            projection = AV_SPHERICAL_EQUIRECTANGULAR_TILE;
        else
            projection = AV_SPHERICAL_EQUIRECTANGULAR;
        break;
    default:
        av_log(c->fc, AV_LOG_ERROR, "Unknown projection type: %s\n", av_fourcc2str(tag));
        return 0;
    }

    av_freep(&sc->spherical);
    sc->spherical = av_spherical_alloc(&sc->spherical_size);
    if (!sc->spherical)
        return AVERROR(ENOMEM);

    sc->spherical->projection = projection;

    sc->spherical->yaw   = yaw;
    sc->spherical->pitch = pitch;
    sc->spherical->roll  = roll;

    sc->spherical->padding = padding;

    sc->spherical->bound_left   = l;
    sc->spherical->bound_top    = t;
    sc->spherical->bound_right  = r;
    sc->spherical->bound_bottom = b;

    return 0;
}

static int mov_read_vexu_proj(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    int size;
    uint32_t tag;
    enum AVSphericalProjection projection;

    if (c->fc->nb_streams < 1)
        return 0;

    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    if (atom.size < 16) {
        av_log(c->fc, AV_LOG_ERROR, "Invalid size for proj box: %"PRIu64"\n", atom.size);
        return AVERROR_INVALIDDATA;
    }

    size = avio_rb32(pb);
    if (size < 16) {
        av_log(c->fc, AV_LOG_ERROR, "Invalid size for prji box: %d\n", size);
        return AVERROR_INVALIDDATA;
    } else if (size > 16) {
        av_log(c->fc, AV_LOG_WARNING, "Box has more bytes (%d) than prji box required (16) \n", size);
    }

    tag = avio_rl32(pb);
    if (tag != MKTAG('p','r','j','i')) {
        av_log(c->fc, AV_LOG_ERROR, "Invalid child box of proj box: %s\n",
               av_fourcc2str(tag));
        return AVERROR_INVALIDDATA;
    }

     // version and flags, only support (0, 0)
    unsigned n = avio_rl32(pb);
    if (n != 0) {
        av_log(c->fc, AV_LOG_ERROR, "prji version %u, flag %u are not supported\n",
               n & 0xFF, n >> 8);
        return AVERROR_PATCHWELCOME;
    }

    tag = avio_rl32(pb);
    switch (tag) {
    case MKTAG('r','e','c','t'):
        projection = AV_SPHERICAL_RECTILINEAR;
        break;
    case MKTAG('e','q','u','i'):
        projection = AV_SPHERICAL_EQUIRECTANGULAR;
        break;
    case MKTAG('h','e','q','u'):
        projection = AV_SPHERICAL_HALF_EQUIRECTANGULAR;
        break;
    case MKTAG('f','i','s','h'):
        projection = AV_SPHERICAL_FISHEYE;
        break;
    case MKTAG('p','r','i','m'):
        projection = AV_SPHERICAL_PARAMETRIC_IMMERSIVE;
        break;
    default:
        av_log(c->fc, AV_LOG_ERROR, "Invalid projection type in prji box: %s\n", av_fourcc2str(tag));
        return AVERROR_INVALIDDATA;
    }

    av_freep(&sc->spherical);
    sc->spherical = av_spherical_alloc(&sc->spherical_size);
    if (!sc->spherical)
        return AVERROR(ENOMEM);

    sc->spherical->projection = projection;

    return 0;
}

static int mov_read_eyes(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    int size, flags = 0;
    int64_t remaining;
    uint32_t tag, baseline = 0;
    enum AVStereo3DView view = AV_STEREO3D_VIEW_UNSPEC;
    enum AVStereo3DType type = AV_STEREO3D_2D;
    enum AVStereo3DPrimaryEye primary_eye = AV_PRIMARY_EYE_NONE;
    AVRational horizontal_disparity_adjustment = { 0, 1 };

    if (c->fc->nb_streams < 1)
        return 0;

    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    remaining = atom.size;
    while (remaining > 0) {
        size = avio_rb32(pb);
        if (size < 8 || size > remaining ) {
            av_log(c->fc, AV_LOG_ERROR, "Invalid child size in eyes box\n");
            return AVERROR_INVALIDDATA;
        }

        tag = avio_rl32(pb);
        switch (tag) {
        case MKTAG('s','t','r','i'): {
            int has_right, has_left;
            uint8_t tmp;
            if (size != 13) {
                av_log(c->fc, AV_LOG_ERROR, "Invalid size of stri box: %d\n", size);
                return AVERROR_INVALIDDATA;
            }
            avio_skip(pb, 1); // version
            avio_skip(pb, 3); // flags

            tmp = avio_r8(pb);

            // eye_views_reversed
            if (tmp & 8) {
                flags |= AV_STEREO3D_FLAG_INVERT;
            }
            // has_additional_views
            if (tmp & 4) {
                // skip...
            }

            has_right = tmp & 2; // has_right_eye_view
            has_left = tmp & 1; // has_left_eye_view

            if (has_left && has_right)
                view = AV_STEREO3D_VIEW_PACKED;
            else if (has_left)
                view = AV_STEREO3D_VIEW_LEFT;
            else if (has_right)
                view = AV_STEREO3D_VIEW_RIGHT;
            if (has_left || has_right)
                type = AV_STEREO3D_UNSPEC;

            break;
        }
        case MKTAG('h','e','r','o'): {
            int tmp;
            if (size != 13) {
                av_log(c->fc, AV_LOG_ERROR, "Invalid size of hero box: %d\n", size);
                return AVERROR_INVALIDDATA;
            }
            avio_skip(pb, 1); // version
            avio_skip(pb, 3); // flags

            tmp = avio_r8(pb);
            if (tmp == 0)
                primary_eye = AV_PRIMARY_EYE_NONE;
            else if (tmp == 1)
                primary_eye = AV_PRIMARY_EYE_LEFT;
            else if (tmp == 2)
                primary_eye = AV_PRIMARY_EYE_RIGHT;
            else
                av_log(c->fc, AV_LOG_WARNING, "Unknown hero eye type: %d\n", tmp);

            break;
        }
        case MKTAG('c','a','m','s'): {
            uint32_t subtag;
            int subsize;
            if (size != 24) {
                av_log(c->fc, AV_LOG_ERROR, "Invalid size of cams box: %d\n", size);
                return AVERROR_INVALIDDATA;
            }

            subsize = avio_rb32(pb);
            if (subsize != 16) {
                av_log(c->fc, AV_LOG_ERROR, "Invalid size of blin box: %d\n", size);
                return AVERROR_INVALIDDATA;
            }

            subtag = avio_rl32(pb);
            if (subtag != MKTAG('b','l','i','n')) {
                av_log(c->fc, AV_LOG_ERROR, "Expected blin box, got %s\n",
                       av_fourcc2str(subtag));
                return AVERROR_INVALIDDATA;
            }

            avio_skip(pb, 1); // version
            avio_skip(pb, 3); // flags

            baseline = avio_rb32(pb);

            break;
        }
        case MKTAG('c','m','f','y'): {
            uint32_t subtag;
            int subsize;
            int32_t adjustment;
            if (size != 24) {
                av_log(c->fc, AV_LOG_ERROR, "Invalid size of cmfy box: %d\n", size);
                return AVERROR_INVALIDDATA;
            }

            subsize = avio_rb32(pb);
            if (subsize != 16) {
                av_log(c->fc, AV_LOG_ERROR, "Invalid size of dadj box: %d\n", size);
                return AVERROR_INVALIDDATA;
            }

            subtag = avio_rl32(pb);
            if (subtag != MKTAG('d','a','d','j')) {
                av_log(c->fc, AV_LOG_ERROR, "Expected dadj box, got %s\n",
                       av_fourcc2str(subtag));
                return AVERROR_INVALIDDATA;
            }

            avio_skip(pb, 1); // version
            avio_skip(pb, 3); // flags

            adjustment = (int32_t) avio_rb32(pb);

            horizontal_disparity_adjustment.num = (int) adjustment;
            horizontal_disparity_adjustment.den = 10000;

            break;
        }
        default:
            av_log(c->fc, AV_LOG_WARNING, "Unknown tag in eyes: %s\n",
                   av_fourcc2str(tag));
            avio_skip(pb, size - 8);
            break;
        }
        remaining -= size;
    }

    if (remaining != 0) {
        av_log(c->fc, AV_LOG_ERROR, "Broken eyes box\n");
        return AVERROR_INVALIDDATA;
    }

    if (type == AV_STEREO3D_2D)
        return 0;

    if (!sc->stereo3d) {
        sc->stereo3d = av_stereo3d_alloc_size(&sc->stereo3d_size);
        if (!sc->stereo3d)
            return AVERROR(ENOMEM);
    }

    sc->stereo3d->flags                           = flags;
    /* eyes/stri only records packed vs single-eye, not SBS/TB. Keep a more
     * specific type already set by st3d. */
    if (type != AV_STEREO3D_UNSPEC)
        sc->stereo3d->type = type;
    else if (sc->stereo3d->type == AV_STEREO3D_2D)
        sc->stereo3d->type = type;
    sc->stereo3d->view                            = view;
    sc->stereo3d->primary_eye                     = primary_eye;
    sc->stereo3d->baseline                        = baseline;
    sc->stereo3d->horizontal_disparity_adjustment = horizontal_disparity_adjustment;

    return 0;
}

static int mov_read_vexu(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int size;
    int64_t remaining;
    uint32_t tag;

    if (c->fc->nb_streams < 1)
        return 0;

    if (atom.size < 8) {
        av_log(c->fc, AV_LOG_ERROR, "Empty video extension usage box\n");
        return AVERROR_INVALIDDATA;
    }

    remaining = atom.size;
    while (remaining > 0) {
        size = avio_rb32(pb);
        if (size < 8 || size > remaining ) {
            av_log(c->fc, AV_LOG_ERROR, "Invalid child size in vexu box\n");
            return AVERROR_INVALIDDATA;
        }

        tag = avio_rl32(pb);
        switch (tag) {
        case MKTAG('p','r','o','j'): {
            MOVAtom proj = { tag, size - 8 };
            int ret = mov_read_vexu_proj(c, pb, proj);
            if (ret < 0)
                return ret;
            break;
        }
        case MKTAG('e','y','e','s'): {
            MOVAtom eyes = { tag, size - 8 };
            int ret = mov_read_eyes(c, pb, eyes);
            if (ret < 0)
                return ret;
            break;
        }
        case MKTAG('p','a','c','k'): {
            MOVAtom pack = { tag, size - 8 };
            int ret = mov_read_pack(c, pb, pack);
            if (ret < 0)
                return ret;
            break;
        }
        default:
            av_log(c->fc, AV_LOG_WARNING, "Unknown tag in vexu: %s\n",
                   av_fourcc2str(tag));
            avio_skip(pb, size - 8);
            break;
        }
        remaining -= size;
    }

    if (remaining != 0) {
        av_log(c->fc, AV_LOG_ERROR, "Broken vexu box\n");
        return AVERROR_INVALIDDATA;
    }

    return 0;
}

static int mov_read_hfov(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;

    if (c->fc->nb_streams < 1)
        return 0;

    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    if (atom.size != 4) {
         av_log(c->fc, AV_LOG_ERROR, "Invalid size of hfov box: %"PRIu64"\n", atom.size);
         return AVERROR_INVALIDDATA;
    }


    if (!sc->stereo3d) {
        sc->stereo3d = av_stereo3d_alloc_size(&sc->stereo3d_size);
        if (!sc->stereo3d)
            return AVERROR(ENOMEM);
    }

    sc->stereo3d->horizontal_field_of_view.num = avio_rb32(pb);
    sc->stereo3d->horizontal_field_of_view.den = 1000; // thousands of a degree

    return 0;
}

static int mov_parse_uuid_spherical(MOVStreamContext *sc, AVIOContext *pb, size_t len)
{
    int ret = 0;
    uint8_t *buffer = av_malloc(len + 1);
    const char *val;

    if (!buffer)
        return AVERROR(ENOMEM);
    buffer[len] = '\0';

    ret = ffio_read_size(pb, buffer, len);
    if (ret < 0)
        goto out;

    /* Check for mandatory keys and values, try to support XML as best-effort */
    if (!sc->spherical &&
        av_stristr(buffer, "<GSpherical:StitchingSoftware>") &&
        (val = av_stristr(buffer, "<GSpherical:Spherical>")) &&
        av_stristr(val, "true") &&
        (val = av_stristr(buffer, "<GSpherical:Stitched>")) &&
        av_stristr(val, "true") &&
        (val = av_stristr(buffer, "<GSpherical:ProjectionType>")) &&
        av_stristr(val, "equirectangular")) {
        sc->spherical = av_spherical_alloc(&sc->spherical_size);
        if (!sc->spherical)
            goto out;

        sc->spherical->projection = AV_SPHERICAL_EQUIRECTANGULAR;

        if (av_stristr(buffer, "<GSpherical:StereoMode>") && !sc->stereo3d) {
            enum AVStereo3DType mode;

            if (av_stristr(buffer, "left-right"))
                mode = AV_STEREO3D_SIDEBYSIDE;
            else if (av_stristr(buffer, "top-bottom"))
                mode = AV_STEREO3D_TOPBOTTOM;
            else
                mode = AV_STEREO3D_2D;

            sc->stereo3d = av_stereo3d_alloc_size(&sc->stereo3d_size);
            if (!sc->stereo3d)
                goto out;

            sc->stereo3d->type = mode;
        }

        /* orientation */
        val = av_stristr(buffer, "<GSpherical:InitialViewHeadingDegrees>");
        if (val)
            sc->spherical->yaw = strtol(val, NULL, 10) * (1 << 16);
        val = av_stristr(buffer, "<GSpherical:InitialViewPitchDegrees>");
        if (val)
            sc->spherical->pitch = strtol(val, NULL, 10) * (1 << 16);
        val = av_stristr(buffer, "<GSpherical:InitialViewRollDegrees>");
        if (val)
            sc->spherical->roll = strtol(val, NULL, 10) * (1 << 16);
    }

out:
    av_free(buffer);
    return ret;
}

static int mov_read_uuid(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    int64_t ret;
    AVUUID uuid;
    static const AVUUID uuid_isml_manifest = {
        0xa5, 0xd4, 0x0b, 0x30, 0xe8, 0x14, 0x11, 0xdd,
        0xba, 0x2f, 0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66
    };
    static const AVUUID uuid_xmp = {
        0xbe, 0x7a, 0xcf, 0xcb, 0x97, 0xa9, 0x42, 0xe8,
        0x9c, 0x71, 0x99, 0x94, 0x91, 0xe3, 0xaf, 0xac
    };
    static const AVUUID uuid_spherical = {
        0xff, 0xcc, 0x82, 0x63, 0xf8, 0x55, 0x4a, 0x93,
        0x88, 0x14, 0x58, 0x7a, 0x02, 0x52, 0x1f, 0xdd,
    };

    if (atom.size < AV_UUID_LEN || atom.size >= FFMIN(INT_MAX, SIZE_MAX))
        return AVERROR_INVALIDDATA;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    ret = ffio_read_size(pb, uuid, AV_UUID_LEN);
    if (ret < 0)
        return ret;
    if (av_uuid_equal(uuid, uuid_isml_manifest)) {
        uint8_t *buffer, *ptr;
        char *endptr;
        size_t len = atom.size - AV_UUID_LEN;

        if (len < 4) {
            return AVERROR_INVALIDDATA;
        }
        ret = avio_skip(pb, 4); // zeroes
        len -= 4;

        buffer = av_mallocz(len + 1);
        if (!buffer) {
            return AVERROR(ENOMEM);
        }
        ret = ffio_read_size(pb, buffer, len);
        if (ret < 0) {
            av_free(buffer);
            return ret;
        }

        ptr = buffer;
        while ((ptr = av_stristr(ptr, "systemBitrate=\""))) {
            ptr += sizeof("systemBitrate=\"") - 1;
            c->bitrates_count++;
            c->bitrates = av_realloc_f(c->bitrates, c->bitrates_count, sizeof(*c->bitrates));
            if (!c->bitrates) {
                c->bitrates_count = 0;
                av_free(buffer);
                return AVERROR(ENOMEM);
            }
            errno = 0;
            ret = strtol(ptr, &endptr, 10);
            if (ret < 0 || errno || *endptr != '"') {
                c->bitrates[c->bitrates_count - 1] = 0;
            } else {
                c->bitrates[c->bitrates_count - 1] = ret;
            }
        }

        av_free(buffer);
    } else if (av_uuid_equal(uuid, uuid_xmp)) {
        uint8_t *buffer;
        size_t len = atom.size - AV_UUID_LEN;
        if (c->export_xmp) {
            buffer = av_mallocz(len + 1);
            if (!buffer) {
                return AVERROR(ENOMEM);
            }
            ret = ffio_read_size(pb, buffer, len);
            if (ret < 0) {
                av_free(buffer);
                return ret;
            }
            buffer[len] = '\0';
            av_dict_set(&c->fc->metadata, "xmp",
                        buffer, AV_DICT_DONT_STRDUP_VAL);
        } else {
            // skip all uuid atom, which makes it fast for long uuid-xmp file
            ret = avio_skip(pb, len);
            if (ret < 0)
                return ret;
        }
    } else if (av_uuid_equal(uuid, uuid_spherical)) {
        size_t len = atom.size - AV_UUID_LEN;
        ret = mov_parse_uuid_spherical(sc, pb, len);
        if (ret < 0)
            return ret;
        if (!sc->spherical)
            av_log(c->fc, AV_LOG_WARNING, "Invalid spherical metadata found\n");
    }

    return 0;
}

static int mov_read_free(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int ret;
    uint8_t content[16];

    if (atom.size < 8)
        return 0;

    ret = ffio_read_size(pb, content, FFMIN(sizeof(content), atom.size));
    if (ret < 0)
        return ret;

    if (   !c->found_moov
        && !c->found_mdat
        && !memcmp(content, "Anevia\x1A\x1A", 8)
        && c->use_mfra_for == FF_MOV_FLAG_MFRA_AUTO) {
        c->use_mfra_for = FF_MOV_FLAG_MFRA_PTS;
    }

    return 0;
}

static int mov_read_frma(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    uint32_t format = avio_rl32(pb);
    MOVStreamContext *sc;
    enum AVCodecID id;
    AVStream *st;

    st = get_curr_st(c);
    if (!st)
        return 0;
    sc = st->priv_data;

    switch (sc->format)
    {
    case MKTAG('e','n','c','v'):        // encrypted video
    case MKTAG('e','n','c','a'):        // encrypted audio
        id = mov_codec_id(st, format);
        if (st->codecpar->codec_id != AV_CODEC_ID_NONE &&
            st->codecpar->codec_id != id) {
            av_log(c->fc, AV_LOG_WARNING,
                   "ignoring 'frma' atom of '%.4s', stream has codec id %d\n",
                   (char*)&format, st->codecpar->codec_id);
            break;
        }

        st->codecpar->codec_id = id;
        sc->format = format;
        break;

    default:
        if (format != sc->format) {
            av_log(c->fc, AV_LOG_WARNING,
                   "ignoring 'frma' atom of '%.4s', stream format is '%.4s'\n",
                   (char*)&format, (char*)&sc->format);
        }
        break;
    }

    return 0;
}

/**
 * Gets the current encryption info and associated current stream context.  If
 * we are parsing a track fragment, this will return the specific encryption
 * info for this fragment; otherwise this will return the global encryption
 * info for the current stream.
 */
static int get_current_encryption_info(MOVContext *c, MOVEncryptionIndex **encryption_index, MOVStreamContext **sc)
{
    MOVFragmentStreamInfo *frag_stream_info;
    AVStream *st;
    int i;

    frag_stream_info = get_current_frag_stream_info(&c->frag_index);
    if (frag_stream_info) {
        for (i = 0; i < c->fc->nb_streams; i++) {
            *sc = c->fc->streams[i]->priv_data;
            if ((*sc)->id == frag_stream_info->id) {
              st = c->fc->streams[i];
              break;
            }
        }
        if (i == c->fc->nb_streams)
            return 0;
        *sc = st->priv_data;

        if (!frag_stream_info->encryption_index) {
            // If this stream isn't encrypted, don't create the index.
            if (!(*sc)->cenc.default_encrypted_sample)
                return 0;
            frag_stream_info->encryption_index = av_mallocz(sizeof(*frag_stream_info->encryption_index));
            if (!frag_stream_info->encryption_index)
                return AVERROR(ENOMEM);
        }
        *encryption_index = frag_stream_info->encryption_index;
        return 1;
    } else {
        // No current track fragment, using stream level encryption info.

        if (c->fc->nb_streams < 1)
            return 0;
        st = c->fc->streams[c->fc->nb_streams - 1];
        *sc = st->priv_data;

        if (!(*sc)->cenc.encryption_index) {
            // If this stream isn't encrypted, don't create the index.
            if (!(*sc)->cenc.default_encrypted_sample)
                return 0;
            (*sc)->cenc.encryption_index = av_mallocz(sizeof(*frag_stream_info->encryption_index));
            if (!(*sc)->cenc.encryption_index)
                return AVERROR(ENOMEM);
        }

        *encryption_index = (*sc)->cenc.encryption_index;
        return 1;
    }
}

static int mov_read_sample_encryption_info(MOVContext *c, AVIOContext *pb, MOVStreamContext *sc, AVEncryptionInfo **sample, int use_subsamples)
{
    int i, ret;
    unsigned int subsample_count;
    AVSubsampleEncryptionInfo *subsamples;

    if (!sc->cenc.default_encrypted_sample) {
        av_log(c->fc, AV_LOG_ERROR, "Missing schm or tenc\n");
        return AVERROR_INVALIDDATA;
    }

    if (sc->cenc.per_sample_iv_size || use_subsamples) {
        *sample = av_encryption_info_clone(sc->cenc.default_encrypted_sample);
        if (!*sample)
            return AVERROR(ENOMEM);
    } else
        *sample = NULL;

    if (sc->cenc.per_sample_iv_size != 0) {
        if ((ret = ffio_read_size(pb, (*sample)->iv, sc->cenc.per_sample_iv_size)) < 0) {
            av_log(c->fc, AV_LOG_ERROR, "failed to read the initialization vector\n");
            av_encryption_info_free(*sample);
            *sample = NULL;
            return ret;
        }
    }

    if (use_subsamples) {
        subsample_count = avio_rb16(pb);
        av_free((*sample)->subsamples);
        (*sample)->subsamples = av_calloc(subsample_count, sizeof(*subsamples));
        if (!(*sample)->subsamples) {
            av_encryption_info_free(*sample);
            *sample = NULL;
            return AVERROR(ENOMEM);
        }

        for (i = 0; i < subsample_count && !pb->eof_reached; i++) {
            (*sample)->subsamples[i].bytes_of_clear_data = avio_rb16(pb);
            (*sample)->subsamples[i].bytes_of_protected_data = avio_rb32(pb);
        }

        if (pb->eof_reached) {
            av_log(c->fc, AV_LOG_ERROR, "hit EOF while reading sub-sample encryption info\n");
            av_encryption_info_free(*sample);
            *sample = NULL;
            return AVERROR_INVALIDDATA;
        }
        (*sample)->subsample_count = subsample_count;
    }

    return 0;
}

static int mov_read_senc(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVEncryptionInfo **encrypted_samples;
    MOVEncryptionIndex *encryption_index;
    MOVStreamContext *sc;
    int use_subsamples, ret;
    unsigned int sample_count, i, alloc_size = 0;

    ret = get_current_encryption_info(c, &encryption_index, &sc);
    if (ret != 1)
        return ret;

    if (encryption_index->nb_encrypted_samples) {
        // This can happen if we have both saio/saiz and senc atoms.
        av_log(c->fc, AV_LOG_DEBUG, "Ignoring duplicate encryption info in senc\n");
        return 0;
    }

    avio_r8(pb); /* version */
    use_subsamples = avio_rb24(pb) & 0x02; /* flags */

    sample_count = avio_rb32(pb);
    if (sample_count >= INT_MAX / sizeof(*encrypted_samples))
        return AVERROR(ENOMEM);

    for (i = 0; i < sample_count; i++) {
        unsigned int min_samples = FFMIN(FFMAX(i + 1, 1024 * 1024), sample_count);
        encrypted_samples = av_fast_realloc(encryption_index->encrypted_samples, &alloc_size,
                                            min_samples * sizeof(*encrypted_samples));
        if (encrypted_samples) {
            encryption_index->encrypted_samples = encrypted_samples;

            ret = mov_read_sample_encryption_info(
                c, pb, sc, &encryption_index->encrypted_samples[i], use_subsamples);
        } else {
            ret = AVERROR(ENOMEM);
        }
        if (pb->eof_reached) {
            av_log(c->fc, AV_LOG_ERROR, "Hit EOF while reading senc\n");
            if (ret >= 0)
                av_encryption_info_free(encryption_index->encrypted_samples[i]);
            ret = AVERROR_INVALIDDATA;
        }

        if (ret < 0) {
            for (; i > 0; i--)
                av_encryption_info_free(encryption_index->encrypted_samples[i - 1]);
            av_freep(&encryption_index->encrypted_samples);
            return ret;
        }
    }
    encryption_index->nb_encrypted_samples = sample_count;

    return 0;
}

static int mov_parse_auxiliary_info(MOVContext *c, MOVStreamContext *sc, AVIOContext *pb, MOVEncryptionIndex *encryption_index)
{
    AVEncryptionInfo **sample, **encrypted_samples;
    int64_t prev_pos;
    size_t sample_count, sample_info_size, i;
    int ret = 0;
    unsigned int alloc_size = 0;

    if (encryption_index->nb_encrypted_samples)
        return 0;
    sample_count = encryption_index->auxiliary_info_sample_count;
    if (encryption_index->auxiliary_offsets_count != 1) {
        av_log(c->fc, AV_LOG_ERROR, "Multiple auxiliary info chunks are not supported\n");
        return AVERROR_PATCHWELCOME;
    }
    if (sample_count >= INT_MAX / sizeof(*encrypted_samples))
        return AVERROR(ENOMEM);

    prev_pos = avio_tell(pb);
    if (!(pb->seekable & AVIO_SEEKABLE_NORMAL) ||
        avio_seek(pb, encryption_index->auxiliary_offsets[0], SEEK_SET) != encryption_index->auxiliary_offsets[0]) {
        av_log(c->fc, AV_LOG_INFO, "Failed to seek for auxiliary info, will only parse senc atoms for encryption info\n");
        goto finish;
    }

    for (i = 0; i < sample_count && !pb->eof_reached; i++) {
        unsigned int min_samples = FFMIN(FFMAX(i + 1, 1024 * 1024), sample_count);
        encrypted_samples = av_fast_realloc(encryption_index->encrypted_samples, &alloc_size,
                                            min_samples * sizeof(*encrypted_samples));
        if (!encrypted_samples) {
            ret = AVERROR(ENOMEM);
            goto finish;
        }
        encryption_index->encrypted_samples = encrypted_samples;

        sample = &encryption_index->encrypted_samples[i];
        sample_info_size = encryption_index->auxiliary_info_default_size
                               ? encryption_index->auxiliary_info_default_size
                               : encryption_index->auxiliary_info_sizes[i];

        ret = mov_read_sample_encryption_info(c, pb, sc, sample, sample_info_size > sc->cenc.per_sample_iv_size);
        if (ret < 0)
            goto finish;
    }
    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_ERROR, "Hit EOF while reading auxiliary info\n");
        ret = AVERROR_INVALIDDATA;
    } else {
        encryption_index->nb_encrypted_samples = sample_count;
    }

finish:
    avio_seek(pb, prev_pos, SEEK_SET);
    if (ret < 0) {
        for (; i > 0; i--) {
            av_encryption_info_free(encryption_index->encrypted_samples[i - 1]);
        }
        av_freep(&encryption_index->encrypted_samples);
    }
    return ret;
}

static int mov_read_saiz(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVEncryptionIndex *encryption_index;
    MOVStreamContext *sc;
    int ret;
    unsigned int sample_count, aux_info_type, aux_info_param;

    ret = get_current_encryption_info(c, &encryption_index, &sc);
    if (ret != 1)
        return ret;

    if (encryption_index->nb_encrypted_samples) {
        // This can happen if we have both saio/saiz and senc atoms.
        av_log(c->fc, AV_LOG_DEBUG, "Ignoring duplicate encryption info in saiz\n");
        return 0;
    }

    if (encryption_index->auxiliary_info_sample_count) {
        av_log(c->fc, AV_LOG_ERROR, "Duplicate saiz atom\n");
        return AVERROR_INVALIDDATA;
    }

    avio_r8(pb); /* version */
    if (avio_rb24(pb) & 0x01) {  /* flags */
        aux_info_type = avio_rb32(pb);
        aux_info_param = avio_rb32(pb);
        if (sc->cenc.default_encrypted_sample) {
            if (aux_info_type != sc->cenc.default_encrypted_sample->scheme) {
                av_log(c->fc, AV_LOG_DEBUG, "Ignoring saiz box with non-zero aux_info_type\n");
                return 0;
            }
            if (aux_info_param != 0) {
                av_log(c->fc, AV_LOG_DEBUG, "Ignoring saiz box with non-zero aux_info_type_parameter\n");
                return 0;
            }
        } else {
            // Didn't see 'schm' or 'tenc', so this isn't encrypted.
            if ((aux_info_type == MKBETAG('c','e','n','c') ||
                 aux_info_type == MKBETAG('c','e','n','s') ||
                 aux_info_type == MKBETAG('c','b','c','1') ||
                 aux_info_type == MKBETAG('c','b','c','s')) &&
                aux_info_param == 0) {
                av_log(c->fc, AV_LOG_ERROR, "Saw encrypted saiz without schm/tenc\n");
                return AVERROR_INVALIDDATA;
            } else {
                return 0;
            }
        }
    } else if (!sc->cenc.default_encrypted_sample) {
        // Didn't see 'schm' or 'tenc', so this isn't encrypted.
        return 0;
    }

    encryption_index->auxiliary_info_default_size = avio_r8(pb);
    sample_count = avio_rb32(pb);

    if (encryption_index->auxiliary_info_default_size == 0) {
        if (sample_count == 0)
            return AVERROR_INVALIDDATA;

        encryption_index->auxiliary_info_sizes = av_malloc(sample_count);
        if (!encryption_index->auxiliary_info_sizes)
            return AVERROR(ENOMEM);

        ret = avio_read(pb, encryption_index->auxiliary_info_sizes, sample_count);
        if (ret != sample_count) {
            av_freep(&encryption_index->auxiliary_info_sizes);

            if (ret >= 0)
                ret = AVERROR_INVALIDDATA;
            av_log(c->fc, AV_LOG_ERROR, "Failed to read the auxiliary info, %s\n",
                   av_err2str(ret));
            return ret;
        }
    }
    encryption_index->auxiliary_info_sample_count = sample_count;

    if (encryption_index->auxiliary_offsets_count) {
        return mov_parse_auxiliary_info(c, sc, pb, encryption_index);
    }

    return 0;
}

static int mov_read_saio(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    uint64_t *auxiliary_offsets;
    MOVEncryptionIndex *encryption_index;
    MOVStreamContext *sc;
    int i, ret;
    unsigned int version, entry_count, aux_info_type, aux_info_param;
    unsigned int alloc_size = 0;

    ret = get_current_encryption_info(c, &encryption_index, &sc);
    if (ret != 1)
        return ret;

    if (encryption_index->nb_encrypted_samples) {
        // This can happen if we have both saio/saiz and senc atoms.
        av_log(c->fc, AV_LOG_DEBUG, "Ignoring duplicate encryption info in saio\n");
        return 0;
    }

    if (encryption_index->auxiliary_offsets_count) {
        av_log(c->fc, AV_LOG_ERROR, "Duplicate saio atom\n");
        return AVERROR_INVALIDDATA;
    }

    version = avio_r8(pb); /* version */
    if (avio_rb24(pb) & 0x01) {  /* flags */
        aux_info_type = avio_rb32(pb);
        aux_info_param = avio_rb32(pb);
        if (sc->cenc.default_encrypted_sample) {
            if (aux_info_type != sc->cenc.default_encrypted_sample->scheme) {
                av_log(c->fc, AV_LOG_DEBUG, "Ignoring saio box with non-zero aux_info_type\n");
                return 0;
            }
            if (aux_info_param != 0) {
                av_log(c->fc, AV_LOG_DEBUG, "Ignoring saio box with non-zero aux_info_type_parameter\n");
                return 0;
            }
        } else {
            // Didn't see 'schm' or 'tenc', so this isn't encrypted.
            if ((aux_info_type == MKBETAG('c','e','n','c') ||
                 aux_info_type == MKBETAG('c','e','n','s') ||
                 aux_info_type == MKBETAG('c','b','c','1') ||
                 aux_info_type == MKBETAG('c','b','c','s')) &&
                aux_info_param == 0) {
                av_log(c->fc, AV_LOG_ERROR, "Saw encrypted saio without schm/tenc\n");
                return AVERROR_INVALIDDATA;
            } else {
                return 0;
            }
        }
    } else if (!sc->cenc.default_encrypted_sample) {
        // Didn't see 'schm' or 'tenc', so this isn't encrypted.
        return 0;
    }

    entry_count = avio_rb32(pb);
    if (entry_count >= INT_MAX / sizeof(*auxiliary_offsets))
        return AVERROR(ENOMEM);

    for (i = 0; i < entry_count && !pb->eof_reached; i++) {
        unsigned int min_offsets = FFMIN(FFMAX(i + 1, 1024), entry_count);
        auxiliary_offsets = av_fast_realloc(
            encryption_index->auxiliary_offsets, &alloc_size,
            min_offsets * sizeof(*auxiliary_offsets));
        if (!auxiliary_offsets) {
            av_freep(&encryption_index->auxiliary_offsets);
            return AVERROR(ENOMEM);
        }
        encryption_index->auxiliary_offsets = auxiliary_offsets;

        if (version == 0) {
            encryption_index->auxiliary_offsets[i] = avio_rb32(pb);
        } else {
            encryption_index->auxiliary_offsets[i] = avio_rb64(pb);
        }
        if (c->frag_index.current >= 0) {
            encryption_index->auxiliary_offsets[i] += c->fragment.base_data_offset;
        }
    }

    if (pb->eof_reached) {
        av_log(c->fc, AV_LOG_ERROR, "Hit EOF while reading saio\n");
        av_freep(&encryption_index->auxiliary_offsets);
        return AVERROR_INVALIDDATA;
    }

    encryption_index->auxiliary_offsets_count = entry_count;

    if (encryption_index->auxiliary_info_sample_count) {
        return mov_parse_auxiliary_info(c, sc, pb, encryption_index);
    }

    return 0;
}

static int mov_read_pssh(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVEncryptionInitInfo *info;
    uint8_t **key_ids;
    AVStream *st;
    AVPacketSideData *old_side_data = NULL;
    uint8_t *side_data = NULL, *extra_data;
    size_t side_data_size = 0;
    int ret = 0;
    unsigned int version, kid_count, extra_data_size, alloc_size = 0;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    version = avio_r8(pb); /* version */
    avio_rb24(pb);  /* flags */

    info = av_encryption_init_info_alloc(/* system_id_size */ 16, /* num_key_ids */ 0,
                                         /* key_id_size */ 16, /* data_size */ 0);
    if (!info)
        return AVERROR(ENOMEM);

    if ((ret = ffio_read_size(pb, info->system_id, 16)) < 0) {
        av_log(c->fc, AV_LOG_ERROR, "Failed to read the system id\n");
        goto finish;
    }

    if (version > 0) {
        kid_count = avio_rb32(pb);
        if (kid_count >= INT_MAX / sizeof(*key_ids)) {
            ret = AVERROR(ENOMEM);
            goto finish;
        }

        for (unsigned int i = 0; i < kid_count && !pb->eof_reached; i++) {
            unsigned int min_kid_count = FFMIN(FFMAX(i + 1, 1024), kid_count);
            key_ids = av_fast_realloc(info->key_ids, &alloc_size,
                                      min_kid_count * sizeof(*key_ids));
            if (!key_ids) {
                ret = AVERROR(ENOMEM);
                goto finish;
            }
            info->key_ids = key_ids;

            info->key_ids[i] = av_mallocz(16);
            if (!info->key_ids[i]) {
                ret = AVERROR(ENOMEM);
                goto finish;
            }
            info->num_key_ids = i + 1;

            if ((ret = ffio_read_size(pb, info->key_ids[i], 16)) < 0) {
                av_log(c->fc, AV_LOG_ERROR, "Failed to read the key id\n");
                goto finish;
            }
        }

        if (pb->eof_reached) {
            av_log(c->fc, AV_LOG_ERROR, "Hit EOF while reading pssh\n");
            ret = AVERROR_INVALIDDATA;
            goto finish;
        }
    }

    extra_data_size = avio_rb32(pb);
    extra_data = av_malloc(extra_data_size);
    if (!extra_data) {
        ret = AVERROR(ENOMEM);
        goto finish;
    }
    ret = avio_read(pb, extra_data, extra_data_size);
    if (ret != extra_data_size) {
        av_free(extra_data);

        if (ret >= 0)
            ret = AVERROR_INVALIDDATA;
        goto finish;
    }

    av_freep(&info->data);  // malloc(0) may still allocate something.
    info->data = extra_data;
    info->data_size = extra_data_size;

    for (int i = 0; i < st->codecpar->nb_coded_side_data; i++)
        if (st->codecpar->coded_side_data[i].type == AV_PKT_DATA_ENCRYPTION_INIT_INFO)
            old_side_data = &st->codecpar->coded_side_data[i];

    // If there is existing initialization data, append the new record to it.
    if (old_side_data) {
        side_data      = old_side_data->data;
        side_data_size = old_side_data->size;
    }
    if (!old_side_data || side_data != c->pssh_side_data)
        c->pssh_side_data_allocated = 0;

    ret = av_encryption_init_info_append_side_data(&side_data, &side_data_size,
                                                   &c->pssh_side_data_allocated, info);
    if (ret < 0)
        goto finish;

    if (old_side_data) {
        old_side_data->data = side_data;
        old_side_data->size = side_data_size;
    } else if (!av_packet_side_data_add(&st->codecpar->coded_side_data,
                                        &st->codecpar->nb_coded_side_data,
                                        AV_PKT_DATA_ENCRYPTION_INIT_INFO,
                                        side_data, side_data_size, 0)) {
        av_free(side_data);
        ret = AVERROR(ENOMEM);
        goto finish;
    }
    c->pssh_side_data = side_data;

finish:
    av_encryption_init_info_free(info);
    return ret;
}

static int mov_read_schm(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    if (sc->pseudo_stream_id != 0) {
        av_log(c->fc, AV_LOG_ERROR, "schm boxes are only supported in first sample descriptor\n");
        return AVERROR_PATCHWELCOME;
    }

    if (atom.size < 8)
        return AVERROR_INVALIDDATA;

    avio_rb32(pb); /* version and flags */

    if (!sc->cenc.default_encrypted_sample) {
        sc->cenc.default_encrypted_sample = av_encryption_info_alloc(0, 16, 16);
        if (!sc->cenc.default_encrypted_sample) {
            return AVERROR(ENOMEM);
        }
    }

    sc->cenc.default_encrypted_sample->scheme = avio_rb32(pb);
    return 0;
}

static int mov_read_tenc(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    AVEncryptionInfo *info;
    unsigned int version, pattern, is_protected, iv_size;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];
    sc = st->priv_data;

    if (sc->pseudo_stream_id != 0) {
        av_log(c->fc, AV_LOG_ERROR, "tenc atom are only supported in first sample descriptor\n");
        return AVERROR_PATCHWELCOME;
    }

    if (!sc->cenc.default_encrypted_sample) {
        sc->cenc.default_encrypted_sample = av_encryption_info_alloc(0, 16, 16);
        if (!sc->cenc.default_encrypted_sample) {
            return AVERROR(ENOMEM);
        }
    }
    info = sc->cenc.default_encrypted_sample;

    if (atom.size < 24)
        return AVERROR_INVALIDDATA;

    version = avio_r8(pb); /* version */
    avio_rb24(pb); /* flags */

    avio_r8(pb); /* reserved */
    /* nibble-packed default_Crypt_Byte_Block and
     * default_Skip_Byte_Block */
    pattern = avio_r8(pb);
    is_protected = avio_r8(pb);
    iv_size = avio_r8(pb);

    if (version > 0) {
        info->crypt_byte_block = pattern >> 4;
        info->skip_byte_block = pattern & 0xf;
    }

    sc->cenc.default_is_protected = is_protected;
    if (iv_size != 0 && iv_size != 8 && iv_size != 16) {
        av_log(c->fc, AV_LOG_ERROR, "invalid per-sample IV size value\n");
        return AVERROR_INVALIDDATA;
    }
    sc->cenc.per_sample_iv_size = iv_size;
    if (avio_read(pb, info->key_id, 16) != 16) {
        av_log(c->fc, AV_LOG_ERROR, "failed to read the default key ID\n");
        return AVERROR_INVALIDDATA;
    }

    if (is_protected && !iv_size) {
        int constant_iv_size;
        if (atom.size < 25) {
            av_log(c->fc, AV_LOG_ERROR, "tenc atom too small for the constant IV size\n");
            return AVERROR_INVALIDDATA;
        }
        constant_iv_size = avio_r8(pb);
        if (constant_iv_size != 8 && constant_iv_size != 16) {
            av_log(c->fc, AV_LOG_ERROR, "invalid default_constant_IV_size in tenc atom\n");
            return AVERROR_INVALIDDATA;
        }
        if (atom.size < 25 + constant_iv_size) {
            av_log(c->fc, AV_LOG_ERROR, "tenc atom too small for the constant IV\n");
            return AVERROR_INVALIDDATA;
        }

        if (avio_read(pb, info->iv, constant_iv_size) != constant_iv_size) {
            av_log(c->fc, AV_LOG_ERROR, "failed to read the default IV\n");
            return AVERROR_INVALIDDATA;
        }
    }

    return 0;
}

static int mov_read_dfla(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVCodecParameters *par;
    int ret;

    if (c->fc->nb_streams < 1)
        return 0;
    if (atom.size > (1<<30))
        return AVERROR_INVALIDDATA;

    par = c->fc->streams[c->fc->nb_streams-1]->codecpar;
    ret = ff_isom_read_dfla(c->fc, par, pb, atom.size);
    if (ret < 0)
        return ret;

    par->sample_rate = ff_mov_audio_sample_rate(par);
    return 0;
}

static int get_key_from_kid(uint8_t* out, int len, MOVContext *c, AVEncryptionInfo *sample) {
    AVDictionaryEntry *key_entry_hex;
    char kid_hex[16*2+1];

    if (c->decryption_default_key && c->decryption_default_key_len != len) {
        av_log(c->fc, AV_LOG_ERROR, "invalid default decryption key length: got %d, expected %d\n", c->decryption_default_key_len, len);
        return -1;
    }

    if (!c->decryption_keys) {
        av_assert0(c->decryption_default_key);
        memcpy(out, c->decryption_default_key, len);
        return 0;
    }

    if (sample->key_id_size != 16) {
        av_log(c->fc, AV_LOG_ERROR, "invalid key ID size: got %u, expected 16\n", sample->key_id_size);
        return -1;
    }

    ff_data_to_hex(kid_hex, sample->key_id, 16, 1);
    key_entry_hex = av_dict_get(c->decryption_keys, kid_hex, NULL, AV_DICT_DONT_STRDUP_KEY|AV_DICT_DONT_STRDUP_VAL);
    if (!key_entry_hex) {
        if (!c->decryption_default_key) {
            av_log(c->fc, AV_LOG_ERROR, "unable to find KID %s\n", kid_hex);
            return -1;
        }
        memcpy(out, c->decryption_default_key, len);
        return 0;
    }
    if (strlen(key_entry_hex->value) != len*2) {
        return -1;
    }
    ff_hex_to_data(out, key_entry_hex->value);
    return 0;
}

static int cenc_scheme_decrypt(MOVContext *c, MOVStreamContext *sc, AVEncryptionInfo *sample, uint8_t *input, int size)
{
    int i, ret;
    int bytes_of_protected_data;
    uint8_t decryption_key[AES_CTR_KEY_SIZE];

    if (!sc->cenc.aes_ctr) {
        ret = get_key_from_kid(decryption_key, sizeof(decryption_key), c, sample);
        if (ret < 0) {
            return ret;
        }

        /* initialize the cipher */
        sc->cenc.aes_ctr = av_aes_ctr_alloc();
        if (!sc->cenc.aes_ctr) {
            return AVERROR(ENOMEM);
        }

        ret = av_aes_ctr_init(sc->cenc.aes_ctr, decryption_key);
        if (ret < 0) {
            return ret;
        }
    }

    av_aes_ctr_set_full_iv(sc->cenc.aes_ctr, sample->iv);

    if (!sample->subsample_count) {
        /* decrypt the whole packet */
        av_aes_ctr_crypt(sc->cenc.aes_ctr, input, input, size);
        return 0;
    }

    for (i = 0; i < sample->subsample_count; i++) {
        if (sample->subsamples[i].bytes_of_clear_data + (int64_t)sample->subsamples[i].bytes_of_protected_data > size) {
            av_log(c->fc, AV_LOG_ERROR, "subsample size exceeds the packet size left\n");
            return AVERROR_INVALIDDATA;
        }

        /* skip the clear bytes */
        input += sample->subsamples[i].bytes_of_clear_data;
        size -= sample->subsamples[i].bytes_of_clear_data;

        /* decrypt the encrypted bytes */

        bytes_of_protected_data = sample->subsamples[i].bytes_of_protected_data;
        av_aes_ctr_crypt(sc->cenc.aes_ctr, input, input, bytes_of_protected_data);

        input += bytes_of_protected_data;
        size -= bytes_of_protected_data;
    }

    if (size > 0) {
        av_log(c->fc, AV_LOG_ERROR, "leftover packet bytes after subsample processing\n");
        return AVERROR_INVALIDDATA;
    }

    return 0;
}

static int cbc1_scheme_decrypt(MOVContext *c, MOVStreamContext *sc, AVEncryptionInfo *sample, uint8_t *input, int size)
{
    int i, ret;
    int num_of_encrypted_blocks;
    uint8_t iv[16];
    uint8_t decryption_key[16];

    if (!sc->cenc.aes_ctx) {
        ret = get_key_from_kid(decryption_key, sizeof(decryption_key), c, sample);
        if (ret < 0) {
            return ret;
        }

        /* initialize the cipher */
        sc->cenc.aes_ctx = av_aes_alloc();
        if (!sc->cenc.aes_ctx) {
            return AVERROR(ENOMEM);
        }

        ret = av_aes_init(sc->cenc.aes_ctx, decryption_key, 16 * 8, 1);
        if (ret < 0) {
            return ret;
        }
    }

    memcpy(iv, sample->iv, 16);

    /* whole-block full sample encryption */
    if (!sample->subsample_count) {
        /* decrypt the whole packet */
        av_aes_crypt(sc->cenc.aes_ctx, input, input, size/16, iv, 1);
        return 0;
    }

    for (i = 0; i < sample->subsample_count; i++) {
        if (sample->subsamples[i].bytes_of_clear_data + (int64_t)sample->subsamples[i].bytes_of_protected_data > size) {
            av_log(c->fc, AV_LOG_ERROR, "subsample size exceeds the packet size left\n");
            return AVERROR_INVALIDDATA;
        }

        if (sample->subsamples[i].bytes_of_protected_data % 16) {
            av_log(c->fc, AV_LOG_ERROR, "subsample BytesOfProtectedData is not a multiple of 16\n");
            return AVERROR_INVALIDDATA;
        }

        /* skip the clear bytes */
        input += sample->subsamples[i].bytes_of_clear_data;
        size -= sample->subsamples[i].bytes_of_clear_data;

        /* decrypt the encrypted bytes */
        num_of_encrypted_blocks = sample->subsamples[i].bytes_of_protected_data/16;
        if (num_of_encrypted_blocks > 0) {
            av_aes_crypt(sc->cenc.aes_ctx, input, input, num_of_encrypted_blocks, iv, 1);
        }
        input += sample->subsamples[i].bytes_of_protected_data;
        size -= sample->subsamples[i].bytes_of_protected_data;
    }

    if (size > 0) {
        av_log(c->fc, AV_LOG_ERROR, "leftover packet bytes after subsample processing\n");
        return AVERROR_INVALIDDATA;
    }

    return 0;
}

static int cens_scheme_decrypt(MOVContext *c, MOVStreamContext *sc, AVEncryptionInfo *sample, uint8_t *input, int size)
{
    int i, ret, rem_bytes;
    uint8_t *data;
    uint8_t decryption_key[AES_CTR_KEY_SIZE];

    if (!sc->cenc.aes_ctr) {
        ret = get_key_from_kid(decryption_key, sizeof(decryption_key), c, sample);
        if (ret < 0) {
            return ret;
        }

        /* initialize the cipher */
        sc->cenc.aes_ctr = av_aes_ctr_alloc();
        if (!sc->cenc.aes_ctr) {
            return AVERROR(ENOMEM);
        }

        ret = av_aes_ctr_init(sc->cenc.aes_ctr, decryption_key);
        if (ret < 0) {
            return ret;
        }
    }

    av_aes_ctr_set_full_iv(sc->cenc.aes_ctr, sample->iv);

    /* whole-block full sample encryption */
    if (!sample->subsample_count) {
        /* decrypt the whole packet */
        av_aes_ctr_crypt(sc->cenc.aes_ctr, input, input, size);
        return 0;
    } else if (!sample->crypt_byte_block && !sample->skip_byte_block) {
        av_log(c->fc, AV_LOG_ERROR, "pattern encryption is not present in 'cens' scheme\n");
        return AVERROR_INVALIDDATA;
    }

    for (i = 0; i < sample->subsample_count; i++) {
        if (sample->subsamples[i].bytes_of_clear_data + (int64_t)sample->subsamples[i].bytes_of_protected_data > size) {
            av_log(c->fc, AV_LOG_ERROR, "subsample size exceeds the packet size left\n");
            return AVERROR_INVALIDDATA;
        }

        /* skip the clear bytes */
        input += sample->subsamples[i].bytes_of_clear_data;
        size -= sample->subsamples[i].bytes_of_clear_data;

        /* decrypt the encrypted bytes */
        data = input;
        rem_bytes = sample->subsamples[i].bytes_of_protected_data;
        while (rem_bytes > 0) {
            if (rem_bytes < 16*sample->crypt_byte_block) {
                break;
            }
            av_aes_ctr_crypt(sc->cenc.aes_ctr, data, data, 16*sample->crypt_byte_block);
            data += 16*sample->crypt_byte_block;
            rem_bytes -= 16*sample->crypt_byte_block;
            data += FFMIN(16*sample->skip_byte_block, rem_bytes);
            rem_bytes -= FFMIN(16*sample->skip_byte_block, rem_bytes);
        }
        input += sample->subsamples[i].bytes_of_protected_data;
        size -= sample->subsamples[i].bytes_of_protected_data;
    }

    if (size > 0) {
        av_log(c->fc, AV_LOG_ERROR, "leftover packet bytes after subsample processing\n");
        return AVERROR_INVALIDDATA;
    }

    return 0;
}

static void cbcs_decrypt_range(struct AVAES *aes, const AVEncryptionInfo *sample,
                               uint8_t *data, int size)
{
    uint8_t iv[16];

    memcpy(iv, sample->iv, sizeof(iv));
    if (!sample->skip_byte_block) {
        av_aes_crypt(aes, data, data, size / 16, iv, 1);
    } else if (sample->crypt_byte_block) {
        while (size >= 16) {
            int crypt_blocks = FFMIN(sample->crypt_byte_block, size / 16);
            int skip_bytes;

            av_aes_crypt(aes, data, data, crypt_blocks, iv, 1);
            size -= 16 * crypt_blocks;
            skip_bytes = FFMIN(16 * sample->skip_byte_block, size);
            data += 16 * crypt_blocks + skip_bytes;
            size -= skip_bytes;
        }
    }
}

static int cbcs_scheme_decrypt(MOVContext *c, MOVStreamContext *sc, AVEncryptionInfo *sample, uint8_t *input, int size)
{
    int i, ret;
    uint8_t decryption_key[16];

    if (!sc->cenc.aes_ctx) {
        ret = get_key_from_kid(decryption_key, sizeof(decryption_key), c, sample);
        if (ret < 0) {
            return ret;
        }

        /* initialize the cipher */
        sc->cenc.aes_ctx = av_aes_alloc();
        if (!sc->cenc.aes_ctx) {
            return AVERROR(ENOMEM);
        }

        ret = av_aes_init(sc->cenc.aes_ctx, decryption_key, 16 * 8, 1);
        if (ret < 0) {
            return ret;
        }
    }

    /* whole-block full sample encryption */
    if (!sample->subsample_count) {
        cbcs_decrypt_range(sc->cenc.aes_ctx, sample, input, size);
        return 0;
    }

    for (i = 0; i < sample->subsample_count; i++) {
        if (sample->subsamples[i].bytes_of_clear_data + (int64_t)sample->subsamples[i].bytes_of_protected_data > size) {
            av_log(c->fc, AV_LOG_ERROR, "subsample size exceeds the packet size left\n");
            return AVERROR_INVALIDDATA;
        }

        /* skip the clear bytes */
        input += sample->subsamples[i].bytes_of_clear_data;
        size -= sample->subsamples[i].bytes_of_clear_data;

        cbcs_decrypt_range(sc->cenc.aes_ctx, sample, input,
                           sample->subsamples[i].bytes_of_protected_data);
        input += sample->subsamples[i].bytes_of_protected_data;
        size -= sample->subsamples[i].bytes_of_protected_data;
    }

    if (size > 0) {
        av_log(c->fc, AV_LOG_ERROR, "leftover packet bytes after subsample processing\n");
        return AVERROR_INVALIDDATA;
    }

    return 0;
}

static int cenc_decrypt(MOVContext *c, MOVStreamContext *sc, AVEncryptionInfo *sample, uint8_t *input, int size)
{
    if (sample->scheme == MKBETAG('c','e','n','c') && !sample->crypt_byte_block && !sample->skip_byte_block) {
        return cenc_scheme_decrypt(c, sc, sample, input, size);
    } else if (sample->scheme == MKBETAG('c','b','c','1') && !sample->crypt_byte_block && !sample->skip_byte_block) {
        return cbc1_scheme_decrypt(c, sc, sample, input, size);
    } else if (sample->scheme == MKBETAG('c','e','n','s')) {
        return cens_scheme_decrypt(c, sc, sample, input, size);
    } else if (sample->scheme == MKBETAG('c','b','c','s')) {
        return cbcs_scheme_decrypt(c, sc, sample, input, size);
    } else {
        av_log(c->fc, AV_LOG_ERROR, "invalid encryption scheme\n");
        return AVERROR_INVALIDDATA;
    }
}

/* Return 1 if the packet data is left encrypted, AVERROR(EAGAIN) if the
 * sample cannot be decrypted and is skipped. */
static int cenc_filter(MOVContext *mov, MOVStreamContext *sc, AVPacket *pkt,
                       int sample_index)
{
    MOVEncryptionIndex *encryption_index = NULL;
    AVEncryptionInfo *encrypted_sample = NULL;
    int64_t encrypted_index = sample_index;
    uint8_t *side_data;
    size_t size;
    int ret;

    if (!sc->cenc.default_encrypted_sample)
        return 0;

    if (sample_index < sc->stbl_index_entries) {
        encryption_index = sc->cenc.encryption_index;
    } else {
        MOVFragmentStreamInfo *info = sample_index >= 0 &&
                                      sample_index < sc->cenc.sample_frags_count ?
                                      sc->cenc.sample_frags[sample_index] : NULL;
        if (info) {
            // Note this only supports encryption info in the first sample descriptor.
            if (info->stsd_id != 1)
                return 0;
            encrypted_index = sample_index - info->index_base;
            encryption_index = info->encryption_index;
        }
    }

    if (encryption_index && encryption_index->nb_encrypted_samples) {
        if (encrypted_index < 0 || encrypted_index >= encryption_index->nb_encrypted_samples) {
            av_log(mov->fc, AV_LOG_ERROR, "Incorrect number of samples in encryption info\n");
            return AVERROR_INVALIDDATA;
        }
        encrypted_sample = encryption_index->encrypted_samples[encrypted_index];
    } else if (encryption_index) {
        if (encryption_index->auxiliary_info_sample_count) {
            av_log(mov->fc, AV_LOG_ERROR, "saiz atom found without saio\n");
            return AVERROR_INVALIDDATA;
        }
        if (encryption_index->auxiliary_offsets_count) {
            av_log(mov->fc, AV_LOG_ERROR, "saio atom found without saiz\n");
            return AVERROR_INVALIDDATA;
        }
    }

    if (!encrypted_sample) {
        if (!sc->cenc.default_is_protected)
            return 0;
        if (sc->cenc.per_sample_iv_size) {
            const int keyed = mov->decryption_keys || mov->decryption_default_key;

            if (keyed && (mov->fc->error_recognition & AV_EF_EXPLODE)) {
                av_log(mov->fc, AV_LOG_ERROR,
                       "Missing per-sample encryption IV in stream %d\n", sc->ffindex);
                return AVERROR_INVALIDDATA;
            }
            if (!sc->cenc.missing_iv_warned) {
                av_log(mov->fc, keyed ? AV_LOG_ERROR : AV_LOG_WARNING,
                       "Missing per-sample encryption IV in stream %d, samples are %s\n",
                       sc->ffindex, keyed ? "skipped" : "returned as stored");
                sc->cenc.missing_iv_warned = 1;
            }
            /* No encryption info: there is no IV to give. */
            return keyed ? AVERROR(EAGAIN) : 1;
        }
        encrypted_sample = sc->cenc.default_encrypted_sample;
    }

    if (mov->decryption_keys || mov->decryption_default_key)
        return cenc_decrypt(mov, sc, encrypted_sample, pkt->data, pkt->size);

    side_data = av_encryption_info_add_side_data(encrypted_sample, &size);
    if (!side_data)
        return AVERROR(ENOMEM);
    ret = av_packet_add_side_data(pkt, AV_PKT_DATA_ENCRYPTION_INFO, side_data, size);
    if (ret < 0) {
        av_free(side_data);
        return ret;
    }
    return 1;
}

static int mov_read_dops(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    const int OPUS_SEEK_PREROLL_MS = 80;
    int ret;
    AVStream *st;
    size_t size;
    uint16_t pre_skip;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    if ((uint64_t)atom.size > (1<<30) || atom.size < 11 || st->codecpar->extradata)
        return AVERROR_INVALIDDATA;

    /* Check OpusSpecificBox version. */
    if (avio_r8(pb) != 0) {
        av_log(c->fc, AV_LOG_ERROR, "unsupported OpusSpecificBox version\n");
        return AVERROR_INVALIDDATA;
    }

    /* OpusSpecificBox size plus magic for Ogg OpusHead header. */
    size = atom.size + 8;

    if ((ret = ff_alloc_extradata(st->codecpar, size)) < 0)
        return ret;

    AV_WL32A(st->codecpar->extradata, MKTAG('O','p','u','s'));
    AV_WL32A(st->codecpar->extradata + 4, MKTAG('H','e','a','d'));
    AV_WB8(st->codecpar->extradata + 8, 1); /* OpusHead version */
    if ((ret = ffio_read_size(pb, st->codecpar->extradata + 9, size - 9)) < 0) {
        av_freep(&st->codecpar->extradata);
        st->codecpar->extradata_size = 0;
        return ret;
    }

    /* OpusSpecificBox is stored in big-endian, but OpusHead is
       little-endian; aside from the preceding magic and version they're
       otherwise currently identical.  Data after output gain at offset 16
       doesn't need to be bytewapped. */
    pre_skip = AV_RB16A(st->codecpar->extradata + 10);
    AV_WL16A(st->codecpar->extradata + 10, pre_skip);
    AV_WL32A(st->codecpar->extradata + 12, AV_RB32A(st->codecpar->extradata + 12));
    AV_WL16A(st->codecpar->extradata + 16, AV_RB16A(st->codecpar->extradata + 16));

    st->codecpar->initial_padding = pre_skip;
    st->codecpar->seek_preroll =
        av_rescale_q(OPUS_SEEK_PREROLL_MS, (AVRational){1, 1000},
                     (AVRational){1, OPUS_TIMESTAMP_RATE});

    return 0;
}

static int mov_read_dmlp(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    unsigned format_info;
    int channel_assignment, channel_assignment1, channel_assignment2;
    int ratebits;
    uint64_t chmask;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    if (atom.size < 10)
        return AVERROR_INVALIDDATA;

    format_info = avio_rb32(pb);

    ratebits            = (format_info >> 28) & 0xF;
    channel_assignment1 = (format_info >> 15) & 0x1F;
    channel_assignment2 = format_info & 0x1FFF;
    if (channel_assignment2)
        channel_assignment = channel_assignment2;
    else
        channel_assignment = channel_assignment1;

    st->codecpar->frame_size = 40 << (ratebits & 0x7);
    st->codecpar->sample_rate = mlp_samplerate(ratebits);

    av_channel_layout_uninit(&st->codecpar->ch_layout);
    chmask = truehd_layout(channel_assignment);
    av_channel_layout_from_mask(&st->codecpar->ch_layout, chmask);

    return 0;
}

static int mov_read_dvcc_dvvc(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    uint8_t buf[ISOM_DVCC_DVVC_SIZE];
    int ret;
    int64_t read_size = atom.size;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    // At most 24 bytes
    read_size = FFMIN(read_size, ISOM_DVCC_DVVC_SIZE);

    if ((ret = ffio_read_size(pb, buf, read_size)) < 0)
        return ret;

    return ff_isom_parse_dvcc_dvvc(c->fc, st, buf, read_size);
}

static int mov_read_hvce(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    AVPacketSideData *sd;
    int ret;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams - 1];

    if (atom.size < 23 || atom.size > INT_MAX - AV_INPUT_BUFFER_PADDING_SIZE)
        return AVERROR_INVALIDDATA;

    sd = av_packet_side_data_new(&st->codecpar->coded_side_data,
                                 &st->codecpar->nb_coded_side_data,
                                 AV_PKT_DATA_HEVC_CONF,
                                 atom.size, 0);
    if (!sd)
        return AVERROR(ENOMEM);

    ret = ffio_read_size(pb, sd->data, atom.size);
    if (ret < 0) {
        av_packet_side_data_remove(st->codecpar->coded_side_data,
                                   &st->codecpar->nb_coded_side_data,
                                   AV_PKT_DATA_HEVC_CONF);
        return ret;
    }

    return 0;
}

static int mov_read_lhvc(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    uint8_t *buf;
    int ret, old_size, num_arrays;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    if (!st->codecpar->extradata_size)
        // TODO: handle lhvC when present before hvcC
        return 0;

    if (atom.size < 6 || st->codecpar->extradata_size < 23 ||
        atom.size > INT_MAX - AV_INPUT_BUFFER_PADDING_SIZE) {
        return AVERROR_INVALIDDATA;
    }

    buf = av_malloc(atom.size + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!buf)
        return AVERROR(ENOMEM);
    memset(buf + atom.size, 0, AV_INPUT_BUFFER_PADDING_SIZE);

    ret = ffio_read_size(pb, buf, atom.size);
    if (ret < 0) {
        av_free(buf);
        av_log(c->fc, AV_LOG_WARNING, "lhvC atom truncated\n");
        return 0;
    }

    num_arrays = buf[5];
    old_size = st->codecpar->extradata_size;
    atom.size -= 8 /* account for mov_realloc_extradata offsetting */
               + 6 /* lhvC bytes before the arrays*/;

    ret = mov_realloc_extradata(st->codecpar, atom);
    if (ret < 0) {
        av_free(buf);
        return ret;
    }

    st->codecpar->extradata[22] += num_arrays;
    memcpy(st->codecpar->extradata + old_size, buf + 6, atom.size + 8);

    st->disposition |= AV_DISPOSITION_MULTILAYER;

    av_free(buf);
    return 0;
}

static int mov_read_kind(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVFormatContext *ctx = c->fc;
    AVStream *st = NULL;
    AVBPrint scheme_buf, value_buf;
    int64_t scheme_str_len = 0, value_str_len = 0;
    int version, flags, ret = AVERROR_BUG;
    int64_t size = atom.size;

    if (atom.size < 6)
        // 4 bytes for version + flags, 2x 1 byte for null
        return AVERROR_INVALIDDATA;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams-1];

    version = avio_r8(pb);
    flags   = avio_rb24(pb);
    size   -= 4;

    if (version != 0 || flags != 0) {
        av_log(ctx, AV_LOG_ERROR,
               "Unsupported 'kind' box with version %d, flags: %x",
               version, flags);
        return AVERROR_INVALIDDATA;
    }

    av_bprint_init(&scheme_buf, 0, AV_BPRINT_SIZE_UNLIMITED);
    av_bprint_init(&value_buf,  0, AV_BPRINT_SIZE_UNLIMITED);

    if ((scheme_str_len = ff_read_string_to_bprint_overwrite(pb, &scheme_buf,
                                                             size)) < 0) {
        ret = scheme_str_len;
        goto cleanup;
    }

    if (scheme_str_len + 1 >= size) {
        // we need to have another string, even if nullptr.
        // we check with + 1 since we expect that if size was not hit,
        // an additional null was read.
        ret = AVERROR_INVALIDDATA;
        goto cleanup;
    }

    size -= scheme_str_len + 1;

    if ((value_str_len = ff_read_string_to_bprint_overwrite(pb, &value_buf,
                                                            size)) < 0) {
        ret = value_str_len;
        goto cleanup;
    }

    if (value_str_len == size) {
        // in case of no trailing null, box is not valid.
        ret = AVERROR_INVALIDDATA;
        goto cleanup;
    }

    av_log(ctx, AV_LOG_TRACE,
           "%s stream %d KindBox(scheme: %s, value: %s)\n",
           av_get_media_type_string(st->codecpar->codec_type),
           st->index,
           scheme_buf.str, value_buf.str);

    for (int i = 0; ff_mov_track_kind_table[i].scheme_uri; i++) {
        const struct MP4TrackKindMapping map = ff_mov_track_kind_table[i];
        if (!av_strstart(scheme_buf.str, map.scheme_uri, NULL))
            continue;

        for (int j = 0; map.value_maps[j].disposition; j++) {
            const struct MP4TrackKindValueMapping value_map = map.value_maps[j];
            if (!av_strstart(value_buf.str, value_map.value, NULL))
                continue;

            st->disposition |= value_map.disposition;
        }
    }

    ret = 0;

cleanup:

    av_bprint_finalize(&scheme_buf, NULL);
    av_bprint_finalize(&value_buf,  NULL);

    return ret;
}

static int mov_read_SA3D(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    AVChannelLayout ch_layout = { 0 };
    int ret, i, version, type;
    int ambisonic_order, channel_order, normalization, channel_count;
    int ambi_channels, non_diegetic_channels;

    if (c->fc->nb_streams < 1)
        return 0;

    st = c->fc->streams[c->fc->nb_streams - 1];

    if (atom.size < 16) {
        av_log(c->fc, AV_LOG_ERROR, "SA3D audio box too small\n");
        return AVERROR_INVALIDDATA;
    }

    version = avio_r8(pb);
    if (version) {
        av_log(c->fc, AV_LOG_WARNING, "Unsupported SA3D box version %d\n", version);
        return 0;
    }

    type = avio_r8(pb);
    if (type & 0x7f) {
        av_log(c->fc, AV_LOG_WARNING,
               "Unsupported ambisonic type %d\n", type & 0x7f);
        return 0;
    }
    non_diegetic_channels = (type >> 7) * 2; // head_locked_stereo

    ambisonic_order = avio_rb32(pb);

    channel_order = avio_r8(pb);
    if (channel_order) {
        av_log(c->fc, AV_LOG_WARNING,
               "Unsupported channel_order %d\n", channel_order);
        return 0;
    }

    normalization = avio_r8(pb);
    if (normalization) {
        av_log(c->fc, AV_LOG_WARNING,
               "Unsupported normalization %d\n", normalization);
        return 0;
    }

    channel_count = avio_rb32(pb);
    if (ambisonic_order < 0 || ambisonic_order > 31 ||
        channel_count != ((ambisonic_order + 1LL) * (ambisonic_order + 1LL) +
                           non_diegetic_channels)) {
        av_log(c->fc, AV_LOG_ERROR,
               "Invalid number of channels (%d / %d)\n",
               channel_count, ambisonic_order);
        return 0;
    }
    ambi_channels = channel_count - non_diegetic_channels;

    ret = av_channel_layout_custom_init(&ch_layout, channel_count);
    if (ret < 0)
        return 0;

    for (i = 0; i < channel_count; i++) {
        unsigned channel = avio_rb32(pb);

        if (channel >= channel_count) {
            av_log(c->fc, AV_LOG_ERROR, "Invalid channel index (%d / %d)\n",
                   channel, ambisonic_order);
            av_channel_layout_uninit(&ch_layout);
            return 0;
        }
        if (channel >= ambi_channels)
            ch_layout.u.map[i].id = channel - ambi_channels;
        else
            ch_layout.u.map[i].id = AV_CHAN_AMBISONIC_BASE + channel;
    }

    ret = av_channel_layout_retype(&ch_layout, 0, AV_CHANNEL_LAYOUT_RETYPE_FLAG_CANONICAL);
    if (ret < 0) {
        av_channel_layout_uninit(&ch_layout);
        return 0;
    }

    av_channel_layout_uninit(&st->codecpar->ch_layout);
    st->codecpar->ch_layout = ch_layout;

    return 0;
}

static int mov_read_SAND(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    int version;

    if (c->fc->nb_streams < 1)
        return 0;

    st = c->fc->streams[c->fc->nb_streams - 1];

    if (atom.size < 5) {
        av_log(c->fc, AV_LOG_ERROR, "Empty SAND audio box\n");
        return AVERROR_INVALIDDATA;
    }

    version = avio_r8(pb);
    if (version) {
        av_log(c->fc, AV_LOG_WARNING, "Unsupported SAND box version %d\n", version);
        return 0;
    }

    st->disposition |= AV_DISPOSITION_NON_DIEGETIC;

    return 0;
}

static int rb_size(AVIOContext *pb, int64_t *value, int size)
{
    if (size == 0)
        *value = 0;
    else if (size == 1)
        *value = avio_r8(pb);
    else if (size == 2)
        *value = avio_rb16(pb);
    else if (size == 4)
        *value = avio_rb32(pb);
    else if (size == 8) {
        *value = avio_rb64(pb);
        if (*value < 0)
            return -1;
    } else
        return -1;
    return size;
}

static int mov_read_auxc(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVBPrint aux_type;
    HEIFItem *item;

    avio_r8(pb);  /* version */
    avio_rb24(pb);  /* flags */

    av_bprint_init(&aux_type, 0, AV_BPRINT_SIZE_AUTOMATIC);
    ff_read_string_to_bprint_overwrite(pb, &aux_type, atom.size - 4);

    av_log(c->fc, AV_LOG_TRACE, "auxC: item_id %d, aux_type %s\n",
           c->cur_item_id, aux_type.str);

    item = get_heif_item(c, c->cur_item_id);
    if (item) {
        if ((av_stristr(aux_type.str, "hdrgainmap")))
            item->is_gainmap = 1;
        else if (strstr(aux_type.str, "urn:mpeg:hevc:2015:auxid:1") ||
                 strstr(aux_type.str, "urn:mpeg:mpegB:cicp:systems:auxiliary:alpha"))
            item->is_alpha = 1;
    }
    return 0;
}

static int mov_read_pitm(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    avio_rb32(pb);  // version & flags.
    c->primary_item_id = avio_rb16(pb);
    av_log(c->fc, AV_LOG_TRACE, "pitm: primary_item_id %d\n", c->primary_item_id);
    return atom.size;
}

static int mov_read_idat(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    c->idat_offset = avio_tell(pb);
    c->idat_size = atom.size;
    return 0;
}

static int mov_read_iloc(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    HEIFItem **heif_item;
    int version, offset_size, length_size, base_offset_size, index_size;
    int item_count, extent_count;
    int64_t base_offset, extent_offset, extent_length;
    int64_t atom_start, remaining;
    uint8_t value;

    if (c->found_iloc) {
        av_log(c->fc, AV_LOG_INFO, "Duplicate iloc box found\n");
        return 0;
    }

    atom_start = avio_tell(pb);
    version = avio_r8(pb);
    avio_rb24(pb);  // flags.

    value = avio_r8(pb);
    offset_size = (value >> 4) & 0xF;
    length_size = value & 0xF;
    value = avio_r8(pb);
    base_offset_size = (value >> 4) & 0xF;
    index_size = !version ? 0 : (value & 0xF);
    if (index_size) {
        avpriv_report_missing_feature(c->fc, "iloc: index_size != 0");
        return AVERROR_PATCHWELCOME;
    }
    item_count = (version < 2) ? avio_rb16(pb) : avio_rb32(pb);

    if (item_count > atom.size)
        return AVERROR_INVALIDDATA;

    heif_item = av_realloc_array(c->heif_item, FFMAX(item_count, c->nb_heif_item), sizeof(*c->heif_item));
    if (!heif_item)
        return AVERROR(ENOMEM);
    c->heif_item = heif_item;
    if (item_count > c->nb_heif_item)
        memset(&c->heif_item[c->nb_heif_item], 0,
               sizeof(*c->heif_item) * (item_count - c->nb_heif_item));
    c->nb_heif_item = FFMAX(c->nb_heif_item, item_count);

    av_log(c->fc, AV_LOG_TRACE, "iloc: item_count %d\n", item_count);
    for (int i = 0; i < item_count; i++) {
        HEIFItem *item = NULL;
        int item_id = (version < 2) ? avio_rb16(pb) : avio_rb32(pb);
        int offset_type = (version > 0) ? avio_rb16(pb) & 0xf : 0;
        int j;

        if (avio_feof(pb))
            return AVERROR_INVALIDDATA;
        if (offset_type > 1) {
            avpriv_report_missing_feature(c->fc, "iloc offset type %d", offset_type);
            return AVERROR_PATCHWELCOME;
        }

        avio_rb16(pb);  // data_reference_index.
        if (rb_size(pb, &base_offset, base_offset_size) < 0)
            return AVERROR_INVALIDDATA;
        extent_count = avio_rb16(pb);
        // Each extent takes at least offset_size + length_size bytes; bound
        // the count by the remaining box bytes so anomalous input cannot
        // drive an unreasonably long extent loop. Zero field sizes carry no
        // per-extent fields, so only a single extent with implied offset and
        // length (ISO/IEC 14496-12 8.11.3.1) is representable. Subtracting
        // the consumed bytes from atom.size instead of forming the absolute
        // box end keeps the computation representable for extended sizes.
        remaining = atom.size - (avio_tell(pb) - atom_start);
        if (extent_count > (offset_size + length_size
                            ? remaining / (offset_size + length_size) : 1))
            return AVERROR_INVALIDDATA;

        for (j = 0; j < c->nb_heif_item; j++) {
            item = c->heif_item[j];
            if (!item)
                item = c->heif_item[j] = av_mallocz(sizeof(*item));
            else if (item->item_id != item_id)
                continue;
            break;
        }
        if (!item)
            return AVERROR(ENOMEM);
        if (j == c->nb_heif_item)
            return AVERROR_INVALIDDATA;

        item->item_id = item_id;

        if (offset_type == 1)
            item->is_idat_relative = 1;

        av_freep(&item->extents);
        item->nb_extents = 0;
        // A repeated item_id replaces its extents; a stale implied-length
        // flag would overwrite the replacement's explicit length during
        // resolution.
        item->has_implied_length = 0;

        for (int k = 0; k < extent_count; k++) {
            HEIFItemExtent *extents, *last;
            int merged;

            if (rb_size(pb, &extent_offset, offset_size) < 0 ||
                rb_size(pb, &extent_length, length_size) < 0 ||
                base_offset > INT64_MAX - extent_offset)
                return AVERROR_INVALIDDATA;
            extent_offset += base_offset;

            if (!extent_length) {
                // ISO/IEC 14496-12 8.11.3.1/8.11.3.3: a zero extent length
                // means the extent runs to the end of the referenced container.
                // Only the last extent may carry that implied length; it is
                // resolved once iloc parsing is done, since the container size
                // (in particular the idat box size) is not known yet.
                if (k != extent_count - 1)
                    return AVERROR_INVALIDDATA;
                item->has_implied_length = 1;
            }

            last = item->nb_extents ? &item->extents[item->nb_extents - 1] : NULL;
            merged = 0;
            if (last) {
                // The contiguity test below adds last->offset and last->length;
                // that sum must be validated for overflow first.
                if (last->length > INT64_MAX - last->offset)
                    return AVERROR_INVALIDDATA;
                merged = last->offset + last->length == extent_offset;
            }

            // Contiguous extents are merged so that a single-extent item and a
            // contiguous multi-extent item both normalize to one segment.
            if (merged) {
                if (extent_length > INT64_MAX - last->length)
                    return AVERROR_INVALIDDATA;
                last->length += extent_length;
            } else {
                extents = av_realloc_array(item->extents, item->nb_extents + 1, sizeof(*item->extents));
                if (!extents)
                    return AVERROR(ENOMEM);
                item->extents = extents;
                item->extents[item->nb_extents].offset = extent_offset;
                item->extents[item->nb_extents].length = extent_length;
                item->nb_extents++;
            }
            av_log(c->fc, AV_LOG_TRACE, "iloc: item_idx %d, item->item_id %d, offset_type %d, "
                                        "extent_offset %"PRId64", extent_length %"PRId64"\n",
                   i, item->item_id, offset_type, extent_offset, extent_length);
        }
        if (!item->nb_extents) {
            // Degenerate case (no extents or only zero-length ones): keep the
            // pre-multi-extent behavior with a single zero-length extent
            // anchored at base_offset.
            item->extents = av_mallocz(sizeof(*item->extents));
            if (!item->extents)
                return AVERROR(ENOMEM);
            item->extents[0].offset = base_offset;
            item->extents[0].length = 0;
            item->nb_extents = 1;
        }
    }

    c->found_iloc = 1;
    return atom.size;
}

static int mov_read_infe(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    HEIFItem *item = NULL;
    AVBPrint item_name;
    int64_t size = atom.size;
    uint32_t item_type;
    int item_id;
    int i, version, flags, ret;

    version = avio_r8(pb);
    flags = avio_rb24(pb);
    size -= 4;
    if (size < 0)
        return AVERROR_INVALIDDATA;

    if (version < 2) {
        avpriv_report_missing_feature(c->fc, "infe version < 2");
        avio_skip(pb, size);
        return 1;
    }

    item_id = version > 2 ? avio_rb32(pb) : avio_rb16(pb);
    avio_rb16(pb); // item_protection_index
    item_type = avio_rl32(pb);
    size -= 8;
    if (size < 1)
        return AVERROR_INVALIDDATA;

    av_bprint_init(&item_name, 0, AV_BPRINT_SIZE_UNLIMITED);
    ret = ff_read_string_to_bprint_overwrite(pb, &item_name, size);
    if (ret < 0) {
        av_bprint_finalize(&item_name, NULL);
        return ret;
    }

    av_log(c->fc, AV_LOG_TRACE, "infe: item_id %d, item_type %s, item_name %s\n",
           item_id, av_fourcc2str(item_type), item_name.str);

    size -= ret + 1;
    if (size > 0)
        avio_skip(pb, size);

    for (i = 0; i < c->nb_heif_item; i++) {
        item = c->heif_item[i];
        if (!item)
            item = c->heif_item[i] = av_mallocz(sizeof(*item));
        else if (item->item_id != item_id)
            continue;
        break;
    }
    if (!item) {
        av_bprint_finalize(&item_name, NULL);
        return AVERROR(ENOMEM);
    }
    if (i == c->nb_heif_item || item->st) {
        av_bprint_finalize(&item_name, NULL);
        return AVERROR_INVALIDDATA;
    }

    av_freep(&item->name);
    av_bprint_finalize(&item_name, ret ? &item->name : NULL);
    item->item_id = item_id;
    item->type    = item_type;
    item->flags   = flags;

    switch (item_type) {
    case MKTAG('a','v','0','1'):
    case MKTAG('j','p','e','g'):
    case MKTAG('h','v','c','1'):
        ret = heif_add_stream(c, item);
        if (ret < 0)
            return ret;
        break;
    }

    return 0;
}

static int mov_read_iinf(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    HEIFItem **heif_item;
    int entry_count;
    int version, got_stream = 0, ret, i;

    if (c->found_iinf) {
        av_log(c->fc, AV_LOG_WARNING, "Duplicate iinf box found\n");
        return 0;
    }

    version = avio_r8(pb);
    avio_rb24(pb);  // flags.
    entry_count = version ? avio_rb32(pb) : avio_rb16(pb);

    if (entry_count > atom.size)
        return AVERROR_INVALIDDATA;

    /* account for the version/flags/entry_count fields already consumed,
     * so the per-entry loop below can bound each infe box by what is
     * actually left in this iinf box, the same way mov_read_iprp() bounds
     * ipco/ipma entries by the remaining iprp size. */
    atom.size -= version ? 8 : 6;
    if (atom.size < 0)
        return AVERROR_INVALIDDATA;

    heif_item = av_realloc_array(c->heif_item, FFMAX(entry_count, c->nb_heif_item), sizeof(*c->heif_item));
    if (!heif_item)
        return AVERROR(ENOMEM);
    c->heif_item = heif_item;
    if (entry_count > c->nb_heif_item)
        memset(&c->heif_item[c->nb_heif_item], 0,
               sizeof(*c->heif_item) * (entry_count - c->nb_heif_item));
    c->nb_heif_item = FFMAX(c->nb_heif_item, entry_count);

    for (i = 0; i < entry_count; i++) {
        MOVAtom infe;

        infe.size = avio_rb32(pb);
        infe.type = avio_rl32(pb);
        if (avio_feof(pb) || infe.size < 8 || infe.size > atom.size ||
            infe.type != MKTAG('i','n','f','e')) {
            ret = AVERROR_INVALIDDATA;
            goto fail;
        }

        atom.size -= infe.size;
        infe.size -= 8;

        ret = mov_read_infe(c, pb, infe);
        if (ret < 0)
            goto fail;
        if (!ret)
            got_stream = 1;
    }

    c->found_iinf = got_stream;
    return 0;
fail:
    for (; i >= 0; i--) {
        HEIFItem *item = c->heif_item[i];

        if (!item)
            continue;

        av_freep(&item->name);
    }
    return ret;
}

static int mov_read_iref_dimg_tmap(MOVContext *c, AVIOContext *pb,
                                   HEIFItem *item, int version, int entries)
{
    HEIFGroup *tmap = av_realloc_array(c->heif_group, c->nb_heif_group + 1U,
                                       sizeof(*c->heif_group));
    int ret;

    if (!tmap)
        return AVERROR(ENOMEM);
    c->heif_group = tmap;

    if (entries != 2) {
        avpriv_report_missing_feature(c->fc, "Derived image item of type %s with an "
                                             "item reference count other than 2",
                                      av_fourcc2str(item->type));
        return 0;
    }

    tmap = &tmap[c->nb_heif_group];

    tmap->item_idx_list = NULL; // Not needed
    tmap->item_id_list = av_malloc_array(entries, sizeof(*tmap->item_id_list));
    tmap->item_list = av_calloc(entries, sizeof(*tmap->item_list));
    if (!tmap->item_id_list || !tmap->item_list) {
        ret = AVERROR(ENOMEM);
        goto fail;
    }

    /* 'to' item ids */
    for (int i = 0; i < entries; i++) {
        tmap->item_id_list[i] = version ? avio_rb32(pb) : avio_rb16(pb);

        if (avio_feof(pb)) {
            ret = AVERROR_INVALIDDATA;
            goto fail;
        }
    }

    tmap->nb_items = entries;
    tmap->item = item;
    ++c->nb_heif_group;

    return 0;
fail:
    av_freep(&tmap->item_id_list);
    av_freep(&tmap->item_list);

    return ret;
}

static int mov_read_iref_dimg_grid(MOVContext *c, AVIOContext *pb,
                                   HEIFItem *item, int version, int entries)
{
    HEIFGroup *grid = av_realloc_array(c->heif_group, c->nb_heif_group + 1U,
                                       sizeof(*c->heif_group));
    int ret;

    if (!grid)
        return AVERROR(ENOMEM);
    c->heif_group = grid;
    grid = &grid[c->nb_heif_group];

    grid->item_id_list = av_malloc_array(entries, sizeof(*grid->item_id_list));
    grid->item_idx_list = av_calloc(entries, sizeof(*grid->item_idx_list));
    grid->item_list = av_calloc(entries, sizeof(*grid->item_list));
    if (!grid->item_id_list || !grid->item_list || !grid->item_idx_list) {
        ret = AVERROR(ENOMEM);
        goto fail;
    }
    /* 'to' item ids */
    for (int i = 0; i < entries; i++) {
        grid->item_id_list[i] = version ? avio_rb32(pb) : avio_rb16(pb);

        if (avio_feof(pb)) {
            ret = AVERROR_INVALIDDATA;
            goto fail;
        }
    }

    grid->nb_items = entries;
    grid->item = item;
    ++c->nb_heif_group;

    return 0;
fail:
    av_freep(&grid->item_id_list);
    av_freep(&grid->item_idx_list);
    av_freep(&grid->item_list);

    return ret;
}

static int mov_read_iref_dimg(MOVContext *c, AVIOContext *pb, int version,
                              uint32_t size)
{
    HEIFItem *item = NULL;
    int entries;
    int item_id_size = version ? 4 : 2;
    int from_item_id = version ? avio_rb32(pb) : avio_rb16(pb);
    int ret;

    for (int i = 0; i < c->nb_heif_group; i++) {
        if (c->heif_group[i].item->item_id == from_item_id) {
            av_log(c->fc, AV_LOG_ERROR, "More than one 'dimg' box "
                                        "referencing the same Derived Image item\n");
            return AVERROR_INVALIDDATA;
        }
    }
    for (int i = 0; i < c->nb_heif_item; i++) {
        if (!c->heif_item[i] || c->heif_item[i]->item_id != from_item_id)
            continue;
        item = c->heif_item[i];

        switch (item->type) {
        case MKTAG('g','r','i','d'):
        case MKTAG('i','o','v','l'):
        case MKTAG('t','m','a','p'):
            break;
        default:
            avpriv_report_missing_feature(c->fc, "Derived Image item of type %s",
                                          av_fourcc2str(item->type));
            return 0;
        }
        break;
    }
    if (!item) {
        av_log(c->fc, AV_LOG_ERROR, "Missing derived image information\n");
        return AVERROR_INVALIDDATA;
    }

    entries = avio_rb16(pb);
    if (!entries) {
        av_log(c->fc, AV_LOG_ERROR,
               "Derived image item references no input images\n");
        return AVERROR_INVALIDDATA;
    }
    if ((int64_t)entries * item_id_size > (int64_t)size - item_id_size - 2) {
        av_log(c->fc, AV_LOG_ERROR, "iref dimg entry count %d exceeds the sub-box size\n",
               entries);
        return AVERROR_INVALIDDATA;
    }

    av_log(c->fc, AV_LOG_TRACE, "dimg: from_item_id %d, entries %d\n",
           from_item_id, entries);

    switch (item->type) {
    case MKTAG('g','r','i','d'):
    case MKTAG('i','o','v','l'):
        ret = mov_read_iref_dimg_grid(c, pb, item, version, entries);
        break;
    case MKTAG('t','m','a','p'):
        ret = mov_read_iref_dimg_tmap(c, pb, item, version, entries);
        break;
    default:
        av_unreachable("item->type should have been checked above");
    }

    return ret;
}

static int mov_read_iref_cdsc(MOVContext *c, AVIOContext *pb, uint32_t type,
                              int version, uint32_t size)
{
    HEIFItem *from_item = NULL;
    int entries;
    int item_id_size = version ? 4 : 2;
    int from_item_id = version ? avio_rb32(pb) : avio_rb16(pb);
    const HEIFItemRef ref = { type, from_item_id };

    from_item = get_heif_item(c, from_item_id);
    if (!from_item) {
        av_log(c->fc, AV_LOG_ERROR, "Missing stream referenced by %s iref\n",
               av_fourcc2str(type));
        return AVERROR_INVALIDDATA;
    }

    entries = avio_rb16(pb);
    if ((int64_t)entries * item_id_size > (int64_t)size - item_id_size - 2) {
        av_log(c->fc, AV_LOG_ERROR, "iref %s entry count %d exceeds the sub-box size\n",
               av_fourcc2str(type), entries);
        return AVERROR_INVALIDDATA;
    }
    /* 'to' item ids */
    for (int i = 0; i < entries; i++) {
        HEIFItem *item = get_heif_item(c, version ? avio_rb32(pb) : avio_rb16(pb));

        if (avio_feof(pb))
            return AVERROR_INVALIDDATA;

        if (!item) {
            av_log(c->fc, AV_LOG_WARNING, "Missing stream referenced by %s item\n",
                   av_fourcc2str(type));
            continue;
        }

        if (!av_dynarray2_add((void **)&item->iref_from_list, &item->nb_iref_from_list,
                              sizeof(*item->iref_from_list), (const uint8_t *)&ref))
            return AVERROR(ENOMEM);
    }

    av_log(c->fc, AV_LOG_TRACE, "%s: from_item_id %d, entries %d\n",
           av_fourcc2str(type), from_item_id, entries);

    return 0;
}

static int mov_read_iref_auxl(MOVContext *c, AVIOContext *pb, uint32_t type,
                              int version, uint32_t size)
{
    HEIFItem *from_item = NULL;
    int entries;
    unsigned from_item_id = version ? avio_rb32(pb) : avio_rb16(pb);

    from_item = get_heif_item(c, from_item_id);
    if (!from_item) {
        av_log(c->fc, AV_LOG_ERROR, "Missing item referenced by %s iref\n",
               av_fourcc2str(type));
        return AVERROR_INVALIDDATA;
    }

    entries = avio_rb16(pb);
    if (entries != 1) {
        avpriv_report_missing_feature(c->fc, "%s iref with an item reference "
                                             "count other than 1",
                                      av_fourcc2str(type));
        return 0;
    }

    /* 'to' item ids */
    for (int i = 0; i < entries; i++) {
        unsigned to_item_id = version ? avio_rb32(pb) : avio_rb16(pb);
        const HEIFItemRef ref = { type, to_item_id };
        HEIFItem *item = get_heif_item(c, to_item_id);

        if (avio_feof(pb))
            return AVERROR_INVALIDDATA;

        if (!item) {
            av_log(c->fc, AV_LOG_WARNING, "Missing item referenced by %s iref\n",
                   av_fourcc2str(type));
            continue;
        }

        if (!av_dynarray2_add((void **)&from_item->iref_to_list, &from_item->nb_iref_to_list,
                              sizeof(*from_item->iref_to_list), (const uint8_t *)&ref))
             return AVERROR(ENOMEM);
    }

    av_log(c->fc, AV_LOG_TRACE, "%s: from_item_id %d, entries %d\n",
           av_fourcc2str(type), from_item_id, entries);

    return 0;
}

static int mov_read_iref(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int version = avio_r8(pb);
    int ret;

    avio_rb24(pb); // flags
    atom.size -= 4;

    if (version > 1) {
        av_log(c->fc, AV_LOG_WARNING, "Unknown iref box version %d\n", version);
        return 0;
    }

    while (atom.size) {
        int64_t next = avio_tell(pb);
        uint32_t type, size = avio_rb32(pb);

        if (size < 14 || size > atom.size || next > INT64_MAX - size)
            return AVERROR_INVALIDDATA;

        next += size;
        type = avio_rl32(pb);
        switch (type) {
        case MKTAG('d','i','m','g'):
            ret = mov_read_iref_dimg(c, pb, version, size - 8);
            if (ret < 0)
                return ret;
            break;
        case MKTAG('c','d','s','c'):
            ret = mov_read_iref_cdsc(c, pb, type, version, size - 8);
            if (ret < 0)
                return ret;
            break;
        case MKTAG('a','u','x','l'):
        case MKTAG('t','h','m','b'):
            ret = mov_read_iref_auxl(c, pb, type, version, size - 8);
            if (ret < 0)
                return ret;
            break;
        default:
            av_log(c->fc, AV_LOG_DEBUG, "Unknown iref type %s size %"PRIu32"\n",
                   av_fourcc2str(type), size);
        }

        atom.size -= size;
        avio_seek(pb, next, SEEK_SET);
    }
    return 0;
}

static int mov_read_ispe(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    HEIFItem *item;
    uint32_t width, height;

    avio_r8(pb);  /* version */
    avio_rb24(pb);  /* flags */
    width  = avio_rb32(pb);
    height = avio_rb32(pb);

    av_log(c->fc, AV_LOG_TRACE, "ispe: item_id %d, width %"PRIu32", height %"PRIu32"\n",
           c->cur_item_id, width, height);

    if (!width || !height || width > INT_MAX || height > INT_MAX) {
        av_log(c->fc, AV_LOG_ERROR, "Invalid ispe dimensions %"PRIu32"x%"PRIu32"\n",
               width, height);
        return AVERROR_INVALIDDATA;
    }

    item = get_heif_item(c, c->cur_item_id);
    if (item) {
        item->width  = width;
        item->height = height;
    }

    return 0;
}

static int mov_read_irot(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    HEIFItem *item;
    int angle;

    angle = avio_r8(pb) & 0x3;

    av_log(c->fc, AV_LOG_TRACE, "irot: item_id %d, angle %u\n",
           c->cur_item_id, angle);

    item = get_heif_item(c, c->cur_item_id);
    if (item) {
        // angle * 90 specifies the angle (in anti-clockwise direction)
        // in units of degrees.
        item->rotation = angle * 90;
    }

    return 0;
}

static int mov_read_imir(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    HEIFItem *item;
    int axis;

    axis = avio_r8(pb) & 0x1;

    av_log(c->fc, AV_LOG_TRACE, "imir: item_id %d, axis %u\n",
           c->cur_item_id, axis);

    item = get_heif_item(c, c->cur_item_id);
    if (item) {
        item->hflip =  axis;
        item->vflip = !axis;
    }

    return 0;
}

typedef struct MOVAtomExt {
    uint32_t type;
    int64_t size;
    uint8_t *data;
} MOVAtomExt;

static int mov_read_ipco(MOVContext *c, AVIOContext *pb, MOVAtom atom,
                         MOVAtomExt **atoms, int *nb_atoms)
{
    while (atom.size >= 8) {
        MOVAtomExt *ref = av_dynarray2_add((void**)atoms, nb_atoms, sizeof(MOVAtomExt), NULL);
        if (!ref)
            return AVERROR(ENOMEM);

        ref->data = NULL;
        ref->size = avio_rb32(pb);
        ref->type = avio_rl32(pb);
        if (ref->size > atom.size || ref->size < 8)
            break;
        ref->data = av_malloc(ref->size);
        if (!ref->data)
            return AVERROR_INVALIDDATA;

        av_log(c->fc, AV_LOG_TRACE, "ipco: index %d, box type %s\n", *nb_atoms,
               av_fourcc2str(ref->type));
        AV_WB32(ref->data, ref->size);
        AV_WL32(ref->data + 4, ref->type);
        if (avio_read(pb, ref->data + 8, ref->size - 8) != ref->size - 8) {
            return AVERROR_INVALIDDATA;
        }
        atom.size -= ref->size;
    }

    if (atom.size)
        return AVERROR_INVALIDDATA;

    return 0;
}

static int mov_read_ipma(MOVContext *c, AVIOContext *pb, MOVAtom atom,
                         MOVAtomExt *atoms, int nb_atoms)
{
    unsigned count;
    int version, flags;
    int ret;

    version = avio_r8(pb);
    flags   = avio_rb24(pb);
    count   = avio_rb32(pb);
    atom.size -= 8;

    for (int i = 0; i < count; i++) {
        int item_id = version ? avio_rb32(pb) : avio_rb16(pb);
        int assoc_count = avio_r8(pb);

        atom.size -= (version ? 5 : 3) + assoc_count * (1 + (flags & 1));
        if (avio_feof(pb) || atom.size < 0)
            return AVERROR_INVALIDDATA;

        for (int j = 0; j < assoc_count; j++) {
            FFIOContext b;
            MOVAtomExt *ref;
            int index = avio_r8(pb) & 0x7f;
            if (flags & 1) {
                index <<= 8;
                index |= avio_r8(pb);
            }
            if (!index)
                continue;
            if (index > nb_atoms) {
                return AVERROR_INVALIDDATA;
            }
            ref = &atoms[--index];

            av_log(c->fc, AV_LOG_TRACE, "ipma: property_index %d, item_id %d, item_type %s\n",
                   index + 1, item_id, av_fourcc2str(ref->type));

            c->cur_item_id = item_id;

            ffio_init_read_context(&b, ref->data, ref->size);
            ret = mov_read_default(c, &b.pub,
                                   (MOVAtom) { .size = ref->size,
                                               .type = MKTAG('i','p','c','o') });
            if (ret < 0)
                return ret;
        }
    }

    if (atom.size)
        return AVERROR_INVALIDDATA;

    return 0;
}

static int mov_read_iprp(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    MOVAtomExt *atoms = NULL;
    MOVAtom a;
    int nb_atoms = 0;
    int ret;

    a.size = avio_rb32(pb);
    a.type = avio_rl32(pb);

    if (a.size <= 8 || a.size > atom.size || a.type != MKTAG('i','p','c','o'))
        return AVERROR_INVALIDDATA;

    atom.size -= a.size;
    a.size -= 8;

    ret = mov_read_ipco(c, pb, a, &atoms, &nb_atoms);
    if (ret < 0)
        goto fail;

    a.size = avio_rb32(pb);
    a.type = avio_rl32(pb);

    if (a.size <= 8 || a.size > atom.size || a.type != MKTAG('i','p','m','a')) {
        ret = AVERROR_INVALIDDATA;
        goto fail;
    }

    a.size -= 8;

    ret = mov_read_ipma(c, pb, a, atoms, nb_atoms);
    if (ret < 0)
        goto fail;

    ret = 0;
fail:
    c->cur_item_id = -1;
    for (int i = 0; i < nb_atoms; i++)
        av_free(atoms[i].data);
    av_free(atoms);

    return ret;
}

static int mov_read_vmhd(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    avio_rb32(pb); // version & flags
    uint16_t graphics_mode = avio_rb16(pb);
    // ignored: opcolor[3]

    if (c->fc->nb_streams < 1)
        return 0;
    AVStream *st = c->fc->streams[c->fc->nb_streams - 1];
    if (st->codecpar->codec_type != AVMEDIA_TYPE_VIDEO)
        return 0;

    switch (graphics_mode) {
    case MOV_GRAPHICS_MODE_COPY:
    case MOV_GRAPHICS_MODE_DITHER_COPY:
        st->codecpar->alpha_mode = AVALPHA_MODE_UNSPECIFIED;
        break;
    case MOV_GRAPHICS_MODE_STRAIGHT_ALPHA:
        st->codecpar->alpha_mode = AVALPHA_MODE_STRAIGHT;
        break;
    case MOV_GRAPHICS_MODE_PREMUL_BLACK_ALPHA:
        st->codecpar->alpha_mode = AVALPHA_MODE_PREMULTIPLIED;
        break;
    default:
        st->codecpar->alpha_mode = AVALPHA_MODE_UNSPECIFIED;
        av_log(c->fc, AV_LOG_WARNING, "Unhandled graphics mode: 0x%x\n",
               graphics_mode);
        break;
    }

    return 0;
}

static int mov_read_mhac(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVFormatContext *ctx = c->fc;
    AVStream *st;
    int profile_level_indication, reference_ch_layout, config_length;
    int ret = 0;

    if (ctx->nb_streams < 1)
        return 0;

    st = ctx->streams[ctx->nb_streams - 1];
    if (st->codecpar->codec_type != AVMEDIA_TYPE_AUDIO)
        return 0;

    if (avio_r8(pb) != 1) // ConfigurationVersion
        return 0;

    profile_level_indication = avio_r8(pb);
    st->codecpar->profile =  (profile_level_indication - 1) / 5;
    st->codecpar->level   = ((profile_level_indication - 1) % 5) + 1;

    reference_ch_layout = avio_r8(pb);
    config_length = avio_rb16(pb);
    if (config_length)
        ret = ff_get_extradata(ctx, st->codecpar, pb, config_length);

    if (!reference_ch_layout ||
        reference_ch_layout >= FF_ARRAY_ELEMS(ff_mpa_cicp_channel_layout_masks)) {
        av_log(ctx, AV_LOG_WARNING, "Unknown referenceChannelLayout value: %d\n", reference_ch_layout);
        return ret;
    }

    av_channel_layout_from_mask(&st->codecpar->ch_layout,
                                ff_mpa_cicp_channel_layout_masks[reference_ch_layout]);

    return ret;
}

static int mov_read_uncc(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    MOVUncc *uncc;
    MOVUnccComponent *comp;
    int64_t expected_size;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    if (sc->uncc) {
        av_log(c->fc, AV_LOG_ERROR, "uncC: duplicate atom\n");
        return AVERROR_INVALIDDATA;
    }

    if (atom.size < 8)
        return AVERROR_INVALIDDATA;

    sc->uncc = av_mallocz(sizeof(*sc->uncc));
    if (!sc->uncc)
        return AVERROR(ENOMEM);

    uncc = sc->uncc;
    uncc->version = avio_r8(pb);
    avio_rb24(pb); /* flags */
    uncc->profile = avio_rl32(pb);

    if (uncc->version == 1) {
        if (atom.size > 8) {
            av_log(c->fc, AV_LOG_ERROR, "uncC: version 1 contains extra data\n");
            return AVERROR_INVALIDDATA;
        }
    } else if (uncc->version == 0) {
        if (atom.size < 12)
            return AVERROR_INVALIDDATA;

        uncc->component_count = avio_rb32(pb);

        if (uncc->component_count == 0) {
            av_log(c->fc, AV_LOG_ERROR, "uncC: component_count is zero\n");
            return AVERROR_INVALIDDATA;
        }

        expected_size = 36 + (int64_t)uncc->component_count * 5;
        if (atom.size != expected_size) {
            av_log(c->fc, AV_LOG_ERROR,
                  "uncC: expected size: %"PRId64", actual size: %"PRId64"\n",
                  expected_size, atom.size);
            return AVERROR_INVALIDDATA;
        }

        uncc->components = av_calloc(uncc->component_count, sizeof(*uncc->components));
        if (!uncc->components)
            return AVERROR(ENOMEM);

        for (uint32_t i = 0; i < uncc->component_count; i++) {
            comp = &uncc->components[i];
            comp->component_index = avio_rb16(pb);
            comp->component_bit_depth = avio_r8(pb) + 1;
            comp->component_format = avio_r8(pb);
            comp->component_align_size = avio_r8(pb);
        }

        uncc->sampling_type = avio_r8(pb);
        uncc->interleave_type = avio_r8(pb);
        uncc->block_size = avio_r8(pb);

        uncc->block_flags = avio_r8(pb);

        uncc->pixel_size = avio_rb32(pb);
        uncc->row_align_size = avio_rb32(pb);
        uncc->tile_align_size = avio_rb32(pb);
        uncc->num_tile_cols_minus_one = avio_rb32(pb);
        uncc->num_tile_rows_minus_one = avio_rb32(pb);
    } else {
        av_log(c->fc, AV_LOG_ERROR, "uncC: unknown version: %"PRIu8"\n", uncc->version);
        return AVERROR_INVALIDDATA;
    }

    return 0;
}

static int mov_read_cmpd(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    AVStream *st;
    MOVStreamContext *sc;
    uint32_t comp_count;
    MOVCmpd *cmpd;
    uint16_t *types;
    int64_t minimum_size;

    if (c->fc->nb_streams < 1)
        return 0;
    st = c->fc->streams[c->fc->nb_streams - 1];
    sc = st->priv_data;

    if (sc->cmpd) {
        av_log(c->fc, AV_LOG_ERROR, "cmpd: Multiple cmpd boxes found\n");
        return AVERROR_INVALIDDATA;
    }

    if (atom.size < 4) {
        av_log(c->fc, AV_LOG_ERROR, "cmpd: box too small\n");
        return AVERROR_INVALIDDATA;
    }

    sc->cmpd = av_mallocz(sizeof(*sc->cmpd));
    if (!sc->cmpd)
        return AVERROR(ENOMEM);
    cmpd = sc->cmpd;

    cmpd->component_count = avio_rb32(pb);
    comp_count = cmpd->component_count;

    if (comp_count == 0) {
        av_log(c->fc, AV_LOG_ERROR, "cmpd: component_count is zero\n");
        return AVERROR_INVALIDDATA;
    }

    minimum_size = 4 + (int64_t)comp_count * sizeof(*types);

    if (atom.size < minimum_size) {
        av_log(c->fc, AV_LOG_ERROR, "cmpd: box too small\n");
        return AVERROR_INVALIDDATA;
    }

    cmpd->component_types = av_calloc(comp_count, sizeof(*types));
    if (!cmpd->component_types)
        return AVERROR(ENOMEM);
    types = cmpd->component_types;

    for (uint32_t i = 0; i < comp_count; i++) {
        types[i] = avio_rb16(pb);
        if (types[i] >= 0x8000) {
            avpriv_request_sample(c->fc, "cmpd: component_type_uri");
            return AVERROR_PATCHWELCOME;
        }
    }

    return 0;
}

static const MOVParseTableEntry mov_default_parse_table[] = {
{ MKTAG('A','C','L','R'), mov_read_aclr },
{ MKTAG('A','P','R','G'), mov_read_avid },
{ MKTAG('A','A','L','P'), mov_read_avid },
{ MKTAG('A','R','E','S'), mov_read_ares },
{ MKTAG('a','v','s','s'), mov_read_avss },
{ MKTAG('a','v','1','C'), mov_read_glbl },
{ MKTAG('c','h','p','l'), mov_read_chpl },
{ MKTAG('c','o','6','4'), mov_read_stco },
{ MKTAG('c','o','l','r'), mov_read_colr },
{ MKTAG('g','a','m','a'), mov_read_gama },
{ MKTAG('c','t','t','s'), mov_read_ctts }, /* composition time to sample */
{ MKTAG('d','i','n','f'), mov_read_default },
{ MKTAG('D','p','x','E'), mov_read_dpxe },
{ MKTAG('d','r','e','f'), mov_read_dref },
{ MKTAG('e','d','t','s'), mov_read_default },
{ MKTAG('e','l','s','t'), mov_read_elst },
{ MKTAG('e','n','d','a'), mov_read_enda },
{ MKTAG('f','i','e','l'), mov_read_fiel },
{ MKTAG('a','d','r','m'), mov_read_adrm },
{ MKTAG('f','t','y','p'), mov_read_ftyp },
{ MKTAG('g','l','b','l'), mov_read_glbl },
{ MKTAG('h','d','l','r'), mov_read_hdlr },
{ MKTAG('i','l','s','t'), mov_read_ilst },
{ MKTAG('j','p','2','h'), mov_read_jp2h },
{ MKTAG('m','d','a','t'), mov_read_mdat },
{ MKTAG('m','d','h','d'), mov_read_mdhd },
{ MKTAG('m','d','i','a'), mov_read_default },
{ MKTAG('m','e','t','a'), mov_read_meta },
{ MKTAG('m','i','n','f'), mov_read_default },
{ MKTAG('m','o','o','f'), mov_read_moof },
{ MKTAG('m','o','o','v'), mov_read_moov },
{ MKTAG('m','v','e','x'), mov_read_default },
{ MKTAG('m','v','h','d'), mov_read_mvhd },
{ MKTAG('S','M','I',' '), mov_read_svq3 },
{ MKTAG('a','l','a','c'), mov_read_alac }, /* alac specific atom */
{ MKTAG('a','v','c','C'), mov_read_glbl },
{ MKTAG('u','n','c','C'), mov_read_uncc },
{ MKTAG('c','m','p','d'), mov_read_cmpd },
{ MKTAG('p','a','s','p'), mov_read_pasp },
{ MKTAG('c','l','a','p'), mov_read_clap },
{ MKTAG('c','d','s','c'), mov_read_cdsc_rndr },
{ MKTAG('r','n','d','r'), mov_read_cdsc_rndr },
{ MKTAG('s','b','a','s'), mov_read_sbas },
{ MKTAG('v','d','e','p'), mov_read_vdep },
{ MKTAG('s','i','d','x'), mov_read_sidx },
{ MKTAG('s','t','b','l'), mov_read_default },
{ MKTAG('s','t','c','o'), mov_read_stco },
{ MKTAG('s','t','p','s'), mov_read_stps },
{ MKTAG('s','t','r','f'), mov_read_strf },
{ MKTAG('s','t','s','c'), mov_read_stsc },
{ MKTAG('s','t','s','d'), mov_read_stsd }, /* sample description */
{ MKTAG('s','t','s','s'), mov_read_stss }, /* sync sample */
{ MKTAG('s','t','s','z'), mov_read_stsz }, /* sample size */
{ MKTAG('s','t','t','s'), mov_read_stts },
{ MKTAG('s','t','z','2'), mov_read_stsz }, /* compact sample size */
{ MKTAG('s','d','t','p'), mov_read_sdtp }, /* independent and disposable samples */
{ MKTAG('t','k','h','d'), mov_read_tkhd }, /* track header */
{ MKTAG('t','f','d','t'), mov_read_tfdt },
{ MKTAG('t','f','h','d'), mov_read_tfhd }, /* track fragment header */
{ MKTAG('t','r','a','k'), mov_read_trak },
{ MKTAG('t','r','a','f'), mov_read_traf },
{ MKTAG('t','r','e','f'), mov_read_default },
{ MKTAG('t','m','c','d'), mov_read_tmcd },
{ MKTAG('c','h','a','p'), mov_read_chap },
{ MKTAG('t','r','e','x'), mov_read_trex },
{ MKTAG('t','r','u','n'), mov_read_trun },
{ MKTAG('u','d','t','a'), mov_read_default },
{ MKTAG('w','a','v','e'), mov_read_wave },
{ MKTAG('e','s','d','s'), mov_read_esds },
{ MKTAG('d','a','c','3'), mov_read_dac3 }, /* AC-3 info */
{ MKTAG('d','e','c','3'), mov_read_dec3 }, /* EAC-3 info */
{ MKTAG('d','d','t','s'), mov_read_ddts }, /* DTS audio descriptor */
{ MKTAG('w','i','d','e'), mov_read_wide }, /* place holder */
{ MKTAG('w','f','e','x'), mov_read_wfex },
{ MKTAG('c','m','o','v'), mov_read_cmov },
{ MKTAG('c','h','a','n'), mov_read_chan }, /* channel layout from quicktime */
{ MKTAG('c','h','n','l'), mov_read_chnl }, /* channel layout from ISO-14496-12 */
{ MKTAG('d','v','c','1'), mov_read_dvc1 },
{ MKTAG('s','g','p','d'), mov_read_sgpd },
{ MKTAG('s','b','g','p'), mov_read_sbgp },
{ MKTAG('h','v','c','C'), mov_read_glbl },
{ MKTAG('v','v','c','C'), mov_read_glbl },
{ MKTAG('u','u','i','d'), mov_read_uuid },
{ MKTAG('C','i','n', 0x8e), mov_read_targa_y216 },
{ MKTAG('f','r','e','e'), mov_read_free },
{ MKTAG('-','-','-','-'), mov_read_custom },
{ MKTAG('s','i','n','f'), mov_read_default },
{ MKTAG('f','r','m','a'), mov_read_frma },
{ MKTAG('s','e','n','c'), mov_read_senc },
{ MKTAG('s','a','i','z'), mov_read_saiz },
{ MKTAG('s','a','i','o'), mov_read_saio },
{ MKTAG('p','s','s','h'), mov_read_pssh },
{ MKTAG('s','c','h','m'), mov_read_schm },
{ MKTAG('s','c','h','i'), mov_read_default },
{ MKTAG('t','e','n','c'), mov_read_tenc },
{ MKTAG('d','f','L','a'), mov_read_dfla },
{ MKTAG('s','t','3','d'), mov_read_st3d }, /* stereoscopic 3D video box */
{ MKTAG('s','v','3','d'), mov_read_sv3d }, /* spherical video box */
{ MKTAG('v','e','x','u'), mov_read_vexu }, /* video extension usage */
{ MKTAG('h','f','o','v'), mov_read_hfov },
{ MKTAG('d','O','p','s'), mov_read_dops },
{ MKTAG('d','m','l','p'), mov_read_dmlp },
{ MKTAG('S','m','D','m'), mov_read_smdm },
{ MKTAG('C','o','L','L'), mov_read_coll },
{ MKTAG('v','p','c','C'), mov_read_vpcc },
{ MKTAG('m','d','c','v'), mov_read_mdcv },
{ MKTAG('c','l','l','i'), mov_read_clli },
{ MKTAG('d','v','c','C'), mov_read_dvcc_dvvc },
{ MKTAG('d','v','v','C'), mov_read_dvcc_dvvc },
{ MKTAG('d','v','w','C'), mov_read_dvcc_dvvc },
{ MKTAG('h','v','c','E'), mov_read_hvce },
{ MKTAG('k','i','n','d'), mov_read_kind },
{ MKTAG('S','A','3','D'), mov_read_SA3D }, /* ambisonic audio box */
{ MKTAG('S','A','N','D'), mov_read_SAND }, /* non diegetic audio box */
{ MKTAG('i','l','o','c'), mov_read_iloc },
{ MKTAG('p','c','m','C'), mov_read_pcmc }, /* PCM configuration box */
{ MKTAG('p','i','t','m'), mov_read_pitm },
{ MKTAG('e','v','c','C'), mov_read_glbl },
{ MKTAG('a','u','x','C'), mov_read_auxc },
{ MKTAG('i','d','a','t'), mov_read_idat },
{ MKTAG('i','m','i','r'), mov_read_imir },
{ MKTAG('i','r','e','f'), mov_read_iref },
{ MKTAG('i','s','p','e'), mov_read_ispe },
{ MKTAG('i','r','o','t'), mov_read_irot },
{ MKTAG('i','p','r','p'), mov_read_iprp },
{ MKTAG('i','i','n','f'), mov_read_iinf },
{ MKTAG('a','m','v','e'), mov_read_amve }, /* ambient viewing environment box */
{ MKTAG('l','h','v','C'), mov_read_lhvc },
{ MKTAG('l','v','c','C'), mov_read_glbl },
{ MKTAG('a','p','v','C'), mov_read_glbl },
#if CONFIG_IAMFDEC
{ MKTAG('i','a','c','b'), mov_read_iacb },
#endif
{ MKTAG('s','r','a','t'), mov_read_srat },
{ MKTAG('v','m','h','d'), mov_read_vmhd },
{ MKTAG('m','h','a','C'), mov_read_mhac },
{ 0, NULL }
};

static int mov_read_default(MOVContext *c, AVIOContext *pb, MOVAtom atom)
{
    int64_t total_size = 0;
    MOVAtom a;
    int i;

    if (c->atom_depth > 10) {
        av_log(c->fc, AV_LOG_ERROR, "Atoms too deeply nested\n");
        return AVERROR_INVALIDDATA;
    }
    c->atom_depth ++;

    if (atom.size < 0)
        atom.size = INT64_MAX;
    while (total_size <= atom.size - 8) {
        int (*parse)(MOVContext*, AVIOContext*, MOVAtom) = NULL;
        int header_size = 8;
        a.size = avio_rb32(pb);
        a.type = avio_rl32(pb);
        if (avio_feof(pb))
            break;
        if (((a.type == MKTAG('f','r','e','e') && c->moov_retry) ||
              a.type == MKTAG('h','o','o','v')) &&
            a.size >= 8 &&
            c->fc->strict_std_compliance < FF_COMPLIANCE_STRICT) {
                uint32_t type;
                avio_skip(pb, 4);
                type = avio_rl32(pb);
                if (avio_feof(pb))
                    break;
                avio_seek(pb, -8, SEEK_CUR);
                if (type == MKTAG('m','v','h','d') ||
                    type == MKTAG('c','m','o','v')) {
                    av_log(c->fc, AV_LOG_ERROR, "Detected moov in a free or hoov atom.\n");
                    a.type = MKTAG('m','o','o','v');
                }
        }
        if (atom.type != MKTAG('r','o','o','t') &&
            atom.type != MKTAG('m','o','o','v')) {
            if (a.type == MKTAG('t','r','a','k') ||
                a.type == MKTAG('m','d','a','t')) {
                av_log(c->fc, AV_LOG_ERROR, "Broken file, trak/mdat not at top-level\n");
                avio_skip(pb, -8);
                c->atom_depth --;
                return 0;
            }
        }
        total_size += 8;
        if (a.size == 1 && total_size + 8 <= atom.size) { /* 64 bit extended size */
            a.size = avio_rb64(pb) - 8;
            total_size += 8;
            header_size += 8;
        }
        av_log(c->fc, AV_LOG_TRACE, "type:'%s' parent:'%s' sz: %"PRId64" %"PRId64" %"PRId64"\n",
               av_fourcc2str(a.type), av_fourcc2str(atom.type), a.size, total_size, atom.size);
        if (a.size == 0) {
            a.size = atom.size - total_size + 8;
        }
        if (a.size < 0)
            break;
        a.size -= 8;
        if (a.size < 0)
            break;
        a.size = FFMIN(a.size, atom.size - total_size);

        for (i = 0; mov_default_parse_table[i].type; i++)
            if (mov_default_parse_table[i].type == a.type) {
                parse = mov_default_parse_table[i].parse;
                break;
            }

        /* WAVEFORMATEX of the Microsoft format tags */
        if (!parse && atom.type == MKTAG('w','a','v','e') &&
            (a.type & 0xFFFF) == MKTAG('m','s',0,0))
            parse = mov_read_wfex;

        // container is user data
        if (!parse && (atom.type == MKTAG('u','d','t','a') ||
                       atom.type == MKTAG('i','l','s','t')))
            parse = mov_read_udta_string;

        // Supports parsing the QuickTime Metadata Keys.
        // https://developer.apple.com/library/mac/documentation/QuickTime/QTFF/Metadata/Metadata.html
        if (!parse && c->found_hdlr_mdta &&
            atom.type == MKTAG('m','e','t','a') &&
            a.type == MKTAG('k','e','y','s') &&
            c->meta_keys_count == 0) {
            parse = mov_read_keys;
        }

        if (!parse) { /* skip leaf atoms data */
            avio_skip(pb, a.size);
        } else {
            int64_t start_pos = avio_tell(pb);
            int64_t left;
            int err;

            if (parse == mov_read_moof)
                c->fragment.moof_offset = start_pos - header_size;
            err = parse(c, pb, a);
            if (err < 0) {
                c->atom_depth --;
                return err;
            }
            if (atom.type == MKTAG('r','o','o','t') &&
                c->found_moov && c->found_mdat && a.size <= INT64_MAX - start_pos &&
                ((!(pb->seekable & AVIO_SEEKABLE_NORMAL) || c->fc->flags & AVFMT_FLAG_IGNIDX || c->frag_index.complete) ||
                 start_pos + a.size == avio_size(pb))) {
                if (!(pb->seekable & AVIO_SEEKABLE_NORMAL) || c->fc->flags & AVFMT_FLAG_IGNIDX || c->frag_index.complete)
                    c->next_root_atom = start_pos + a.size;
                c->atom_depth --;
                return 0;
            }
            left = a.size - avio_tell(pb) + start_pos;
            if (left > 0) /* skip garbage at atom end */
                avio_skip(pb, left);
            else if (left < 0) {
                av_log(c->fc, AV_LOG_WARNING,
                       "overread end of atom '%s' by %"PRId64" bytes\n",
                       av_fourcc2str(a.type), -left);
                avio_seek(pb, left, SEEK_CUR);
            }
        }

        total_size += a.size;
    }

    if (total_size < atom.size && atom.size < 0x7ffff)
        avio_skip(pb, atom.size - total_size);

    c->atom_depth --;
    return 0;
}

static int mov_probe(const AVProbeData *p)
{
    int64_t offset;
    uint32_t tag;
    int score = 0;
    int moov_offset = -1;

    /* check file header */
    offset = 0;
    for (;;) {
        int64_t size;
        int minsize = 8;
        /* ignore invalid offset */
        if ((offset + 8ULL) > (unsigned int)p->buf_size)
            break;
        size = AV_RB32(p->buf + offset);
        if (size == 1 && offset + 16 <= (unsigned int)p->buf_size) {
            size = AV_RB64(p->buf+offset + 8);
            minsize = 16;
        } else if (size == 0) {
            size = p->buf_size - offset;
        }
        if (size < minsize) {
            offset += 4;
            continue;
        }
        tag = AV_RL32(p->buf + offset + 4);
        switch(tag) {
        /* check for obvious tags */
        case MKTAG('m','o','o','v'):
            moov_offset = offset + 4;
            av_fallthrough;
        case MKTAG('m','d','a','t'):
        case MKTAG('p','n','o','t'): /* detect movs with preview pics like ew.mov and april.mov */
        case MKTAG('u','d','t','a'): /* Packet Video PVAuthor adds this and a lot of more junk */
        case MKTAG('f','t','y','p'):
            if (tag == MKTAG('f','t','y','p') &&
                       (   AV_RL32(p->buf + offset + 8) == MKTAG('j','p','2',' ')
                        || AV_RL32(p->buf + offset + 8) == MKTAG('j','p','x',' ')
                        || AV_RL32(p->buf + offset + 8) == MKTAG('j','x','l',' ')
                    )) {
                score = FFMAX(score, 5);
            } else {
                score = AVPROBE_SCORE_MAX;
            }
            break;
        /* those are more common words, so rate then a bit less */
        case MKTAG('e','d','i','w'): /* xdcam files have reverted first tags */
        case MKTAG('w','i','d','e'):
        case MKTAG('f','r','e','e'):
        case MKTAG('j','u','n','k'):
        case MKTAG('p','i','c','t'):
            score  = FFMAX(score, AVPROBE_SCORE_MAX - 5);
            break;
        case MKTAG(0x82,0x82,0x7f,0x7d):
            score  = FFMAX(score, AVPROBE_SCORE_EXTENSION - 5);
            break;
        case MKTAG('s','k','i','p'):
        case MKTAG('u','u','i','d'):
        case MKTAG('p','r','f','l'):
            /* if we only find those cause probedata is too small at least rate them */
            score  = FFMAX(score, AVPROBE_SCORE_EXTENSION);
            break;
        }
        if (size > INT64_MAX - offset)
            break;
        offset += size;
    }
    if (score > AVPROBE_SCORE_MAX - 50 && moov_offset != -1) {
        /* moov atom in the header - we should make sure that this is not a
         * MOV-packed MPEG-PS */
        offset = moov_offset;

        while (offset < (p->buf_size - 16)) { /* Sufficient space */
               /* We found an actual hdlr atom */
            if (AV_RL32(p->buf + offset     ) == MKTAG('h','d','l','r') &&
                AV_RL32(p->buf + offset +  8) == MKTAG('m','h','l','r') &&
                AV_RL32(p->buf + offset + 12) == MKTAG('M','P','E','G')) {
                av_log(NULL, AV_LOG_WARNING, "Found media data tag MPEG indicating this is a MOV-packed MPEG-PS.\n");
                /* We found a media handler reference atom describing an
                 * MPEG-PS-in-MOV, return a
                 * low score to force expanding the probe window until
                 * mpegps_probe finds what it needs */
                return 5;
            } else {
                /* Keep looking */
                offset += 2;
            }
        }
    }

    return score;
}

// must be done after parsing all trak because there's no order requirement
static void mov_read_chapters(AVFormatContext *s)
{
    MOVContext *mov = s->priv_data;
    MOVStreamContext *sc;
    int64_t cur_pos;

    for (int j = 0; j < mov->nb_chapter_tracks; j++) {
        AVStream *st = mov_find_track(s, mov->chapter_tracks[j]);
        FFStream *sti;
        if (!st) {
            av_log(s, AV_LOG_ERROR, "Referenced QT chapter track not found\n");
            continue;
        }
        sti = ffstream(st);

        sc = st->priv_data;
        cur_pos = avio_tell(sc->pb);

        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            int first = mov_first_sample(sc);
            st->disposition |= AV_DISPOSITION_ATTACHED_PIC | AV_DISPOSITION_TIMED_THUMBNAILS;
            if (!st->attached_pic.data && first < sti->nb_index_entries) {
                AVIndexEntry *sample = &sti->index_entries[first];
                if (avio_seek(sc->pb, sample->pos, SEEK_SET) != sample->pos) {
                    av_log(s, AV_LOG_ERROR, "Failed to retrieve first frame\n");
                    goto finish;
                }

                if (ff_add_attached_pic(s, st, sc->pb, NULL, sample->size) < 0)
                    goto finish;
            }
        } else {
            st->codecpar->codec_type = AVMEDIA_TYPE_DATA;
            st->codecpar->codec_id = AV_CODEC_ID_BIN_DATA;
            st->discard = AVDISCARD_ALL;
            for (int chapter = 0; sc->current.index < sti->nb_index_entries;
                 chapter++, mov_current_sample_inc(sc)) {
                /* The chapters of each edit, at their presentation time. */
                const MOVIndexRange *edit = mov_current_edit(sc);
                const int i = sc->current.index;
                AVIndexEntry *sample = &sti->index_entries[i];
                int64_t start = sample->timestamp;
                int64_t end = i+1 < sti->nb_index_entries ? sti->index_entries[i+1].timestamp : st->duration;
                uint8_t *title;
                uint16_t ch;
                int len, title_len;

                if (edit) {
                    int64_t offset = av_sat_sub64(edit->presentation_start, edit->media_start);
                    if (i + 1 >= sti->nb_index_entries || end > edit->media_end)
                        end = edit->media_end;
                    if (end <= edit->media_start || start >= edit->media_end)
                        continue;
                    start = av_sat_add64(FFMAX(start, edit->media_start), offset);
                    end   = av_sat_add64(end, offset);
                } else if (end < start) {
                    av_log(s, AV_LOG_WARNING, "ignoring stream duration which is shorter than chapters\n");
                    end = AV_NOPTS_VALUE;
                }

                if (avio_seek(sc->pb, sample->pos, SEEK_SET) != sample->pos) {
                    av_log(s, AV_LOG_ERROR, "Chapter %d not found in file\n", i);
                    goto finish;
                }

                // the first two bytes are the length of the title
                len = avio_rb16(sc->pb);
                if (len > sample->size-2)
                    continue;
                title_len = 2*len + 1;
                if (!(title = av_mallocz(title_len)))
                    goto finish;

                // The samples could theoretically be in any encoding if there's an encd
                // atom following, but in practice are only utf-8 or utf-16, distinguished
                // instead by the presence of a BOM
                if (!len) {
                    title[0] = 0;
                } else {
                    ch = avio_rb16(sc->pb);
                    if (ch == 0xfeff)
                        avio_get_str16be(sc->pb, len, title, title_len);
                    else if (ch == 0xfffe)
                        avio_get_str16le(sc->pb, len, title, title_len);
                    else {
                        AV_WB16(title, ch);
                        if (len == 1 || len == 2)
                            title[len] = 0;
                        else
                            avio_get_str(sc->pb, INT_MAX, title + 2, len - 1);
                    }
                }

                avpriv_new_chapter(s, chapter, st->time_base, start, end, title);
                av_freep(&title);
            }
        }
finish:
        mov_rewind_samples(sc);
        avio_seek(sc->pb, cur_pos, SEEK_SET);
    }
}

static int parse_timecode_in_framenum_format(AVFormatContext *s, AVStream *st,
                                             int64_t value, int flags)
{
    AVTimecode tc;
    char buf[AV_TIMECODE_STR_SIZE];
    AVRational rate = st->avg_frame_rate;
    int ret = av_timecode_init(&tc, rate, flags, 0, s);
    if (ret < 0)
        return ret;
    av_dict_set(&st->metadata, "timecode",
                av_timecode_make_string(&tc, buf, value), 0);
    return 0;
}

static int mov_read_rtmd_track(AVFormatContext *s, AVStream *st)
{
    MOVStreamContext *sc = st->priv_data;
    FFStream *const sti = ffstream(st);
    char buf[AV_TIMECODE_STR_SIZE];
    int64_t cur_pos = avio_tell(sc->pb);
    int hh, mm, ss, ff, drop, first = mov_first_sample(sc);

    if (first >= sti->nb_index_entries)
        return -1;

    avio_seek(sc->pb, sti->index_entries[first].pos, SEEK_SET);
    avio_skip(s->pb, 13);
    hh = avio_r8(s->pb);
    mm = avio_r8(s->pb);
    ss = avio_r8(s->pb);
    drop = avio_r8(s->pb);
    ff = avio_r8(s->pb);
    snprintf(buf, AV_TIMECODE_STR_SIZE, "%02d:%02d:%02d%c%02d",
             hh, mm, ss, drop ? ';' : ':', ff);
    av_dict_set(&st->metadata, "timecode", buf, 0);

    avio_seek(sc->pb, cur_pos, SEEK_SET);
    return 0;
}

static int mov_read_timecode_track(AVFormatContext *s, AVStream *st)
{
    MOVStreamContext *sc = st->priv_data;
    FFStream *const sti = ffstream(st);
    int flags = 0;
    int64_t cur_pos = avio_tell(sc->pb);
    int64_t value;
    AVRational tc_rate = st->avg_frame_rate;
    int tmcd_nb_frames = sc->tmcd_nb_frames;
    int rounded_tc_rate, first = mov_first_sample(sc);

    if (first >= sti->nb_index_entries)
        return -1;

    if (tc_rate.num <= 0 || tc_rate.den <= 0 || !tmcd_nb_frames)
        return -1;

    avio_seek(sc->pb, sti->index_entries[first].pos, SEEK_SET);
    value = avio_rb32(s->pb);

    if (sc->tmcd_flags & 0x0001) flags |= AV_TIMECODE_FLAG_DROPFRAME;
    if (sc->tmcd_flags & 0x0002) flags |= AV_TIMECODE_FLAG_24HOURSMAX;
    if (sc->tmcd_flags & 0x0004) flags |= AV_TIMECODE_FLAG_ALLOWNEGATIVE;

    /* Assume Counter flag is set to 1 in tmcd track (even though it is likely
     * not the case) and thus assume "frame number format" instead of QT one.
     * No sample with tmcd track can be found with a QT timecode at the moment,
     * despite what the tmcd track "suggests" (Counter flag set to 0 means QT
     * format). */

    /* 60 fps content have tmcd_nb_frames set to 30 but tc_rate set to 60, so
     * we multiply the frame number with the quotient.
     * See tickets #9492, #9710. */
    rounded_tc_rate = (tc_rate.num + tc_rate.den / 2LL) / tc_rate.den;
    /* Work around files where tmcd_nb_frames is rounded down from frame rate
     * instead of up. See ticket #5978. */
    if (tmcd_nb_frames == tc_rate.num / tc_rate.den &&
        s->strict_std_compliance < FF_COMPLIANCE_STRICT)
        tmcd_nb_frames = rounded_tc_rate;
    value = av_rescale(value, rounded_tc_rate, tmcd_nb_frames);

    if (sc->index_ranges && sc->time_scale > 0) {
        int64_t skip = FFMAX(av_sat_sub64(sc->index_ranges->media_start,
                                          mov_sample_pts(sc, sti, first)), 0);

        value = av_sat_add64(value, av_rescale_rnd(skip, tc_rate.num,
                                                   (int64_t)tc_rate.den * sc->time_scale,
                                                   AV_ROUND_DOWN));
    }

    parse_timecode_in_framenum_format(s, st, value, flags);

    avio_seek(sc->pb, cur_pos, SEEK_SET);
    return 0;
}

static void mov_free_encryption_index(MOVEncryptionIndex **index) {
    int i;
    if (!index || !*index) return;
    for (i = 0; i < (*index)->nb_encrypted_samples; i++) {
        av_encryption_info_free((*index)->encrypted_samples[i]);
    }
    av_freep(&(*index)->encrypted_samples);
    av_freep(&(*index)->auxiliary_info_sizes);
    av_freep(&(*index)->auxiliary_offsets);
    av_freep(index);
}

static void mov_free_stream_context(AVFormatContext *s, AVStream *st)
{
    MOVStreamContext *sc = st->priv_data;

    if (!sc || --sc->refcount) {
        st->priv_data = NULL;
        return;
    }

    av_freep(&sc->tts_data);
    av_freep(&sc->heif_extents);
    for (int i = 0; i < sc->drefs_count; i++) {
        av_freep(&sc->drefs[i].path);
        av_freep(&sc->drefs[i].dir);
    }
    av_freep(&sc->drefs);

    sc->drefs_count = 0;

    if (!sc->pb_is_copied)
        ff_format_io_close(s, &sc->pb);

    sc->pb = NULL;
    av_freep(&sc->chunk_offsets);
    av_freep(&sc->stsc_data);
    av_freep(&sc->sample_sizes);
    av_freep(&sc->keyframes);
    av_freep(&sc->ctts_data);
    av_freep(&sc->stts_data);
    av_freep(&sc->sdtp_data);
    av_freep(&sc->stps_data);
    av_freep(&sc->elst_data);
    av_freep(&sc->rap_group);
    av_freep(&sc->sync_group);
    av_freep(&sc->sgpd_sync);
    av_freep(&sc->open_key_samples);
    av_freep(&sc->display_matrix);
    ff_packet_list_free(&sc->edit_preroll);
    av_freep(&sc->index_ranges);
    for (int i = 0; i < sc->nb_tref_tags; i++)
        av_freep(&sc->tref_tags[i].id);
    av_freep(&sc->tref_tags);

    mov_free_stsd(sc, sc->stsd_count);

    mov_free_encryption_index(&sc->cenc.encryption_index);
    av_freep(&sc->cenc.sample_frags);
    av_encryption_info_free(sc->cenc.default_encrypted_sample);
    av_aes_ctr_free(sc->cenc.aes_ctr);
    av_freep(&sc->cenc.aes_ctx);

    av_freep(&sc->stereo3d);
    av_freep(&sc->spherical);
    av_freep(&sc->mastering);
    av_freep(&sc->coll);
    av_freep(&sc->ambient);

    if (sc->uncc) {
        av_freep(&sc->uncc->components);
        av_freep(&sc->uncc);
    }
    if (sc->cmpd) {
        av_freep(&sc->cmpd->component_types);
        av_freep(&sc->cmpd);
    }

#if CONFIG_IAMFDEC
    if (sc->iamf)
        ff_iamf_read_deinit(sc->iamf);
#endif
    av_freep(&sc->iamf);
}

static int mov_same_audio_config(const MOVSampleDescription *a, const MOVSampleDescription *b)
{
    return a->sample_rate == b->sample_rate && a->frame_size == b->frame_size &&
           a->extradata_size && a->extradata_size == b->extradata_size &&
           !memcmp(a->extradata, b->extradata, a->extradata_size);
}

/* MOV computes skip and discard from track times before the decoder
 * has established the output sample rate. */
static int mov_rescale_probed_trims(AVFormatContext *s, AVStream *st, int from)
{
    MOVStreamContext *sc = st->priv_data;
    AVCodecParameters *par = st->codecpar;
    const PacketList *packets = &ffformatcontext(s)->packet_buffer;
    int to = par->sample_rate;

    if (from == to)
        return 0;

    /* A real configuration switch can itself explain the rate change.
     * Equivalent descriptions share the decoder's probed output clock. */
    if (sc->stsd_count > 1) {
        for (PacketListEntry *e = packets->head; e; e = e->next)
            if (e->pkt.stream_index == st->index &&
                av_packet_get_side_data(&e->pkt, AV_PKT_DATA_NEW_EXTRADATA, NULL))
                return 0;
        if (sc->last_stsd) {
            const MOVSampleDescription original = *sc->last_stsd;

            for (int i = 0; i < sc->stsd_count; i++) {
                MOVSampleDescription *desc = &sc->stsd_data[i];
                if (desc == sc->last_stsd || mov_same_audio_config(desc, &original)) {
                    desc->sample_rate = to;
                    desc->frame_size  = par->frame_size;
                }
            }
        }
    }
    for (PacketListEntry *e = packets->head; e; e = e->next) {
        size_t size;
        uint8_t *p;

        if (e->pkt.stream_index != st->index)
            continue;
        p = av_packet_get_side_data(&e->pkt, AV_PKT_DATA_SKIP_SAMPLES, &size);
        if (p && size >= 8)
            for (int i = 0; i < 8; i += 4)
                AV_WL32(p + i, FFMIN(av_rescale(AV_RL32(p + i), to, from), UINT32_MAX));
    }
    par->initial_padding = av_clip64(av_rescale(par->initial_padding, to, from), 0, INT_MAX);
    return 0;
}

static int mov_read_close(AVFormatContext *s)
{
    MOVContext *mov = s->priv_data;
    int i, j;

    for (i = 0; i < s->nb_streams; i++) {
        AVStream *st = s->streams[i];

        mov_free_stream_context(s, st);
    }

    av_freep(&mov->dv_demux);
    avformat_free_context(mov->dv_fctx);
    mov->dv_fctx = NULL;

    mov_free_meta_keys(mov);
    av_dict_free(&mov->udta_fallback);

    av_freep(&mov->trex_data);
    av_freep(&mov->bitrates);

    for (i = 0; i < mov->frag_index.nb_items; i++) {
        MOVFragmentStreamInfo *frag = mov->frag_index.item[i].stream_info;
        for (j = 0; j < mov->frag_index.item[i].nb_stream_info; j++) {
            mov_free_encryption_index(&frag[j].encryption_index);
        }
        av_freep(&mov->frag_index.item[i].stream_info);
    }
    av_freep(&mov->frag_index.item);

    av_freep(&mov->aes_decrypt);
    av_freep(&mov->chapter_tracks);
    for (i = 0; i < mov->nb_heif_item; i++) {
        if (!mov->heif_item[i])
            continue;
        av_freep(&mov->heif_item[i]->extents);
        av_freep(&mov->heif_item[i]->name);
        av_freep(&mov->heif_item[i]->iref_from_list);
        av_freep(&mov->heif_item[i]->iref_to_list);
        av_freep(&mov->heif_item[i]->icc_profile);
        av_exif_free(&mov->heif_item[i]->ifd);
        av_freep(&mov->heif_item[i]);
    }
    av_freep(&mov->heif_item);
    for (i = 0; i < mov->nb_heif_group; i++) {
        av_freep(&mov->heif_group[i].item_id_list);
        av_freep(&mov->heif_group[i].item_idx_list);
        av_freep(&mov->heif_group[i].item_list);
    }
    av_freep(&mov->heif_group);

    return 0;
}

static int tmcd_is_referenced(AVFormatContext *s, int tmcd_id)
{
    int i;

    for (i = 0; i < s->nb_streams; i++) {
        AVStream *st = s->streams[i];
        MOVStreamContext *sc = st->priv_data;
        MovTref *tag = mov_find_tref_tag(sc, MKTAG('t','m','c','d'));

        if (!tag)
            continue;
        if (mov_find_tref_id(tag, tmcd_id))
            return 1;
    }
    return 0;
}

/* look for a tmcd track not referenced by any video track, and export it globally */
static void export_orphan_timecode(AVFormatContext *s)
{
    int i;

    for (i = 0; i < s->nb_streams; i++) {
        AVStream *st = s->streams[i];

        if (st->codecpar->codec_tag  == MKTAG('t','m','c','d') &&
            !tmcd_is_referenced(s, st->id)) {
            AVDictionaryEntry *tcr = av_dict_get(st->metadata, "timecode", NULL, 0);
            if (tcr) {
                av_dict_set(&s->metadata, "timecode", tcr->value, 0);
                break;
            }
        }
    }
}

typedef struct MOVTfraEntry {
    unsigned track_id;
    int64_t  time;
    int64_t  offset;
} MOVTfraEntry;

static int read_tfra(MOVContext *mov, AVIOContext *f,
                     MOVTfraEntry **entries, int *nb_entries)
{
    int version, fieldlength, i, j;
    int64_t pos = avio_tell(f);
    uint32_t size = avio_rb32(f);
    unsigned track_id, item_count, entry_size;

    if (avio_rb32(f) != MKBETAG('t', 'f', 'r', 'a')) {
        return 1;
    }
    /* A tfra box can not be smaller than its 24-byte header. A size of 0
     * would make mov_read_mfra() re-read the same box forever. */
    if (size < 24) {
        av_log(mov->fc, AV_LOG_ERROR, "Invalid tfra size %"PRIu32"\n", size);
        return AVERROR_INVALIDDATA;
    }
    av_log(mov->fc, AV_LOG_VERBOSE, "found tfra\n");

    version = avio_r8(f);
    avio_rb24(f);
    track_id = avio_rb32(f);
    fieldlength = avio_rb32(f);
    item_count = avio_rb32(f);
    entry_size = (version == 1 ? 16 : 8) + 3 + ((fieldlength >> 4) & 3) +
                 ((fieldlength >> 2) & 3) + (fieldlength & 3);
    if (item_count > (size - 24) / entry_size) {
        av_log(mov->fc, AV_LOG_ERROR, "tfra entry count %u does not fit in "
               "a box of size %"PRIu32"\n", item_count, size);
        return AVERROR_INVALIDDATA;
    }
    for (i = 0; i < item_count; i++) {
        int64_t time, offset;
        MOVTfraEntry *entry;

        if (avio_feof(f)) {
            return AVERROR_INVALIDDATA;
        }

        if (version == 1) {
            time   = avio_rb64(f);
            offset = avio_rb64(f);
        } else {
            time   = avio_rb32(f);
            offset = avio_rb32(f);
        }

        entry = av_dynarray2_add((void **)entries, nb_entries,
                                 sizeof(**entries), NULL);
        if (!entry)
            return AVERROR(ENOMEM);
        entry->track_id = track_id;
        entry->time     = time;
        entry->offset   = offset;

        for (j = 0; j < ((fieldlength >> 4) & 3) + 1; j++)
            avio_r8(f);
        for (j = 0; j < ((fieldlength >> 2) & 3) + 1; j++)
            avio_r8(f);
        for (j = 0; j < ((fieldlength >> 0) & 3) + 1; j++)
            avio_r8(f);
    }

    avio_seek(f, pos + size, SEEK_SET);
    return 0;
}

/**
 * Read the mfra at the end of the file into the fragment index.
 *
 * The index is then marked complete: the fragments are no longer looked for
 * when the file is opened, and are read when they are needed, including the
 * ones that the mfra does not list. The mfra is ignored instead if it can
 * not describe the fragments of this file.
 */
static int mov_read_mfra(MOVContext *c, AVIOContext *f)
{
    int64_t first_moof = c->fragment.moof_offset;
    int64_t stream_size = avio_size(f);
    int64_t original_pos = avio_tell(f);
    int64_t seek_ret;
    int64_t min_offset = INT64_MAX;
    MOVTfraEntry *entries = NULL;
    int nb_entries = 0;
    int ret = -1;
    if ((seek_ret = avio_seek(f, stream_size - 4, SEEK_SET)) < 0) {
        ret = seek_ret;
        goto fail;
    }
    c->mfra_size = avio_rb32(f);
    c->have_read_mfra_size = 1;
    if (!c->mfra_size || c->mfra_size > stream_size) {
        av_log(c->fc, AV_LOG_DEBUG, "doesn't look like mfra (unreasonable size)\n");
        goto fail;
    }
    if ((seek_ret = avio_seek(f, -((int64_t) c->mfra_size), SEEK_CUR)) < 0) {
        ret = seek_ret;
        goto fail;
    }
    if (avio_rb32(f) != c->mfra_size) {
        av_log(c->fc, AV_LOG_DEBUG, "doesn't look like mfra (size mismatch)\n");
        goto fail;
    }
    if (avio_rb32(f) != MKBETAG('m', 'f', 'r', 'a')) {
        av_log(c->fc, AV_LOG_DEBUG, "doesn't look like mfra (tag mismatch)\n");
        goto fail;
    }
    av_log(c->fc, AV_LOG_VERBOSE, "stream has mfra\n");
    do {
        ret = read_tfra(c, f, &entries, &nb_entries);
    } while (!ret);

    // An mfra without entries gives no hints: walk the fragments.
    if (ret >= 0 && !nb_entries)
        goto fail;
    // No offset can lie past the fragments, and the smallest one has to be
    // the first moof, the only fragment whose position is known.
    for (int i = 0; ret >= 0 && i < nb_entries; i++) {
        if (entries[i].offset >= stream_size - c->mfra_size)
            ret = AVERROR_INVALIDDATA;
        min_offset = FFMIN(min_offset, entries[i].offset);
    }
    if (ret >= 0 && min_offset != first_moof)
        ret = AVERROR_INVALIDDATA;
    if (ret < 0) {
        if (ret == AVERROR_INVALIDDATA)
            av_log(c->fc, AV_LOG_WARNING, "mfra does not match the "
                   "fragments or does not list the first one, ignoring it\n");
        goto fail;
    }

    for (int i = 0; i < nb_entries; i++) {
        // The first sample of each stream in a fragment is always a random
        // access sample.  So it's entry in the tfra can be used as the
        // initial PTS of the fragment.
        int index = update_frag_index(c, entries[i].offset);
        MOVFragmentStreamInfo *frag_stream_info =
            get_frag_stream_info(&c->frag_index, index, entries[i].track_id);
        if (frag_stream_info &&
            frag_stream_info->first_tfra_pts == AV_NOPTS_VALUE)
            frag_stream_info->first_tfra_pts = entries[i].time;
        AVStream *st = c->use_mfra_for == FF_MOV_FLAG_MFRA_DTS ? mov_find_track(c->fc, entries[i].track_id) : NULL;
        MOVStreamContext *sc = st ? st->priv_data : NULL;
        if (sc && (!sc->first_frag_offset || entries[i].offset < sc->first_frag_offset))
            sc->first_frag_offset = entries[i].offset;
    }
    ret = 0;
    c->frag_index.complete = 1;
fail:
    av_free(entries);
    seek_ret = avio_seek(f, original_pos, SEEK_SET);
    if (seek_ret < 0) {
        av_log(c->fc, AV_LOG_ERROR,
               "failed to seek back after looking for mfra\n");
        ret = seek_ret;
    }
    return ret;
}

static int set_exif_from_item(AVFormatContext *s,
                              AVPacketSideData **coded_side_data, int *nb_coded_side_data,
                              const HEIFItem *item)
{
    AVPacketSideData *sd =
        (AVPacketSideData *)av_packet_side_data_get(*coded_side_data,
                                                    *nb_coded_side_data,
                                                    AV_PKT_DATA_EXIF);
    const AVExifMetadata *ifd = &item->ifd;
    AVBufferRef *buf = NULL;
    int err;

    if (sd)
        return 0;

    err = av_exif_write(s, ifd, &buf, AV_EXIF_TIFF_HEADER);
    if (err < 0)
        return err;

    sd = av_packet_side_data_new(coded_side_data, nb_coded_side_data,
                                 AV_PKT_DATA_EXIF, buf->size, 0);
    if (!sd) {
        av_buffer_unref(&buf);
        return AVERROR(ENOMEM);
    }
    memcpy(sd->data, buf->data, buf->size);

    av_buffer_unref(&buf);

    return 0;
}

static int set_icc_profile_from_item(AVPacketSideData **coded_side_data, int *nb_coded_side_data,
                                     const HEIFItem *item)
{
    AVPacketSideData *sd =
        (AVPacketSideData *)av_packet_side_data_get(*coded_side_data,
                                                    *nb_coded_side_data,
                                                    AV_PKT_DATA_ICC_PROFILE);

    if (sd)
        return 0;

    sd = av_packet_side_data_new(coded_side_data, nb_coded_side_data,
                                 AV_PKT_DATA_ICC_PROFILE,
                                 item->icc_profile_size, 0);
    if (!sd)
        return AVERROR(ENOMEM);

    memcpy(sd->data, item->icc_profile, item->icc_profile_size);

    return 0;
}

static int set_display_matrix_from_item(AVPacketSideData **coded_side_data, int *nb_coded_side_data,
                                        const HEIFItem *item)
{
    int32_t *matrix;
    AVPacketSideData *sd =
        (AVPacketSideData *)av_packet_side_data_get(*coded_side_data,
                                                    *nb_coded_side_data,
                                                    AV_PKT_DATA_DISPLAYMATRIX);

    if (sd)
        return 0;

    sd = av_packet_side_data_new(coded_side_data, nb_coded_side_data,
                                 AV_PKT_DATA_DISPLAYMATRIX,
                                 9 * sizeof(*matrix), 0);
    if (!sd)
        return AVERROR(ENOMEM);

    matrix = (int32_t*)sd->data;
    /* rotation is in the counter-clockwise direction whereas
     * av_display_rotation_set() expects its argument to be
     * oriented clockwise, so we need to negate it. */
    av_display_rotation_set(matrix, -item->rotation);
    av_display_matrix_flip(matrix, item->hflip, item->vflip);

    return 0;
}

// Assemble all extents of a HEIF item, in order, into one contiguous buffer.
// Restores the file position on return. Callers must have checked that the
// input is seekable and that idat_offset is set when the item is idat-relative.
// A non-negative max_size bounds the amount of data read and allocated: the
// declared length is truncated to it, so a malformed oversized extent cannot
// drive the allocation. Callers should pass what their syntax actually
// consumes; a negative max_size reads the full declared length.
static int heif_read_item_data(AVFormatContext *s, const HEIFItem *item,
                               uint8_t **pbuf, int64_t *psize, int64_t max_size)
{
    MOVContext *c = s->priv_data;
    int64_t idat_offset = 0, total = 0, read = 0, pos;
    uint8_t *buf;
    int ret = 0;

    for (int i = 0; i < item->nb_extents; i++) {
        if (item->extents[i].length > INT64_MAX - total)
            return AVERROR_INVALIDDATA;
        total += item->extents[i].length;
    }
    if (total > INT_MAX)
        return AVERROR_INVALIDDATA;
    if (max_size >= 0 && total > max_size)
        total = max_size;

    if (item->is_idat_relative) {
        if (!c->idat_offset)
            return AVERROR_INVALIDDATA;
        idat_offset = c->idat_offset;
    }

    buf = av_malloc(total ? total : 1);
    if (!buf)
        return AVERROR(ENOMEM);

    pos = avio_tell(s->pb);
    for (int i = 0; i < item->nb_extents && read < total; i++) {
        int64_t offset = item->extents[i].offset;
        int len = item->extents[i].length;
        int err;

        if (len > total - read)
            len = total - read;

        if (idat_offset > INT64_MAX - offset ||
            avio_seek(s->pb, offset + idat_offset, SEEK_SET) < 0) {
            ret = AVERROR_INVALIDDATA;
            goto fail;
        }
        err = avio_read(s->pb, buf + read, len);
        if (err != len) {
            ret = err < 0 ? err : AVERROR_INVALIDDATA;
            goto fail;
        }
        read += len;
    }
    avio_seek(s->pb, pos, SEEK_SET);

    *pbuf = buf;
    *psize = total;
    return 0;

fail:
    av_free(buf);
    avio_seek(s->pb, pos, SEEK_SET);

    return ret;
}

static int read_image_grid(AVFormatContext *s, const HEIFGroup *grid,
                           AVStreamGroupTileGrid *tile_grid)
{
    MOVContext *c = s->priv_data;
    const HEIFItem *item = grid->item;
    int64_t coded_width = 0, coded_height = 0;
    int64_t x = 0, y = 0;
    int64_t buf_size;
    int i = 0;
    int tile_rows, tile_cols;
    int flags, size;
    FFIOContext pbctx;
    AVIOContext *pb;
    uint8_t *buf;
    int ret;

    if (!(s->pb->seekable & AVIO_SEEKABLE_NORMAL)) {
        av_log(c->fc, AV_LOG_INFO, "grid box with non seekable input\n");
        return AVERROR_PATCHWELCOME;
    }
    if (item->is_idat_relative) {
        if (!c->idat_offset) {
            av_log(c->fc, AV_LOG_ERROR, "missing idat box required by the image grid\n");
            return AVERROR_INVALIDDATA;
        }
    }

    // The grid syntax this reader consumes is bounded by its header:
    // version, flags, the row/column counts and the two output size
    // fields, 12 bytes at most.
    ret = heif_read_item_data(s, item, &buf, &buf_size, 12);
    if (ret < 0)
        return ret;

    pb = &pbctx.pub;
    ffio_init_read_context(&pbctx, buf, buf_size);

    avio_r8(pb);    /* version */
    flags = avio_r8(pb);

    tile_rows = avio_r8(pb) + 1;
    tile_cols = avio_r8(pb) + 1;
    /* actual width and height of output image */
    tile_grid->width  = (flags & 1) ? avio_rb32(pb) : avio_rb16(pb);
    tile_grid->height = (flags & 1) ? avio_rb32(pb) : avio_rb16(pb);

    av_log(c->fc, AV_LOG_TRACE, "grid: grid_rows %d grid_cols %d output_width %d output_height %d\n",
           tile_rows, tile_cols, tile_grid->width, tile_grid->height);

    av_free(buf);

    size = tile_rows * tile_cols;
    tile_grid->nb_tiles = grid->nb_items;

    if (tile_grid->nb_tiles != size)
        return AVERROR_INVALIDDATA;

    for (int i = 0; i < tile_cols; i++)
        coded_width  += grid->item_list[i]->width;
    for (int i = 0; i < size; i += tile_cols)
        coded_height += grid->item_list[i]->height;

    if (coded_width > INT_MAX || coded_height > INT_MAX)
        return AVERROR_INVALIDDATA;
    if (coded_width == 0 || coded_height == 0)
        return AVERROR_INVALIDDATA;

    tile_grid->coded_width  = coded_width;
    tile_grid->coded_height = coded_height;

    tile_grid->offsets = av_calloc(tile_grid->nb_tiles, sizeof(*tile_grid->offsets));
    if (!tile_grid->offsets)
        return AVERROR(ENOMEM);

    while (y < tile_grid->coded_height) {
        int left_col = i;

        while (x < tile_grid->coded_width) {
            if (i == tile_grid->nb_tiles)
                return AVERROR_INVALIDDATA;

            tile_grid->offsets[i].idx        = grid->item_idx_list[i];
            tile_grid->offsets[i].horizontal = x;
            tile_grid->offsets[i].vertical   = y;

            x += grid->item_list[i++]->width;
        }

        if (x > tile_grid->coded_width) {
            av_log(c->fc, AV_LOG_ERROR, "Non uniform HEIF tiles\n");
            return AVERROR_INVALIDDATA;
        }

        x  = 0;
        y += grid->item_list[left_col]->height;
    }

    if (y > tile_grid->coded_height || i != tile_grid->nb_tiles) {
        av_log(c->fc, AV_LOG_ERROR, "Non uniform HEIF tiles\n");
        return AVERROR_INVALIDDATA;
    }

    return 0;
}

static int read_image_iovl(AVFormatContext *s, const HEIFGroup *grid,
                           AVStreamGroupTileGrid *tile_grid)
{
    MOVContext *c = s->priv_data;
    const HEIFItem *item = grid->item;
    uint16_t canvas_fill_value[4];
    int64_t buf_size;
    int ret = 0, flags;
    FFIOContext pbctx;
    AVIOContext *pb;
    uint8_t *buf;

    if (!(s->pb->seekable & AVIO_SEEKABLE_NORMAL)) {
        av_log(c->fc, AV_LOG_INFO, "iovl box with non seekable input\n");
        return AVERROR_PATCHWELCOME;
    }
    if (item->is_idat_relative) {
        if (!c->idat_offset) {
            av_log(c->fc, AV_LOG_ERROR, "missing idat box required by the image overlay\n");
            return AVERROR_INVALIDDATA;
        }
    }

    // The overlay syntax this reader consumes is bounded by its header
    // (version, flags, the four canvas fill values and the two output size
    // fields, 18 bytes at most) plus one offset pair per referenced item.
    ret = heif_read_item_data(s, item, &buf, &buf_size,
                              18 + (int64_t)grid->nb_items * 8);
    if (ret < 0)
        return ret;

    pb = &pbctx.pub;
    ffio_init_read_context(&pbctx, buf, buf_size);

    avio_r8(pb);    /* version */
    flags = avio_r8(pb);

    for (int i = 0; i < 4; i++)
        canvas_fill_value[i] = avio_rb16(pb);
    av_log(c->fc, AV_LOG_TRACE, "iovl: canvas_fill_value { %u, %u, %u, %u }\n",
           canvas_fill_value[0], canvas_fill_value[1],
           canvas_fill_value[2], canvas_fill_value[3]);
    for (int i = 0; i < 4; i++)
        tile_grid->background[i] = canvas_fill_value[i];

    /* actual width and height of output image */
    tile_grid->width        =
    tile_grid->coded_width  = (flags & 1) ? avio_rb32(pb) : avio_rb16(pb);
    tile_grid->height       =
    tile_grid->coded_height = (flags & 1) ? avio_rb32(pb) : avio_rb16(pb);

    av_log(c->fc, AV_LOG_TRACE, "iovl: output_width %d, output_height %d\n",
           tile_grid->width, tile_grid->height);

    tile_grid->nb_tiles = grid->nb_items;
    tile_grid->offsets = av_malloc_array(tile_grid->nb_tiles, sizeof(*tile_grid->offsets));
    if (!tile_grid->offsets) {
        ret = AVERROR(ENOMEM);
        goto fail;
    }

    for (int i = 0; i < tile_grid->nb_tiles; i++) {
        tile_grid->offsets[i].idx        = grid->item_idx_list[i];
        tile_grid->offsets[i].horizontal = (flags & 1) ? avio_rb32(pb) : avio_rb16(pb);
        tile_grid->offsets[i].vertical   = (flags & 1) ? avio_rb32(pb) : avio_rb16(pb);
        av_log(c->fc, AV_LOG_TRACE, "iovl: stream_idx[%d] %u, "
                                    "horizontal_offset[%d] %d, vertical_offset[%d] %d\n",
               i, tile_grid->offsets[i].idx,
               i, tile_grid->offsets[i].horizontal, i, tile_grid->offsets[i].vertical);
    }

fail:
    av_free(buf);

    return ret;
}

static int mov_parse_exif_item(AVFormatContext *s, HEIFItem *item, const HEIFItem *ref)
{
    MOVContext *c = s->priv_data;
    AVExifMetadata *ifd = &item->ifd;
    uint8_t *buf;
    int64_t buf_size;
    unsigned orientation_id = av_exif_get_tag_id("Orientation");
    int err;

    if (!(s->pb->seekable & AVIO_SEEKABLE_NORMAL)) {
        av_log(c->fc, AV_LOG_WARNING, "Exif metadata with non seekable input\n");
        return AVERROR_PATCHWELCOME;
    }
    if (ref->is_idat_relative) {
        if (!c->idat_offset) {
            av_log(c->fc, AV_LOG_ERROR, "missing idat box required by the Exif metadata\n");
            return AVERROR_INVALIDDATA;
        }
    }

    err = heif_read_item_data(s, ref, &buf, &buf_size, -1);
    if (err < 0)
        return err;

    // HEIF spec states that Exif metadata is informative. The irot item property is
    // the normative source of rotation information. So we remove any Orientation tag
    // present in the Exif buffer.
    err = av_exif_parse_buffer(s, buf, buf_size, ifd, AV_EXIF_T_OFF);
    av_free(buf);
    if (err < 0) {
        av_log(s, AV_LOG_ERROR, "Unable to parse Exif metadata\n");
        goto fail;
    }

    err = av_exif_remove_entry(s, ifd, orientation_id, 0);
    if (err < 0)
        goto fail;

    return 0;
fail:
    av_exif_free(ifd);

    return err;
}

static int mov_apply_heif_item_references(AVFormatContext *s, HEIFItem *item,
                                          AVPacketSideData **coded_side_data,
                                          int *nb_coded_side_data)
{
    int err;

    /* exif */
    if (item->ifd.count) {
        err = set_exif_from_item(s, coded_side_data, nb_coded_side_data, item);
        if (err < 0)
            return err;
    }

    /* rotation */
    if (item->rotation || item->hflip || item->vflip) {
        err = set_display_matrix_from_item(coded_side_data, nb_coded_side_data, item);
        if (err < 0)
            return err;
    }

    /* ICC profile */
    if (item->icc_profile_size) {
        err = set_icc_profile_from_item(coded_side_data, nb_coded_side_data, item);
        if (err < 0)
            return err;
    }

    return 0;
}

static int mov_parse_heif_item_references(AVFormatContext *s, HEIFItem *item,
                                          AVPacketSideData **coded_side_data,
                                          int *nb_coded_side_data)
{
    MOVContext *mov = s->priv_data;
    int err;

    for (int j = 0; j < item->nb_iref_from_list; j++) {
        HEIFItem *ref = get_heif_item(mov, item->iref_from_list[j].item_id);

        av_assert0(ref);
        switch(ref->type) {
        case MKTAG('E','x','i','f'):
            err = mov_parse_exif_item(s, item, ref);
            if (err < 0 && (s->error_recognition & AV_EF_EXPLODE))
                return err;
            break;
        default:
            break;
        }
    }

    err = mov_apply_heif_item_references(s, item, coded_side_data, nb_coded_side_data);
    if (err < 0)
        return err;

    return 0;
}

static int mov_parse_tiles(AVFormatContext *s)
{
    MOVContext *mov = s->priv_data;

    for (int i = 0; i < mov->nb_heif_group; i++) {
        AVStreamGroup *stg;
        AVStreamGroupTileGrid *tile_grid;
        const HEIFGroup *grid = &mov->heif_group[i];
        int err;

        if (!grid->item || (grid->item->type != MKTAG('g','r','i','d') &&
                            grid->item->type != MKTAG('i','o','v','l')))
            continue;

        stg = avformat_stream_group_create(s, AV_STREAM_GROUP_PARAMS_TILE_GRID, NULL);
        if (!stg)
            return AVERROR(ENOMEM);

        stg->id = grid->item->item_id;
        tile_grid = stg->params.tile_grid;

        for (int j = 0; j < grid->nb_items; j++) {
            int tile_id = grid->item_id_list[j];
            HEIFItem *item = get_heif_item(mov, tile_id);
            AVStream *st;

            if (!item) {
                av_log(s, AV_LOG_WARNING, "HEIF item id %d referenced by grid id %d doesn't "
                                          "exist\n",
                       tile_id, grid->item->item_id);
                ff_remove_stream_group(s, stg);
                stg = NULL;
                break;
            }

            st = item->st;
            if (!st) {
                av_log(s, AV_LOG_WARNING, "HEIF item id %d from grid id %d doesn't "
                                          "reference a stream\n",
                       tile_id, grid->item->item_id);
                ff_remove_stream_group(s, stg);
                stg = NULL;
                break;
            }

            grid->item_list[j] = item;
            grid->item_idx_list[j] = stg->nb_entries;

            err = avformat_stream_group_add_stream(stg, st);
            if (err < 0) {
                int l;
                if (err != AVERROR(EEXIST))
                    return err;

                for (l = 0; l < stg->nb_entries; l++)
                    if (stg->entries[l]->stream->index == st->index)
                        break;
                av_assert0(l < stg->nb_entries);
                grid->item_idx_list[j] = l;
            }

            if (item->item_id != mov->primary_item_id)
                st->disposition |= AV_DISPOSITION_DEPENDENT;
        }
        if (!stg)
            continue;

        switch (grid->item->type) {
        case MKTAG('g','r','i','d'):
            err = read_image_grid(s, grid, tile_grid);
            break;
        case MKTAG('i','o','v','l'):
            err = read_image_iovl(s, grid, tile_grid);
            break;
        default:
            av_assert0(0);
        }
        if (err < 0)
            return err;

        err = mov_parse_heif_item_references(s, grid->item, &stg->coded_side_data,
                                                            &stg->nb_coded_side_data);
        if (err < 0)
            return err;

        if (grid->item->name)
            av_dict_set(&stg->metadata, "title", grid->item->name, 0);
        if (grid->item->item_id == mov->primary_item_id)
            stg->disposition |= AV_DISPOSITION_DEFAULT;

        grid->item->stg = stg;
    }

    return 0;
}

static int mov_parse_heif_layered_video_tmap(AVFormatContext *s, const HEIFGroup *tmap)
{
    MOVContext *mov = s->priv_data;
    AVStreamGroup *stg;
    AVStreamGroupLayeredVideo *layered_video;
    AVGainMapParams *gain = NULL;
    uint8_t *payload = NULL;
    int64_t payload_size;
    size_t gain_size;
    int err;

    if (!(s->pb->seekable & AVIO_SEEKABLE_NORMAL)) {
        av_log(s, AV_LOG_WARNING, "tmap box with non seekable input\n");
        return 0;
    }

    stg = avformat_stream_group_create(s, AV_STREAM_GROUP_PARAMS_GAIN_MAP, NULL);
    if (!stg)
        return AVERROR(ENOMEM);

    stg->id = tmap->item->item_id;
    layered_video = stg->params.layered_video;

    for (int j = 0; j < tmap->nb_items; j++) {
        int item_id = tmap->item_id_list[j];
        HEIFItem *item = get_heif_item(mov, item_id);
        AVStreamGroup *child_stg;
        AVStream *st;

        if (!item) {
            av_log(s, AV_LOG_WARNING, "HEIF item id %d referenced by tmap id %d doesn't "
                                      "exist\n",
                   item_id, tmap->item->item_id);
            ff_remove_stream_group(s, stg);
            return 0;
        }

        st = item->st;
        child_stg = item->stg;
        if (!st && !child_stg) {
            av_log(s, AV_LOG_WARNING, "HEIF item id %d from tmap id %d doesn't "
                                      "reference a stream or tmap\n",
                   item_id, tmap->item->item_id);
            ff_remove_stream_group(s, stg);
            return 0;
        }
        av_assert0(!st != !child_stg);

        tmap->item_list[j] = item;

        if (st)
            err = avformat_stream_group_add_stream(stg, st);
        else
            err = avformat_stream_group_add_stream_group(stg, child_stg);
        if (err < 0) {
            if (err == AVERROR(EEXIST))
                err = AVERROR_INVALIDDATA;

            return err;
        }

        if ((item->flags & MOV_INFE_FLAG_HIDDEN)) {
            if (st)
                st->disposition |= AV_DISPOSITION_DEPENDENT;
            else
                child_stg->disposition |= AV_DISPOSITION_DEPENDENT;
        }
    }

    layered_video->width  = tmap->item->width;
    layered_video->height = tmap->item->height;

    if (tmap->item->is_idat_relative) {
        if (!mov->idat_offset) {
            av_log(s, AV_LOG_ERROR, "Missing idat box required by the tmap\n");
            return AVERROR_INVALIDDATA;
        }
    }

    gain = av_gain_map_params_alloc(&gain_size);
    if (!gain)
        return AVERROR(ENOMEM);

    err = heif_read_item_data(s, tmap->item, &payload, &payload_size, -1);
    if (err < 0)
        goto fail;
    if (payload_size < 1) {
        err = AVERROR_INVALIDDATA;
        goto fail;
    }

    // The first byte of the tmap item is the version, the ISO 21496-1 gain
    // map payload starts right after it.
    err = av_gain_map_params_from_iso21496(gain, payload + 1, payload_size - 1);
    av_freep(&payload);
    if (err < 0) {
        av_log(s, AV_LOG_ERROR, "Invalid ISO 21496-1 gain map payload\n");
        ff_remove_stream_group(s, stg);
        err = (s->error_recognition & (AV_EF_COMPLIANT|AV_EF_EXPLODE)) ? AVERROR_INVALIDDATA : 0;
        goto fail;
    }
    for (int j = 0; j < tmap->nb_items; j++) {
        HEIFItem *item = tmap->item_list[j];
        AVPacketSideData *sd;
        AVPacketSideData **coded_side_data;
        int *nb_coded_side_data;

        if (!(item->flags & MOV_INFE_FLAG_HIDDEN))
            continue;

        layered_video->el_index = j;

        if (item->st) {
            coded_side_data    = &item->st->codecpar->coded_side_data;
            nb_coded_side_data = &item->st->codecpar->nb_coded_side_data;
        } else {
            av_assert0(item->stg);
            coded_side_data    = &item->stg->coded_side_data;
            nb_coded_side_data = &item->stg->nb_coded_side_data;
        }

        sd = av_packet_side_data_add(coded_side_data, nb_coded_side_data,
                                     AV_PKT_DATA_GAIN_MAP_PARAMS,
                                     (uint8_t *)gain, gain_size, 0);
        if (!sd) {
            av_free(gain);
            return AVERROR(ENOMEM);
        }
        gain = NULL;

        for (int k = 0; k < item->nb_iref_to_list; k++) {
            HEIFItem *ref = get_heif_item(mov, item->iref_to_list[k].item_id);

            av_assert0(ref);
            // Remove auxl reference so we don't create the same group we made with
            // this tmap using it. Strictly speaking, the chances for Apple style
            // Exif values being present on a base item referenced by a tmap item
            // are very low, but better safe than sorry.
            if (item->iref_to_list[k].type == MKTAG('a','u','x','l') &&
                (ref == tmap->item_list[!j])) {
                if (k != (item->nb_iref_to_list - 1))
                    item->iref_to_list[k] = item->iref_to_list[item->nb_iref_to_list - 1];
                --item->nb_iref_to_list;
                break;
            }
        }
        break;
    }
    av_free(gain);

    err = mov_parse_heif_item_references(s, tmap->item, &stg->coded_side_data,
                                                        &stg->nb_coded_side_data);
    if (err < 0)
        return err;

    if (tmap->item->name)
        av_dict_set(&stg->metadata, "title", tmap->item->name, 0);
    if (tmap->item->item_id == mov->primary_item_id)
        stg->disposition |= AV_DISPOSITION_DEFAULT;

    tmap->item->stg = stg;

    return 0;
fail:
    av_free(gain);
    av_free(payload);

    return err;
}

static int mov_parse_heif_layered_video_auxl_alpha(AVFormatContext *s,
                                                   HEIFItem *base, HEIFItem *alpha)
{
    AVStreamGroupLayeredVideo *layered_video;
    AVStreamGroup *stg;
    int err;

    if ((!alpha->st && !alpha->stg) ||
        (!base->st && !base->stg)) {
        av_log(s, AV_LOG_WARNING, "HEIF alpha id %d or its base doesn't reference "
                                  "a stream or group\n",
               alpha->item_id);
        return 0;
    }

    stg = avformat_stream_group_create(s, AV_STREAM_GROUP_PARAMS_ALPHA, NULL);
    if (!stg)
        return AVERROR(ENOMEM);

    stg->id = alpha->item_id;
    layered_video = stg->params.layered_video;

    layered_video->width  = base->width;
    layered_video->height = base->height;
    layered_video->el_index = 1;

    av_assert0(!base->st != !base->stg);
    if (base->st)
        err = avformat_stream_group_add_stream(stg, base->st);
    else
        err = avformat_stream_group_add_stream_group(stg, base->stg);
    if (err < 0) {
        if (err == AVERROR(EEXIST))
            err = AVERROR_INVALIDDATA;
        return err;
    }

    av_assert0(!alpha->st != !alpha->stg);
    if (alpha->st)
        err = avformat_stream_group_add_stream(stg, alpha->st);
    else
        err = avformat_stream_group_add_stream_group(stg, alpha->stg);
    if (err < 0) {
        if (err == AVERROR(EEXIST))
            err = AVERROR_INVALIDDATA;
        return err;
    }

    // Apply all references from the base image to the Alpha group
    err = mov_apply_heif_item_references(s, base, &stg->coded_side_data,
                                                  &stg->nb_coded_side_data);
    if (err < 0)
        return err;

    return 0;
}

// Parse Apple style Gain Map metadata from Exif values
// See https://developer.apple.com/documentation/appkit/applying-apple-hdr-effect-to-your-photos
static int mov_parse_heif_layered_video_auxl_gmap(AVFormatContext *s,
                                             HEIFItem *base, HEIFItem *gain_map)
{
    AVStreamGroupLayeredVideo *layered_video;
    AVStreamGroup *stg;
    AVGainMapParams *gain;
    AVPacketSideData **coded_side_data;
    int *nb_coded_side_data;
    AVExifEntry *entry, *maker33 = NULL, *maker48 = NULL;
    double maker_33 = 0.0, maker_48 = 0.0, headroom;
    size_t gain_size;
    int err;

    if ((!gain_map->st && !gain_map->stg) ||
        (!base->st && !base->stg)) {
        av_log(s, AV_LOG_WARNING, "HEIF gain_map id %d or its base doesn't reference "
                                  "a stream or group\n",
               gain_map->item_id);
        return 0;
    }

    if (!base->ifd.count)
        return 0;

    err = av_exif_get_entry(s, &base->ifd, 0x8769, 0, &entry);
    if (err > 0)
        err = av_exif_get_entry(s, &entry->value.ifd, 0x927c, 0, &entry);
    if (err > 0) {
        av_exif_get_entry(s, &entry->value.ifd, 0x21, 0, &maker33);
        av_exif_get_entry(s, &entry->value.ifd, 0x30, 0, &maker48);
    }
    if ((!maker33 && !maker48) ||
        (maker33 && (maker33->type != AV_TIFF_SRATIONAL || !maker33->count)) ||
        (maker48 && (maker48->type != AV_TIFF_SRATIONAL || !maker48->count)))
        return 0;

    if (maker33)
        maker_33 = av_q2d(*maker33->value.rat);
    if (maker48)
        maker_48 = av_q2d(*maker48->value.rat);

    if (maker_33 < 1.0) {
        if (maker_48 <= 0.01) {
            headroom = -20.0 * maker_48 + 1.8;
        } else {
            headroom = -0.101 * maker_48 + 1.601;
        }
    } else {
        if (maker_48 <= 0.01) {
            headroom = -70.0 * maker_48 + 3.0;
        } else {
            headroom = -0.303 * maker_48 + 2.303;
        }
    }
    if (headroom <= 0.0)
        return 0;

    stg = avformat_stream_group_create(s, AV_STREAM_GROUP_PARAMS_GAIN_MAP, NULL);
    if (!stg)
        return AVERROR(ENOMEM);

    stg->id = gain_map->item_id;
    layered_video = stg->params.layered_video;

    layered_video->width  = base->width;
    layered_video->height = base->height;
    layered_video->el_index = 1;

    av_assert0(!base->st != !base->stg);
    if (base->st)
        err = avformat_stream_group_add_stream(stg, base->st);
    else
        err = avformat_stream_group_add_stream_group(stg, base->stg);
    if (err < 0) {
        if (err == AVERROR(EEXIST))
            err = AVERROR_INVALIDDATA;
        return err;
    }

    av_assert0(!gain_map->st != !gain_map->stg);
    if (gain_map->st) {
        coded_side_data    = &gain_map->st->codecpar->coded_side_data;
        nb_coded_side_data = &gain_map->st->codecpar->nb_coded_side_data;
        err = avformat_stream_group_add_stream(stg, gain_map->st);
    } else {
        coded_side_data    = &gain_map->stg->coded_side_data;
        nb_coded_side_data = &gain_map->stg->nb_coded_side_data;
        err = avformat_stream_group_add_stream_group(stg, gain_map->stg);
    }
    if (err < 0) {
        if (err == AVERROR(EEXIST))
            err = AVERROR_INVALIDDATA;
        return err;
    }

    gain = av_gain_map_params_alloc(&gain_size);
    if (!gain)
        return AVERROR(ENOMEM);

    gain->use_base_color_space         = 1;
    gain->alternate_hdr_headroom       = av_d2q(headroom, INT_MAX);
    gain->nb_channels                  = 1;
    gain->channels[0].base_offset      = (AVRational) { 0, 1 };
    gain->channels[0].alternate_offset = (AVRational) { 0, 1 };
    gain->channels[0].gain_map_max     = gain->alternate_hdr_headroom;

    AVPacketSideData *sd = av_packet_side_data_add(coded_side_data, nb_coded_side_data,
                                                   AV_PKT_DATA_GAIN_MAP_PARAMS,
                                                   (uint8_t *)gain, gain_size, 0);
    if (!sd) {
        av_free(gain);
        return AVERROR(ENOMEM);
    }

    // Apply all references from the base image except Exif to the Gain Map group
    int count = base->ifd.count;
    base->ifd.count = 0;
    err = mov_apply_heif_item_references(s, base, &stg->coded_side_data,
                                                  &stg->nb_coded_side_data);
    base->ifd.count = count;
    if (err < 0)
        return err;

    return 0;
}

static int mov_parse_heif_layered_video(AVFormatContext *s)
{
    MOVContext *mov = s->priv_data;
    int err;

    for (int i = 0; i < mov->nb_heif_group; i++) {
        const HEIFGroup *tmap = &mov->heif_group[i];

        if (!tmap->item)
            continue;

        switch (tmap->item->type) {
        case MKTAG('t','m','a','p'):
            err = mov_parse_heif_layered_video_tmap(s, tmap);
            if (err < 0)
                return err;
            break;
        default:
            break;
        }
    }

    for (int i = 0; i < mov->nb_heif_item; i++) {
        HEIFItem *item = mov->heif_item[i];
        int err;

        if (!item)
            continue;

        for (int j = 0; j < item->nb_iref_to_list; j++) {
            HEIFItem *ref = get_heif_item(mov, item->iref_to_list[j].item_id);

            av_assert0(ref);
            switch(item->iref_to_list[j].type) {
            case MKTAG('a','u','x','l'):
                if (item->is_alpha) {
                    err = mov_parse_heif_layered_video_auxl_alpha(s, ref, item);
                    if (err < 0)
                       return err;
                    break;
                }
                if (item->is_gainmap) {
                    err = mov_parse_heif_layered_video_auxl_gmap(s, ref, item);
                    if (err < 0)
                       return err;
                    break;
                }
            }
        }
    }

    return 0;
}

// ISO/IEC 14496-12 8.11.3.1/8.11.3.3: the last extent of an item may declare
// a zero length, meaning it runs to the end of the referenced container (the
// file, or the idat box for idat-relative items).
static int mov_resolve_implied_extents(MOVContext *mov, AVIOContext *pb)
{
    for (int i = 0; i < mov->nb_heif_item; i++) {
        HEIFItem *item = mov->heif_item[i];
        HEIFItemExtent *extent;
        int64_t container_size;

        if (!item || !item->has_implied_length)
            continue;
        if (item->is_idat_relative) {
            if (!mov->idat_offset)
                return AVERROR_INVALIDDATA;
            container_size = mov->idat_size;
        } else
            container_size = avio_size(pb);
        extent = &item->extents[item->nb_extents - 1];
        if (container_size < 0 || extent->offset > container_size)
            return AVERROR_INVALIDDATA;
        extent->length = container_size - extent->offset;
        item->has_implied_length = 0;
    }

    return 0;
}

static int mov_parse_heif_items(AVFormatContext *s)
{
    MOVContext *mov = s->priv_data;
    int err;

    err = mov_resolve_implied_extents(mov, s->pb);
    if (err < 0)
        return err;

    for (int i = 0; i < mov->nb_heif_item; i++) {
        HEIFItem *item = mov->heif_item[i];
        MOVStreamContext *sc;
        AVStream *st;
        int64_t offset = 0, extent_total = 0;

        if (!item)
            continue;
        if (!item->st) {
            continue;
        }
        if (item->is_idat_relative) {
            if (!mov->idat_offset) {
                av_log(s, AV_LOG_ERROR, "Missing idat box for item %d\n", item->item_id);
                return AVERROR_INVALIDDATA;
            }
            offset = mov->idat_offset;
        }

        st = item->st;
        sc = st->priv_data;
        st->codecpar->width  = item->width;
        st->codecpar->height = item->height;

        for (int j = 0; j < item->nb_extents; j++) {
            if (item->extents[j].length > INT64_MAX - extent_total)
                return AVERROR_INVALIDDATA;
            extent_total += item->extents[j].length;
        }

        // AVIndexEntry.size is a signed 30-bit field; sums beyond 0x1FFFFFFF
        // read back as negative sample sizes, which makes the packet assembly
        // loop run zero times and report success. Reject such sums before
        // indexing instead of storing a wrapped value.
        if (extent_total > 0x1FFFFFFF) {
            av_log(s, AV_LOG_ERROR, "Aggregate sample size %"PRId64" is too large\n",
                   extent_total);
            return AVERROR_INVALIDDATA;
        }

        sc->sample_size  = sc->stsz_sample_size = extent_total;
        sc->sample_count = 1;

        err = sanity_checks(s, sc, st->index);
        if (err)
            return AVERROR_INVALIDDATA;

        if (item->nb_extents > 1) {
            // The segments of a multi-extent item are not contiguous in the
            // file, so mov_read_packet() assembles packets segment by segment.
            sc->heif_extents = av_malloc_array(item->nb_extents, sizeof(*sc->heif_extents));
            if (!sc->heif_extents)
                return AVERROR(ENOMEM);
            for (int j = 0; j < item->nb_extents; j++) {
                if (offset > INT64_MAX - item->extents[j].offset)
                    return AVERROR_INVALIDDATA;
                sc->heif_extents[j].offset = item->extents[j].offset + offset;
                sc->heif_extents[j].length = item->extents[j].length;
            }
            sc->nb_heif_extents = item->nb_extents;
        }

        if (offset > INT64_MAX - item->extents[0].offset)
            return AVERROR_INVALIDDATA;

        sc->chunk_offsets[0] = item->extents[0].offset + offset;

        err = mov_parse_heif_item_references(s, item, &st->codecpar->coded_side_data,
                                                      &st->codecpar->nb_coded_side_data);
        if (err < 0)
            return err;

        if (item->name)
            av_dict_set(&st->metadata, "title", item->name, 0);
        if (item->item_id == mov->primary_item_id)
            st->disposition |= AV_DISPOSITION_DEFAULT;

        err = mov_build_index(mov, st);
        if (err < 0)
            return err;
    }

    err = mov_parse_tiles(s);
    if (err < 0)
        return err;

    err = mov_parse_heif_layered_video(s);
    if (err < 0)
        return err;

    return 0;
}

static int mov_parse_tmcd_streams(AVFormatContext *s)
{
    int err;

    for (int i = 0; i < s->nb_streams; i++) {
        AVStreamGroup *stg;
        const AVDictionaryEntry *tcr;
        AVStream *st = s->streams[i];

        if (st->codecpar->codec_tag != MKTAG('t','m','c','d'))
            continue;

        stg = avformat_stream_group_create(s, AV_STREAM_GROUP_PARAMS_TREF, NULL);
        if (!stg)
            return AVERROR(ENOMEM);

        stg->id = st->id;
        tcr = av_dict_get(st->metadata, "timecode", NULL, 0);

        for (int j = 0; j < s->nb_streams; j++) {
            AVStream *st2 = s->streams[j];
            MOVStreamContext *sc2 = st2->priv_data;
            MovTref *tag = mov_find_tref_tag(sc2, MKTAG('t','m','c','d'));

            if (!tag)
                continue;

            for (int k = 0; k < tag->nb_id; k++) {
                if (tag->id[k] != st->id)
                    continue;

                err = avformat_stream_group_add_stream(stg, st2);
                if (err < 0)
                    return err;

                if (tcr)
                    av_dict_set(&st2->metadata, "timecode", tcr->value, AV_DICT_DONT_OVERWRITE);
            }
        }

        if (!stg->nb_entries) {
            ff_remove_stream_group(s, stg);
            continue;
        }

        err = avformat_stream_group_add_stream(stg, st);
        if (err < 0)
            return err;

        stg->params.tref->metadata_index = stg->nb_entries - 1;
    }
    export_orphan_timecode(s);

    return 0;
}

static AVStream *mov_find_reference_track(AVFormatContext *s, AVStream *st,
                                          uint32_t *tref_id, int nb_tref_id, int first_index)
{
    if (!nb_tref_id)
        return NULL;

    for (int i = first_index; i < s->nb_streams; i++)
        for (int j = 0; j < nb_tref_id; j++)
            if (s->streams[i]->index != st->index &&
                s->streams[i]->id == tref_id[j])
                return s->streams[i];

    return NULL;
}

static int mov_parse_cdsc_and_rndr_streams(AVFormatContext *s)
{
    static const uint32_t tref_tags[] = {
        MKTAG('c','d','s','c'),
        MKTAG('r','n','d','r'),
    };

    int err;

    // Don't try to add a group if there's only one track
    if (s->nb_streams <= 1)
        return 0;

    for (int i = 0; i < s->nb_streams; i++) {
        AVStream *st = s->streams[i];
        MOVStreamContext *sc = st->priv_data;

        for (int c = 0; c < FF_ARRAY_ELEMS(tref_tags); c++) {
            AVStreamGroup *stg;
            AVStream *st_ref;
            MovTref *tag = mov_find_tref_tag(sc, tref_tags[c]);

            if (!tag)
                continue;

            st_ref = mov_find_reference_track(s, st, tag->id, tag->nb_id, 0);
            if (!st_ref) {
                av_log(s, AV_LOG_WARNING, "Failed to find referenced stream\n");
                continue;
            }

            stg = avformat_stream_group_create(s, AV_STREAM_GROUP_PARAMS_TREF, NULL);
            if (!stg)
                return AVERROR(ENOMEM);

            stg->id = st_ref->id;

            err = avformat_stream_group_add_stream(stg, st_ref);
            if (err < 0)
                return err;

            err = avformat_stream_group_add_stream(stg, st);
            if (err < 0)
                return err;

            stg->params.tref->metadata_index = stg->nb_entries - 1;
        }
    }

    return 0;
}

static int mov_parse_lcevc_streams(AVFormatContext *s)
{
    int err;

    // Don't try to add a group if there's only one track
    if (s->nb_streams <= 1)
        return 0;

    for (int i = 0; i < s->nb_streams; i++) {
        AVStreamGroup *stg;
        AVStream *st = s->streams[i];
        AVStream *st_base;
        MOVStreamContext *sc = st->priv_data;
        MovTref *tag = mov_find_tref_tag(sc, MKTAG('s','b','a','s'));
        int j = 0;

        /* Find an enhancement stream. */
        if (st->codecpar->codec_id != AV_CODEC_ID_LCEVC || !tag)
            continue;

        stg = avformat_stream_group_create(s, AV_STREAM_GROUP_PARAMS_LCEVC, NULL);
        if (!stg)
            return AVERROR(ENOMEM);

        stg->id = st->id;
        stg->params.layered_video->width  = st->codecpar->width;
        stg->params.layered_video->height = st->codecpar->height;

        while (st_base = mov_find_reference_track(s, st, tag->id, tag->nb_id, j)) {
            err = avformat_stream_group_add_stream(stg, st_base);
            if (err < 0)
                return err;

            j = st_base->index + 1;
        }
        if (!j) {
            int loglevel = (s->error_recognition & AV_EF_EXPLODE) ? AV_LOG_ERROR : AV_LOG_WARNING;
            av_log(s, loglevel, "Failed to find base stream for LCEVC stream\n");
            ff_remove_stream_group(s, stg);
            if (s->error_recognition & AV_EF_EXPLODE)
                return AVERROR_INVALIDDATA;
            continue;
        }

        err = avformat_stream_group_add_stream(stg, st);
        if (err < 0)
            return err;

        stg->params.layered_video->el_index = stg->nb_entries - 1;
    }

    return 0;
}

static int mov_parse_dovi_streams(AVFormatContext *s)
{
    int err;

    if (s->nb_streams <= 1)
        return 0;

    /* Identify legacy dual-track Dolby Vision profile 7 carriage per Annex
     * C of "Dolby Vision Streams Within the ISO Base Media File Format",
     * v2.7.1. The 'vdep' track reference type is shared with depth video
     * and multi-view dependencies. The spec-mandated DV-specific sample
     * entry combined with the dvcC configuration record disambiguates
     * those uses. */
    for (int i = 0; i < s->nb_streams; i++) {
        AVStreamGroup *stg;
        AVStream *st = s->streams[i];
        AVStream *st_base;
        MOVStreamContext *sc = st->priv_data;
        MovTref *tag = mov_find_tref_tag(sc, MKTAG('v','d','e','p'));
        const AVPacketSideData *sd;
        const AVDOVIDecoderConfigurationRecord *dovi;

        if (st->codecpar->codec_id != AV_CODEC_ID_HEVC || !tag)
            continue;

        if (st->codecpar->codec_tag != MKTAG('d','v','h','e') &&
            st->codecpar->codec_tag != MKTAG('d','v','h','1'))
            continue;

        sd = av_packet_side_data_get(st->codecpar->coded_side_data,
                                     st->codecpar->nb_coded_side_data,
                                     AV_PKT_DATA_DOVI_CONF);
        if (!sd)
            continue;
        dovi = (const AVDOVIDecoderConfigurationRecord *)sd->data;

        /* EL track of a dual-track stream: rpu_present_flag = 1,
         * el_present_flag = 1, bl_present_flag = 0, dv_profile = 7. */
        if (dovi->dv_profile != 7 || !dovi->rpu_present_flag ||
            !dovi->el_present_flag || dovi->bl_present_flag)
            continue;

        st_base = mov_find_reference_track(s, st, tag->id, tag->nb_id, 0);
        if (!st_base) {
            int loglevel = (s->error_recognition & AV_EF_EXPLODE) ? AV_LOG_ERROR : AV_LOG_WARNING;
            av_log(s, loglevel, "Failed to find base layer for Dolby Vision EL stream\n");
            if (s->error_recognition & AV_EF_EXPLODE)
                return AVERROR_INVALIDDATA;
            continue;
        }

        stg = avformat_stream_group_create(s, AV_STREAM_GROUP_PARAMS_DOLBY_VISION, NULL);
        if (!stg)
            return AVERROR(ENOMEM);

        stg->id = st->id;

        err = avformat_stream_group_add_stream(stg, st_base);
        if (err < 0)
            return err;

        err = avformat_stream_group_add_stream(stg, st);
        if (err < 0)
            return err;

        stg->params.layered_video->el_index = stg->nb_entries - 1;
        stg->params.layered_video->width = st_base->codecpar->width;
        stg->params.layered_video->height = st_base->codecpar->height;
    }

    return 0;
}

static void fix_stream_ids(AVFormatContext *s)
{
    int highest_id = 0, lowest_iamf_id = INT_MAX;

    for (int i = 0; i < s->nb_streams; i++) {
        const AVStream *st = s->streams[i];
        const MOVStreamContext *sc = st->priv_data;
        if (!sc->iamf)
            highest_id = FFMAX(highest_id, st->id);
    }

    for (int i = 0; i < s->nb_stream_groups; i++) {
        AVStreamGroup *stg = s->stream_groups[i];
        if (stg->type != AV_STREAM_GROUP_PARAMS_IAMF_AUDIO_ELEMENT)
            continue;
        for (int j = 0; j < stg->nb_entries; j++) {
            AVStream *st = stg->entries[j]->stream;
            lowest_iamf_id = FFMIN(lowest_iamf_id, st->id);
        }
    }

    if (!highest_id || highest_id < lowest_iamf_id)
        return;

    highest_id += !lowest_iamf_id;
    for (int i = 0; i < s->nb_stream_groups; i++) {
        AVStreamGroup *stg = s->stream_groups[i];
        if (stg->type != AV_STREAM_GROUP_PARAMS_IAMF_AUDIO_ELEMENT)
            continue;
        for (int j = 0; j < stg->nb_entries; j++) {
            AVStream *st = stg->entries[j]->stream;
            MOVStreamContext *sc = st->priv_data;
            st->id += highest_id;
            sc->iamf_stream_offset = highest_id;
        }
    }
}

/**
 * @param index position in the coded sample index
 * @return the zero-based sample description, or a value outside stsd_count if unknown
 */
static unsigned mov_sample_stsd(MOVStreamContext *sc, int64_t index)
{
    unsigned i, start = 0, end = sc->stsc_count;

    if (sc->pseudo_stream_id >= 0)
        return sc->pseudo_stream_id;
    if (sc->stsd_count == 1)
        return 0;

    if (sc->stsc_fragment_count && index >= sc->stsc_data[end].index) {
        start = end;
        end += sc->stsc_fragment_count;
    }
    if (start == end)
        return UINT_MAX;

    i = FFMAX(start, FFMIN(sc->stsc_index, end - 1));
    /* Keep sequential playback on the cached run or its successor. */
    if (i + 1 < end && sc->stsc_data[i + 1].index <= index)
        i++;
    if (sc->stsc_data[i].index > index ||
        (i + 1 < end && sc->stsc_data[i + 1].index <= index)) {
        while (end - start > 1) {
            unsigned int mid = start + (end - start) / 2;

            if (sc->stsc_data[mid].index <= index)
                start = mid;
            else
                end = mid;
        }
        i = start;
    }
    sc->stsc_index = i;
    if (sc->stsc_data[i].index > index)
        return UINT_MAX;
    return sc->stsc_data[i].id - 1U;
}

static MOVSampleDescription *mov_sample_desc(MOVStreamContext *sc, int64_t index)
{
    unsigned desc = sc->stsd_data ? mov_sample_stsd(sc, index) : UINT_MAX;
    return desc < sc->stsd_count ? &sc->stsd_data[desc] : NULL;
}

static int mov_read_header(AVFormatContext *s)
{
    MOVContext *mov = s->priv_data;
    AVIOContext *pb = s->pb;
    int j, err;
    MOVAtom atom = { AV_RL32("root") };
    int i;

    mov->fc = s;
    mov->trak_index = -1;
    mov->primary_item_id = -1;
    mov->cur_item_id = -1;
    /* .mov and .mp4 aren't streamable anyway (only progressive download if moov is before mdat) */
    if (pb->seekable & AVIO_SEEKABLE_NORMAL)
        atom.size = avio_size(pb);
    else
        atom.size = INT64_MAX;

    /* check MOV header */
    do {
        if (mov->moov_retry)
            avio_seek(pb, 0, SEEK_SET);
        if ((err = mov_read_default(mov, pb, atom)) < 0) {
            av_log(s, AV_LOG_ERROR, "error reading header\n");
            return err;
        }
    } while ((pb->seekable & AVIO_SEEKABLE_NORMAL) &&
             !mov->found_moov && (!mov->found_iloc || !mov->found_iinf) && !mov->moov_retry++);
    if (!mov->found_moov && !mov->found_iloc && !mov->found_iinf) {
        av_log(s, AV_LOG_ERROR, "moov atom not found\n");
        return AVERROR_INVALIDDATA;
    }
    err = av_dict_copy(&s->metadata, mov->udta_fallback, AV_DICT_DONT_OVERWRITE);
    av_dict_free(&mov->udta_fallback);
    if (err < 0)
        return err;
    av_log(mov->fc, AV_LOG_TRACE, "on_parse_exit_offset=%"PRId64"\n", avio_tell(pb));

    if (mov->found_iloc && mov->found_iinf) {
        err = mov_parse_heif_items(s);
        if (err < 0)
            return err;
    }
    // prevent iloc and iinf boxes from being parsed while reading packets.
    // this is needed because an iinf box may have been parsed but ignored
    // for having old infe boxes which create no streams.
    mov->found_iloc = mov->found_iinf = 1;

    for (i = 0; i < s->nb_streams; i++) {
        err = mov_update_edit_timeline(mov, s->streams[i]);
        if (err < 0)
            return err;
    }

    if (pb->seekable & AVIO_SEEKABLE_NORMAL) {
        if (mov->nb_chapter_tracks > 0 && !mov->ignore_chapters)
            mov_read_chapters(s);
        for (i = 0; i < s->nb_streams; i++)
            if (s->streams[i]->codecpar->codec_tag == AV_RL32("tmcd")) {
                mov_read_timecode_track(s, s->streams[i]);
            } else if (s->streams[i]->codecpar->codec_tag == AV_RL32("rtmd")) {
                mov_read_rtmd_track(s, s->streams[i]);
            }
    }

    /* Create metadata stream groups. */
    err = mov_parse_cdsc_and_rndr_streams(s);
    if (err < 0)
        return err;

    /* copy timecode metadata from tmcd tracks to the related video streams */
    err = mov_parse_tmcd_streams(s);
    if (err < 0)
        return err;

    /* Create LCEVC stream groups. */
    err = mov_parse_lcevc_streams(s);
    if (err < 0)
        return err;

    /* Create Dolby Vision Profile 7 stream groups. */
    err = mov_parse_dovi_streams(s);
    if (err < 0)
        return err;

    for (i = 0; i < s->nb_streams; i++) {
        AVStream *st = s->streams[i];
        FFStream *const sti = ffstream(st);
        MOVStreamContext *sc = st->priv_data;
        uint32_t dvdsub_clut[FF_DVDCLUT_CLUT_LEN] = {0};
        fix_timescale(mov, sc);

        /* The decoder starts with the extradata of the first sample. */
        if (sc->stsd_data && !sc->iamf) {
            MOVSampleDescription *desc = sti->nb_index_entries ?
                                         mov_sample_desc(sc, sc->current.index) : NULL;
            if (!desc)
                desc = sc->stsd_data;
            sc->last_stsd = desc;
            if (sc->stsd_count > 1 && desc->sample_rate > 0) {
                st->codecpar->sample_rate = desc->sample_rate;
                if (desc->frame_size > 0)
                    st->codecpar->frame_size = desc->frame_size;
            }
            if (desc != sc->stsd_data) {
                err = mov_copy_stsd_extradata(st->codecpar, desc);
                if (err < 0)
                    return err;
                if (st->codecpar->codec_id == AV_CODEC_ID_ALAC)
                    mov_finalize_stsd_alac(st);
            }
        }

        if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO &&
            st->codecpar->codec_id   == AV_CODEC_ID_AAC &&
            (!sc->index_ranges || sc->index_tail - sc->index_ranges <= 1)) {
            sti->skip_samples = st->codecpar->initial_padding;
        }
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && sc->nb_frames_for_fps > 0 && sc->duration_for_fps > 0)
            av_reduce(&st->avg_frame_rate.num, &st->avg_frame_rate.den,
                      sc->time_scale*(int64_t)sc->nb_frames_for_fps, sc->duration_for_fps, INT_MAX);
        if (st->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE) {
            if (st->codecpar->width <= 0 || st->codecpar->height <= 0) {
                st->codecpar->width  = sc->width;
                st->codecpar->height = sc->height;
            }
            if (st->codecpar->codec_id == AV_CODEC_ID_DVD_SUBTITLE &&
                st->codecpar->extradata_size == FF_DVDCLUT_CLUT_SIZE) {

                for (j = 0; j < FF_DVDCLUT_CLUT_LEN; j++)
                    dvdsub_clut[j] = AV_RB32(st->codecpar->extradata + j * 4);

                err = ff_dvdclut_yuv_to_rgb(dvdsub_clut, FF_DVDCLUT_CLUT_SIZE);
                if (err < 0)
                    return err;

                av_freep(&st->codecpar->extradata);
                st->codecpar->extradata_size = 0;

                err = ff_dvdclut_palette_extradata_cat(dvdsub_clut, FF_DVDCLUT_CLUT_SIZE,
                                                       st->codecpar);
                if (err < 0)
                    return err;
            }
        }
        if (mov->handbrake_version &&
            mov->handbrake_version <= 1000000*0 + 1000*10 + 2 &&  // 0.10.2
            st->codecpar->codec_id == AV_CODEC_ID_MP3) {
            av_log(s, AV_LOG_VERBOSE, "Forcing full parsing for mp3 stream\n");
            sti->need_parsing = AVSTREAM_PARSE_FULL;
        }
    }

    if (mov->trex_data || mov->use_mfra_for > 0) {
        for (i = 0; i < s->nb_streams; i++) {
            AVStream *st = s->streams[i];
            MOVStreamContext *sc = st->priv_data;
            if (sc->duration_for_fps > 0 && sc->data_size > 0) {
                /* Akin to sc->data_size * 8 * sc->time_scale / sc->duration_for_fps but accounting for overflows. */
                st->codecpar->bit_rate = av_rescale(sc->data_size, ((int64_t) sc->time_scale) * 8, sc->duration_for_fps);
                if (st->codecpar->bit_rate == INT64_MIN) {
                    av_log(s, AV_LOG_WARNING, "Overflow during bit rate calculation %"PRId64" * 8 * %d\n",
                           sc->data_size, sc->time_scale);
                    st->codecpar->bit_rate = 0;
                    if (s->error_recognition & AV_EF_EXPLODE)
                        return AVERROR_INVALIDDATA;
                }
            }
        }
    }

    for (i = 0; i < mov->bitrates_count && i < s->nb_streams; i++) {
        if (mov->bitrates[i]) {
            s->streams[i]->codecpar->bit_rate = mov->bitrates[i];
        }
    }

    ff_rfps_calculate(s);

    for (i = 0; i < s->nb_streams; i++) {
        AVStream *st = s->streams[i];
        MOVStreamContext *sc = st->priv_data;

        switch (st->codecpar->codec_type) {
        case AVMEDIA_TYPE_AUDIO:
            err = ff_replaygain_export(st, s->metadata);
            if (err < 0)
                return err;
            break;
        case AVMEDIA_TYPE_VIDEO:
            if (sc->display_matrix) {
                if (!av_packet_side_data_add(&st->codecpar->coded_side_data, &st->codecpar->nb_coded_side_data,
                                             AV_PKT_DATA_DISPLAYMATRIX,
                                             (uint8_t*)sc->display_matrix, sizeof(int32_t) * 9, 0))
                    return AVERROR(ENOMEM);

                sc->display_matrix = NULL;
            }
            if (sc->stereo3d) {
                if (!av_packet_side_data_add(&st->codecpar->coded_side_data, &st->codecpar->nb_coded_side_data,
                                             AV_PKT_DATA_STEREO3D,
                                             (uint8_t *)sc->stereo3d, sc->stereo3d_size, 0))
                    return AVERROR(ENOMEM);

                sc->stereo3d = NULL;
            }
            if (sc->spherical) {
                if (!av_packet_side_data_add(&st->codecpar->coded_side_data, &st->codecpar->nb_coded_side_data,
                                             AV_PKT_DATA_SPHERICAL,
                                                 (uint8_t *)sc->spherical, sc->spherical_size, 0))
                    return AVERROR(ENOMEM);

                sc->spherical = NULL;
            }
            if (sc->mastering) {
                if (!av_packet_side_data_add(&st->codecpar->coded_side_data, &st->codecpar->nb_coded_side_data,
                                             AV_PKT_DATA_MASTERING_DISPLAY_METADATA,
                                             (uint8_t *)sc->mastering, sc->mastering_size, 0))
                    return AVERROR(ENOMEM);

                sc->mastering = NULL;
            }
            if (sc->coll) {
                if (!av_packet_side_data_add(&st->codecpar->coded_side_data, &st->codecpar->nb_coded_side_data,
                                             AV_PKT_DATA_CONTENT_LIGHT_LEVEL,
                                             (uint8_t *)sc->coll, sc->coll_size, 0))
                    return AVERROR(ENOMEM);

                sc->coll = NULL;
            }
            if (sc->ambient) {
                if (!av_packet_side_data_add(&st->codecpar->coded_side_data, &st->codecpar->nb_coded_side_data,
                                             AV_PKT_DATA_AMBIENT_VIEWING_ENVIRONMENT,
                                             (uint8_t *) sc->ambient, sc->ambient_size, 0))
                    return AVERROR(ENOMEM);

                sc->ambient = NULL;
            }
            break;
        }
    }

    fix_stream_ids(s);

    ff_configure_buffers_for_index(s, AV_TIME_BASE);

    for (i = 0; i < mov->frag_index.nb_items; i++)
        if (mov->frag_index.item[i].moof_offset <= mov->fragment.moof_offset)
            mov->frag_index.item[i].headers_read = 1;

    return 0;
}

static AVIndexEntry *mov_find_next_sample(AVFormatContext *s, AVStream **st)
{
    AVIndexEntry *sample = NULL;
    int64_t best_dts = INT64_MAX;
    int i;
    MOVContext *mov = s->priv_data;
    int no_interleave = !mov->interleaved_read || !(s->pb->seekable & AVIO_SEEKABLE_NORMAL);
    for (i = 0; i < s->nb_streams; i++) {
        AVStream *avst = s->streams[i];
        FFStream *const avsti = ffstream(avst);
        MOVStreamContext *msc = avst->priv_data;
        if (msc->pb && msc->current.index < avsti->nb_index_entries) {
            AVIndexEntry *current_sample = &avsti->index_entries[msc->current.index];
            int64_t dts = av_rescale(mov_sample_dts(msc, current_sample->timestamp), AV_TIME_BASE, msc->time_scale);
            uint64_t dtsdiff = best_dts > dts ? best_dts - (uint64_t)dts : ((uint64_t)dts - best_dts);
            av_log(s, AV_LOG_TRACE, "stream %d, sample %d, dts %"PRId64"\n", i, msc->current.index, dts);
            if (!sample || (no_interleave && current_sample->pos < sample->pos) ||
                ((s->pb->seekable & AVIO_SEEKABLE_NORMAL) &&
                 ((msc->pb != s->pb && dts < best_dts) || (msc->pb == s->pb && dts != AV_NOPTS_VALUE &&
                 ((dtsdiff <= AV_TIME_BASE && current_sample->pos < sample->pos) ||
                  (dtsdiff > AV_TIME_BASE && dts < best_dts && mov->interleaved_read)))))) {
                sample = current_sample;
                best_dts = dts;
                *st = avst;
            }
        }
    }
    return sample;
}

static int should_retry(AVIOContext *pb, int error_code) {
    if (error_code == AVERROR_EOF || avio_feof(pb))
        return 0;

    return 1;
}

/* Return positive for newly read headers, zero for an indexed fragment. */
static int mov_switch_root(AVFormatContext *s, int64_t target, int index)
{
    int ret;
    MOVContext *mov = s->priv_data;
    MOVFragmentIndex *fi = &mov->frag_index;
    int64_t next = 0;

    if (index >= 0) {
        target = fi->item[index].moof_offset;
    } else if (target >= 0) {
        index = search_frag_moof_offset(fi, target);
        if (index == fi->nb_items || fi->item[index].moof_offset != target)
            index = -1;
    }

    if (index >= 0) {
        if (index + 1 < fi->nb_items)
            next = fi->item[index + 1].moof_offset;
        if (fi->item[index].headers_read) {
            /* A sparse mfra can omit fragments after this moof. */
            mov->next_root_atom = fi->item[index].moof_end ? fi->item[index].moof_end : next;
            return 0;
        }
    }
    if (target >= 0 && avio_seek(s->pb, target, SEEK_SET) != target) {
        av_log(mov->fc, AV_LOG_ERROR, "root atom offset 0x%"PRIx64": partial file\n", target);
        return AVERROR_INVALIDDATA;
    }

    mov->next_root_atom = next;
    mov->found_mdat = 0;
    mov->pssh_side_data = NULL;

    ret = mov_read_default(mov, s->pb, (MOVAtom){ AV_RL32("root"), INT64_MAX });
    if (ret < 0)
        return ret;
    /* With media before its moof, the last fragment has no following
     * mdat to stop the root scan. Its complete index is still usable. */
    if (avio_feof(s->pb) && (s->pb->error || index < 0 || index != fi->current ||
                             !fi->item[index].moof_end ||
                             fi->item[index].moof_end > avio_tell(s->pb)))
        return AVERROR_EOF;
    /* A sidx reference may start before the moof we just read. */
    if (index >= 0 && index < fi->current && mov->fragment.moof_offset < avio_tell(s->pb))
        fi->item[index].headers_read = 1;
    av_log(s, AV_LOG_TRACE, "read fragments, offset 0x%"PRIx64"\n", avio_tell(s->pb));

    return 1;
}

static int get_eia608_packet(AVIOContext *pb, AVPacket *pkt, int src_size)
{
    /* We can't make assumptions about the structure of the payload,
       because it may include multiple cdat and cdt2 samples. */
    const uint32_t cdat = AV_RB32("cdat");
    const uint32_t cdt2 = AV_RB32("cdt2");
    int ret, out_size = 0;

    /* a valid payload must have size, 4cc, and at least 1 byte pair: */
    if (src_size < 10)
        return AVERROR_INVALIDDATA;

    /* avoid an int overflow: */
    if ((src_size - 8) / 2 >= INT_MAX / 3)
        return AVERROR_INVALIDDATA;

    ret = av_new_packet(pkt, ((src_size - 8) / 2) * 3);
    if (ret < 0)
        return ret;

    /* parse and re-format the c608 payload in one pass. */
    while (src_size >= 10) {
        const uint32_t atom_size = avio_rb32(pb);
        const uint32_t atom_type = avio_rb32(pb);
        const uint32_t data_size = atom_size - 8;
        const uint8_t cc_field =
            atom_type == cdat ? 1 :
            atom_type == cdt2 ? 2 :
            0;

        /* account for bytes consumed for atom size and type. */
        src_size -= 8;

        /* make sure the data size stays within the buffer boundaries. */
        if (data_size < 2 || data_size > src_size) {
            ret = AVERROR_INVALIDDATA;
            break;
        }

        /* make sure the data size is consistent with N byte pairs. */
        if (data_size % 2 != 0) {
            ret = AVERROR_INVALIDDATA;
            break;
        }

        if (!cc_field) {
            /* neither cdat or cdt2 ... skip it */
            avio_skip(pb, data_size);
            src_size -= data_size;
            continue;
        }

        for (uint32_t i = 0; i < data_size; i += 2) {
            pkt->data[out_size] = (0x1F << 3) | (1 << 2) | (cc_field - 1);
            pkt->data[out_size + 1] = avio_r8(pb);
            pkt->data[out_size + 2] = avio_r8(pb);
            out_size += 3;
            src_size -= 2;
        }
    }

    if (src_size > 0)
        /* skip any remaining unread portion of the input payload */
        avio_skip(pb, src_size);

    av_shrink_packet(pkt, out_size);
    return ret;
}

/* Set the leading skip and return the discard in the same sample clock. */
static int mov_audio_trim(MOVContext *mov, AVStream *st, AVPacket *pkt,
                          const MOVIndexRange *edit, int sample_index,
                          MOVSampleDescription *desc, int64_t leading_skip,
                          int encrypted, int *skip)
{
    MOVStreamContext *sc = st->priv_data;
    const MOVTimeToSample *tts = mov_sample_timing(sc, sample_index);
    AVCodecParameters *par = st->codecpar;
    const FFStream *sti = ffstream(st);
    /* A new trun ends the preceding run or the initial sample table. */
    const int last = sc->current.index >= sti->nb_index_entries ||
                     (sample_index + 1 < sc->tts_count && sc->tts_data[sample_index + 1].run_start);
    /* Probing can double the frame size of HE-AAC. */
    const int64_t smpb_keep = sc->smpb_end && sample_index < sc->stbl_index_entries ?
                              av_rescale(sc->smpb_end - (int64_t)sample_index * sc->smpb_frame_size,
                                         par->frame_size, sc->smpb_frame_size) : INT64_MAX;
    const int ends = (last || edit || smpb_keep < par->frame_size) && !(pkt->flags & AV_PKT_FLAG_DISCARD);
    int64_t keep = INT64_MAX, full = 0, full_ticks;
    int64_t duration = tts ? tts->duration : 0;
    const int use_desc = desc && desc->sample_rate > 0 && (sc->stsd_count > 1 || par->sample_rate <= 0);
    const int rate = use_desc ? desc->sample_rate : par->sample_rate;

    if (leading_skip && !(pkt->flags & AV_PKT_FLAG_DISCARD))
        *skip = mov_skip_samples(st, rate, leading_skip);

    /* Vorbis needs the preceding block size even for a discarded packet. */
    if (!ends && !(desc && desc->vorbis_parse))
        return 0;
    if (!encrypted) {
        AVCodecParameters selected;

        if (use_desc) {
            selected = *par;
            selected.sample_rate    = rate;
            selected.frame_size     = desc->frame_size;
            selected.extradata      = desc->extradata;
            selected.extradata_size = desc->extradata_size;
            par = &selected;
        }
        if (desc && desc->vorbis_parse && sc->vorbis_next_index != sample_index)
            av_vorbis_parse_reset(desc->vorbis_parse);
        full = ff_mov_packet_samples(par, pkt, desc ? &desc->vorbis_parse : NULL);
        if (desc && desc->vorbis_parse)
            sc->vorbis_next_index = full > 0 ? (int64_t)sample_index + 1 : -1;
    }
    if (!ends || rate <= 0)
        return 0;
    if (full <= 0 && smpb_keep != INT64_MAX)
        full = par->frame_size;
    /* The table duration is a fallback when no coded sample count is available. */
    if (full <= 0)
        full = av_rescale_rnd(duration, rate, sc->time_scale, AV_ROUND_DOWN);
    if (full <= 0)
        return 0;

    full_ticks = av_rescale_rnd(full, sc->time_scale, rate, AV_ROUND_DOWN);
    /* A duration rounded down by less than one track tick is a full frame.
     * A shorter last sample, also of a fragment, ends the media. */
    if (last && tts) {
        if (sample_index >= sc->stbl_index_entries && sample_index + 1 == sti->nb_index_entries)
            /* An empty fragment can give the preceding sample its end. */
            duration = FFMAX(duration, av_sat_sub64(mov_media_end(sc),
                                                   sti->index_entries[sample_index].timestamp));
        if (duration && duration < full_ticks)
            keep = av_rescale_rnd(duration, rate, sc->time_scale, AV_ROUND_UP);
    }
    if (edit) {
        int64_t start = av_sat_sub64(av_sat_sub64(pkt->pts, edit->dts_offset), edit->media_start);
        int edit_scale = mov_edit_scale(mov, sc, edit->media_start);
        /* The track clock can round a whole packet in either direction.
         * At the origin an interior cut can be measured from sample zero. */
        int whole = duration > 0 && duration >= full_ticks &&
                    duration <= av_rescale_rnd(full, sc->time_scale, rate, AV_ROUND_UP) &&
                    (duration != full_ticks || sample_index || start ||
                     av_compare_ts(edit->duration, (AVRational){ 1, edit_scale },
                                   duration, (AVRational){ 1, sc->time_scale }) >= 0);
        int64_t remaining = mov_edit_samples_to_keep(whole ? av_sat_add64(start, duration) : start,
                                                     edit->duration, sc->time_scale, edit_scale, rate);

        keep = FFMIN(keep, whole ? av_sat_add64(full, remaining) : remaining);
        /* The samples skipped before the edit are not discarded again. */
        keep = FFMAX(keep, start < 0 ? av_sat_sub64(0, av_rescale(start, rate, sc->time_scale)) : 0);
    }
    /* The packet keeps its coded length, the side data trims it. */
    if (full > keep)
        pkt->duration = av_rescale(full, sc->time_scale, rate);
    return av_clip64(full - FFMIN(keep, smpb_keep), 0, full);
}

static void mov_finalize_packet(AVStream *st, const AVIndexEntry *sample,
                                int sample_index, const MOVIndexRange *edit, AVPacket *pkt)
{
    MOVStreamContext *sc = st->priv_data;
    const MOVTimeToSample *tts = mov_sample_timing(sc, sample_index);
    FFStream *sti = ffstream(st);
    const int last = sc->current.index >= sti->nb_index_entries;
    pkt->stream_index = sc->ffindex;
    pkt->dts = sample->timestamp;
    if (sample->flags & AVINDEX_DISCARD_FRAME) {
        pkt->flags |= AV_PKT_FLAG_DISCARD;
    }
    pkt->duration = mov_media_sample_duration(st, sample_index,
        sc->track_end > 0 ? mov_media_end(sc) : st->duration);
    if (!sc->stts_count && edit && last) {
        int64_t end = av_sat_add64(st->start_time, st->duration);
        pkt->duration = av_clip64(av_sat_sub64(end, pkt->dts), 0, pkt->duration);
    }
    pkt->pts = sc->ctts_count && tts ?
               av_sat_add64(pkt->dts, av_sat_add64(sc->dts_shift, tts->offset)) : pkt->dts;

    if (sc->sdtp_data && sample_index < sc->sdtp_count) {
        uint8_t sample_flags = sc->sdtp_data[sample_index];
        uint8_t sample_is_depended_on = (sample_flags >> 2) & 0x3;
        pkt->flags |= sample_is_depended_on == MOV_SAMPLE_DEPENDENCY_NO ? AV_PKT_FLAG_DISPOSABLE : 0;
    }
    pkt->flags |= sample->flags & AVINDEX_KEYFRAME ? AV_PKT_FLAG_KEY : 0;
    pkt->pos = sample->pos;
}

static int mov_add_stsd_side_data(AVFormatContext *s, AVStream *st,
                                  MOVSampleDescription *desc, AVPacket *pkt)
{
    MOVStreamContext *sc = st->priv_data;
    uint8_t *side;

    /* Empty or corrupt packets may be dropped before reaching the decoder. */
    if (!desc || !pkt->size ||
        ((pkt->flags & AV_PKT_FLAG_CORRUPT) && (s->flags & AVFMT_FLAG_DISCARD_CORRUPT)))
        return 0;

    if (desc->palette && desc->palette != sc->last_palette) {
        if (!sc->last_palette || memcmp(desc->palette, sc->last_palette, AVPALETTE_SIZE)) {
            side = av_packet_new_side_data(pkt, AV_PKT_DATA_PALETTE, AVPALETTE_SIZE);
            if (!side)
                return AVERROR(ENOMEM);
            memcpy(side, desc->palette, AVPALETTE_SIZE);
        }
    }
    if (desc != sc->last_stsd) {
        if (sc->stsd_count > 1 && desc->extradata_size) {
            side = av_packet_new_side_data(pkt, AV_PKT_DATA_NEW_EXTRADATA, desc->extradata_size);
            if (!side)
                return AVERROR(ENOMEM);
            memcpy(side, desc->extradata, desc->extradata_size);
        }
        sc->vorbis_next_index = -1;
        sc->last_stsd = desc;
    }
    if (desc->palette)
        sc->last_palette = desc->palette;
    return 0;
}

/* A sample consisting entirely of non-reference AVC slices can be skipped. */
static int mov_disposable_avc(const MOVSampleDescription *desc, const AVPacket *pkt)
{
    const uint8_t *p = pkt->data, *end;
    int length_size;

    if (!desc || desc->extradata_size < 5 || desc->extradata[0] != 1 || !pkt->size)
        return 0;
    end = p + pkt->size;
    length_size = (desc->extradata[4] & 3) + 1;
    while (p < end) {
        const uint8_t *next = ff_nal_mp4_find_startcode(p, end, length_size);
        if (!next || next - p <= length_size || p[length_size] != H264_NAL_SLICE)
            return 0;
        p = next;
    }
    return 1;
}

static int mov_read_packet(AVFormatContext *s, AVPacket *pkt)
{
    MOVContext *mov = s->priv_data;
    MOVStreamContext *sc;
    AVIndexEntry *sample;
    AVStream *st = NULL;
    FFStream *avsti = NULL;
    AVIndexEntry projected;
    MOVSampleCursor current;
    int64_t leading_skip, pts = 0, end = 0;
    MOVSampleDescription *desc;
    int skip = 0, discard = 0, buffer_preroll, continue_gop, encrypted;
    const MOVIndexRange *edit, *decode_edit, *trim;
    int ret;
    int i;
    mov->fc = s;
 retry:
    if (s->pb->pos == 0 && !s->pb->seek) {

        // Discard current fragment index
        if (mov->frag_index.allocated_size > 0) {
            for (int i = 0; i < mov->frag_index.nb_items; i++) {
                MOVFragmentStreamInfo *frag = mov->frag_index.item[i].stream_info;
                for (int j = 0; j < mov->frag_index.item[i].nb_stream_info; j++)
                    mov_free_encryption_index(&frag[j].encryption_index);
                av_freep(&mov->frag_index.item[i].stream_info);
            }
            av_freep(&mov->frag_index.item);
            mov->frag_index.nb_items = 0;
            mov->frag_index.allocated_size = 0;
            mov->frag_index.current = -1;
            mov->frag_index.complete = 0;
        }

        for (i = 0; i < s->nb_streams; i++) {
            AVStream *avst = s->streams[i];
            MOVStreamContext *msc = avst->priv_data;

            msc->last_edit_dts = msc->last_shown_dts = AV_NOPTS_VALUE;
            ff_packet_list_free(&msc->edit_preroll);
            // The new fragments start at coded sample 0
            mov_set_current(msc, (MOVSampleCursor){ msc->index_ranges, 0 });
            msc->seek_pending = 0;
            msc->stbl_index_entries = 0;
            msc->stsc_count = 0;
            msc->stsc_fragment_count = 0;
            av_freep(&msc->cenc.sample_frags);
            msc->cenc.sample_frags_allocated_size = 0;
            msc->cenc.sample_frags_count = 0;

            // Discard current index entries
            avsti = ffstream(avst);
            if (avsti->index_entries_allocated_size > 0) {
                av_freep(&avsti->index_entries);
                avsti->index_entries_allocated_size = 0;
                avsti->nb_index_entries = 0;
            }
        }

        if ((ret = mov_switch_root(s, -1, -1)) < 0)
            return ret;
    }
    sample = mov_find_next_sample(s, &st);
    if (!sample || (mov->next_root_atom && sample->pos > mov->next_root_atom)) {
        if (!mov->next_root_atom)
            return AVERROR_EOF;
        if ((ret = mov_switch_root(s, mov->next_root_atom, -1)) < 0)
            return ret;
        goto retry;
    }
    sc = st->priv_data;
    ret = mov_update_edit_timeline(mov, st);
    if (ret < 0)
        return ret;
    if (ret)
        goto retry;
    if (sc->elst_data && mov->next_root_atom && sc->iamf && (s->pb->seekable & AVIO_SEEKABLE_NORMAL) &&
        sc->edit_read_end > mov_media_end(sc)) {
        if ((ret = mov_switch_root(s, mov->next_root_atom, -1)) < 0)
            return ret;
        goto retry;
    }
    /* must be done just before reading, to avoid infinite loop on sample */
    current = sc->current;
    leading_skip = 0;
    buffer_preroll = 0;
    trim = NULL;
    decode_edit = edit = mov_current_edit(sc);
    /* Pictures of a GOP continued across a forward cut. */
    continue_gop = edit && edit->first_dts != INT64_MIN;
    projected = *sample;
    if (edit) {
        const int video = st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO;
        const int audio = st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO;
        int64_t span = mov_media_sample_duration(st, current.index, mov_media_end(sc));
        int64_t before;

        pts = mov_sample_pts(sc, ffstream(st), current.index);
        /* A B-frame following the next edit's first reference in decode order
         * may still be presented by the previous edit. */
        if (continue_gop && sc->ctts_count &&
            pts < edit[-1].media_end && pts >= edit[-1].media_start)
            edit--;
        end = mov_edit_end(sc, edit);
        before = av_sat_sub64(edit->media_start, pts);
        buffer_preroll = edit->buffer_preroll && pts < end && av_sat_sub64(end, pts) <= sc->time_scale;

        /* Only audio and video samples can be shown in part. */
        if (!mov_edit_shows(pts, end, span, before, audio || video))
            projected.flags |= AVINDEX_DISCARD_FRAME;
        /* the stream skip covers a single audio edit within one packet */
        else if (before > 0 && (video || sc->packet_skip))
            leading_skip = before;
        /* The edit trims the sample it ends in. */
        if (edit->duration && pts < edit->media_end && av_sat_add64(pts, span) >= edit->media_end)
            trim = edit;
    }
    projected.timestamp = mov_edit_dts(sc, decode_edit, projected.timestamp);
    sample = &projected;
    sc->seek_pending = 0;
    mov_current_sample_inc(sc);

    // Multi-extent items must not be clipped at the next root atom: their
    // extents span several mdat boxes and the assembly below reads each at
    // its true position. The clamp stays in effect for contiguous samples.
    if (mov->next_root_atom && sc->nb_heif_extents <= 1) {
        sample->pos = FFMIN(sample->pos, mov->next_root_atom);
        sample->size = FFMIN(sample->size, (mov->next_root_atom - sample->pos));
    }

    if (st->discard != AVDISCARD_ALL || sc->iamf) {
        /* A shared audio packet may need decoder preroll again. */
        const int preroll = edit && edit > sc->index_ranges &&
                            edit[-1].buffer_preroll && current.index < edit[-1].end;
        int64_t ret64;
        /* On a pipe, retain the media packets themselves across unrelated boxes. */
        while (preroll && sc->edit_preroll.head && sc->edit_preroll.head->pkt.dts <= current.index) {
            ff_packet_list_get(&sc->edit_preroll, pkt);
            if (pkt->dts == current.index)
                goto have_packet;
            av_packet_unref(pkt);
        }
        ret64 = avio_seek(sc->pb, sample->pos, SEEK_SET);
        if (ret64 != sample->pos) {
            /* Reuse buffered preroll for forward audio edits. A pipe may
             * already have released the oldest packets from the previous edit. */
            if ((sample->flags & AVINDEX_DISCARD_FRAME) && preroll &&
                !(sc->pb->seekable & AVIO_SEEKABLE_NORMAL) &&
                sample->pos < sc->pb->pos - (sc->pb->buf_end - sc->pb->buffer))
                goto retry;
            av_log(mov->fc, AV_LOG_ERROR, "stream %d, offset 0x%"PRIx64": partial file\n",
                   sc->ffindex, sample->pos);
            if (should_retry(sc->pb, ret64)) {
                sc->current = current;
            } else if (ret64 < 0) {
                return (int)ret64;
            }
            return AVERROR_INVALIDDATA;
        }

        if (st->discard == AVDISCARD_NONKEY && !(sample->flags & AVINDEX_KEYFRAME)) {
            av_log(mov->fc, AV_LOG_DEBUG, "Nonkey frame from stream %d discarded due to AVDISCARD_NONKEY\n", sc->ffindex);
            goto retry;
        }

        if (st->codecpar->codec_id == AV_CODEC_ID_EIA_608 && sample->size > 8)
            ret = get_eia608_packet(sc->pb, pkt, sample->size);
#if CONFIG_IAMFDEC
        else if (sc->iamf) {
            int64_t pts, dts, pos, duration;
            int flags, size = sample->size;
            mov_finalize_packet(st, sample, current.index, trim, pkt);
            ret = 0;
            pts = pkt->pts; dts = pkt->dts;
            pos = pkt->pos; flags = pkt->flags;
            duration = pkt->duration;
            while (!ret && size > 0) {
                ret = ff_iamf_read_packet(s, sc->iamf, sc->pb, size, sc->iamf_stream_offset, pkt);
                if (ret < 0) {
                    if (should_retry(sc->pb, ret))
                        sc->current = current;
                    return ret;
                }
                size -= ret;

                if (pkt->flags & AV_PKT_FLAG_DISCARD) {
                    av_packet_unref(pkt);
                    ret = 0;
                    continue;
                }
                pkt->pts = pts; pkt->dts = dts;
                pkt->pos = pos; pkt->flags |= flags;
                pkt->duration = duration;
                ret = ff_buffer_packet(s, pkt);
            }
            if (!ret)
                return FFERROR_REDO;
        }
#endif
        else if (st->codecpar->codec_id == AV_CODEC_ID_APV && sample->size > 4) {
            uint32_t au_size = avio_rb32(sc->pb);
            int explode = !!(mov->fc->error_recognition & AV_EF_EXPLODE);
            if (au_size > sample->size - 4) {
                av_log(s, explode ? AV_LOG_ERROR : AV_LOG_WARNING,
                       "APV au_size %u exceeds sample body %d\n",
                       au_size, sample->size - 4);
                if (explode)
                    return AVERROR_INVALIDDATA;
                au_size = sample->size - 4;
            }
            ret = av_get_packet(sc->pb, pkt, au_size);
        } else if (sc->nb_heif_extents > 1) {
            // Multi-extent item: the segments are not contiguous in the file,
            // so the packet is assembled with one seek per segment. The first
            // segment is already seeked to and read via sample->pos above.
            // Own error state; ret is not guaranteed to be set when entering
            // this branch.
            int64_t assembled = 0;
            int err = 0;

            for (int j = 0; j < sc->nb_heif_extents && assembled < sample->size; j++) {
                int64_t length = FFMIN(sc->heif_extents[j].length, sample->size - assembled);
                int seg;

                if (j) {
                    int64_t err64 = avio_seek(sc->pb, sc->heif_extents[j].offset, SEEK_SET);
                    if (err64 != sc->heif_extents[j].offset) {
                        err = err64 < 0 ? (int)err64 : AVERROR_INVALIDDATA;
                        break;
                    }
                }
                seg = assembled ? av_append_packet(sc->pb, pkt, length)
                                : av_get_packet(sc->pb, pkt, length);
                // Each segment must be read exactly to the expected length;
                // a short read would silently yield a truncated packet.
                if (seg != length) {
                    err = seg < 0 ? seg : AVERROR_INVALIDDATA;
                    break;
                }
                assembled += seg;
            }
            if (err < 0) {
                av_packet_unref(pkt);
                ret = err;
            } else
                ret = assembled;
        } else
            ret = av_get_packet(sc->pb, pkt, sample->size);
        if (ret < 0) {
            if (should_retry(sc->pb, ret)) {
                sc->current = current;
            }
            return ret;
        }
have_packet:
        if (buffer_preroll) {
            int64_t first_pts = av_sat_sub64(end, sc->time_scale);
            while (sc->edit_preroll.head && sc->edit_preroll.head->pkt.pts < first_pts) {
                AVPacket old;
                ff_packet_list_get(&sc->edit_preroll, &old);
                av_packet_unref(&old);
            }
            ret = ff_packet_list_put(&sc->edit_preroll, pkt, av_packet_ref, 0);
            if (ret < 0)
                return ret;
            sc->edit_preroll.tail->pkt.dts = current.index;
            sc->edit_preroll.tail->pkt.pts = pts;
            if (mov->aax_mode || mov->decryption_keys || mov->decryption_default_key) {
                ret = av_packet_make_writable(pkt);
                if (ret < 0)
                    return ret;
            }
        } else if (sc->edit_preroll.tail && sc->edit_preroll.tail->pkt.dts < current.index)
            ff_packet_list_free(&sc->edit_preroll);
#if CONFIG_DV_DEMUXER
        if (mov->dv_demux && sc->dv_audio_container) {
            ret = avpriv_dv_produce_packet(mov->dv_demux, NULL, pkt->data, pkt->size, pkt->pos);
            av_packet_unref(pkt);
            if (ret < 0)
                return ret;
            ret = avpriv_dv_get_packet(mov->dv_demux, pkt);
            if (ret < 0)
                return ret;
        }
#endif
        if (st->codecpar->codec_id == AV_CODEC_ID_MP3 && !ffstream(st)->need_parsing && pkt->size > 4) {
            if (ff_mpa_check_header(AV_RB32(pkt->data)) < 0)
                ffstream(st)->need_parsing = AVSTREAM_PARSE_FULL;
        }
    }

    mov_finalize_packet(st, sample, current.index, trim, pkt);

    if (st->discard == AVDISCARD_ALL) {
        av_packet_unref(pkt);
        goto retry;
    }

    /* An edit maps presentation time. Keep decode time increasing when
     * pictures from the same GOP cross a forward cut. */
    if (continue_gop) {
        if (edit != decode_edit)
            pkt->pts = mov_edit_dts(sc, edit, pts);
        pkt->dts = FFMAX(pkt->dts, av_sat_add64(decode_edit->first_dts,
                                                current.index - decode_edit->start));
        pkt->dts = FFMAX(pkt->dts, av_sat_add64(sc->last_edit_dts, 1));
        if (pkt->flags & AV_PKT_FLAG_DISCARD)
            pkt->pts = FFMAX(pkt->pts, pkt->dts);
    }
    /* A later edit can start on a picture decoded before the last one shown. */
    if (edit && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !(pkt->flags & AV_PKT_FLAG_DISCARD)) {
        if (edit > sc->index_ranges && sc->last_shown_dts != AV_NOPTS_VALUE)
            pkt->dts = FFMIN(FFMAX(pkt->dts, av_sat_add64(sc->last_shown_dts, 1)), pkt->pts);
        sc->last_shown_dts = pkt->dts;
    }

    if (mov->aax_mode)
        aax_filter(pkt->data, pkt->size, mov);

    encrypted = cenc_filter(mov, sc, pkt, current.index);
    if (encrypted == AVERROR(EAGAIN)) {
        av_packet_unref(pkt);
        goto retry;
    }
    if (encrypted < 0)
        return encrypted;

    desc = mov_sample_desc(sc, current.index);
    if ((pkt->flags & AV_PKT_FLAG_DISCARD) && continue_gop &&
        ((pkt->flags & AV_PKT_FLAG_DISPOSABLE) ||
         (st->codecpar->codec_id == AV_CODEC_ID_H264 && !sc->cenc.default_encrypted_sample &&
          mov_disposable_avc(desc, pkt)))) {
        av_packet_unref(pkt);
        goto retry;
    }
    /* A different ID for the same audio configuration keeps decoder and
     * parser state, including the probed rate and the previous block. */
    if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && desc && sc->last_stsd &&
        desc != sc->last_stsd && mov_same_audio_config(desc, sc->last_stsd))
        desc = sc->last_stsd;
    ret = mov_add_stsd_side_data(s, st, desc, pkt);
    if (ret < 0)
        return ret;

    if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
        discard = mov_audio_trim(mov, st, pkt, trim, current.index, desc, leading_skip,
                                 encrypted, &skip);
    else if ((leading_skip || trim) && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
             !(pkt->flags & AV_PKT_FLAG_DISCARD)) {
        pkt->pts = av_sat_add64(pkt->pts, leading_skip);
        pkt->duration = FFMAX(0, pkt->duration - leading_skip);
        if (trim)
            pkt->duration = av_clip64(av_sat_sub64(trim->media_end, FFMAX(pts, trim->media_start)),
                                      0, pkt->duration);
    }
    if (skip || discard) {
        uint8_t *sd = av_packet_new_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, 10);
        if (!sd)
            return AVERROR(ENOMEM);
        AV_WL32(sd, skip);
        AV_WL32(sd + 4, discard);
    }
    if (decode_edit && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
        sc->last_edit_dts = pkt->dts;
    return 0;
}

/* MFRA in decode time locates media samples. SIDX already uses the
 * presentation timeline. A later edit can start beyond the indexed samples. */
static int64_t mov_fragment_seek_time(const MOVContext *mov, const MOVStreamContext *sc,
                                      int64_t timestamp, int64_t presentation)
{
    int64_t offset = 0;

    if (!sc->index_ranges || sc->has_sidx || mov->use_mfra_for != FF_MOV_FLAG_MFRA_DTS)
        return timestamp;
    if (presentation == AV_NOPTS_VALUE)
        presentation = timestamp;
    if (sc->elst_data) {
        for (unsigned i = 0; i < sc->elst_count; i++) {
            const MOVElst *e = &sc->elst_data[i];
            if (e->presentation_start > presentation)
                break;
            if (e->time >= 0)
                offset = av_sat_sub64(e->time, e->presentation_start);
        }
    } else {
        for (const MOVIndexRange *r = sc->index_ranges; r < sc->index_tail; r++) {
            if (r->presentation_start > presentation)
                break;
            offset = av_sat_sub64(r->media_start, r->presentation_start);
        }
    }
    if (sc->tfra_uses_edit_offset)
        offset = av_sat_sub64(offset, sc->time_offset);
    return av_sat_add64(timestamp, offset);
}

static int mov_seek_fragment(AVFormatContext *s, AVStream *st, int64_t timestamp, int64_t presentation)
{
    MOVContext *mov = s->priv_data;
    MOVStreamContext *sc = st->priv_data;
    int index, ret;

    if (!mov->frag_index.complete || !mov->frag_index.nb_items)
        return 0;

    /* For an open video edit, use the same reorder correction for the
     * random-access lookup as for the subsequent sample lookup. */
    if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && sc->index_ranges &&
        sc->elst_data && sc->elst_count == 1 && !sc->elst_data[0].duration &&
        !sc->has_sidx && mov->use_mfra_for > 0)
        timestamp = av_sat_sub64(timestamp, sc->min_corrected_pts + (int64_t)sc->dts_shift);
    else
        timestamp = mov_fragment_seek_time(mov, sc, timestamp, presentation);
    index = search_frag_timestamp(s, &mov->frag_index, st, timestamp);
    if (index < 0)
        index = 0;
    for (;;) {
        const MOVFragmentStreamInfo *info;
        int64_t media_time;

        if ((ret = mov_switch_root(s, -1, index)) < 0)
            return ret;

        /* TFRA locates the fragment, but its TFDT can put the first
         * audio sample after the requested media time. */
        if (!index || st->codecpar->codec_type != AVMEDIA_TYPE_AUDIO ||
            !sc->index_ranges || sc->has_sidx || !mov->use_tfdt ||
            mov->use_mfra_for != FF_MOV_FLAG_MFRA_DTS)
            break;
        info = get_frag_stream_info(&mov->frag_index, index, sc->id);
        media_time = sc->tfra_uses_edit_offset ? av_sat_add64(timestamp, sc->time_offset) : timestamp;
        if (!info || info->tfdt_dts == AV_NOPTS_VALUE || info->tfdt_dts <= media_time)
            break;
        index--;
    }
    return index;
}

static int is_open_key_sample(const MOVStreamContext *sc, int sample)
{
    // TODO: a bisect search would scale much better
    for (int i = 0; i < sc->open_key_samples_count; i++) {
        const int oks = sc->open_key_samples[i];
        if (oks == sample)
            return 1;
        if (oks > sample) /* list is monotically increasing so we can stop early */
            break;
    }
    return 0;
}

/*
 * Some key sample may be key frames but not IDR frames, so a random access to
 * them may not be allowed.
 */
static int can_seek_to_key_sample(AVStream *st, MOVSampleCursor cursor, int64_t requested_pts)
{
    const MOVStreamContext *sc = st->priv_data;
    const int sample = cursor.index;

    if (st->codecpar->codec_id != AV_CODEC_ID_HEVC ||
        sample >= sc->sample_offsets_count || (cursor.range && !cursor.range->end))
        return 1;
    if (cursor.range)
        requested_pts = av_sat_sub64(requested_pts, cursor.range->dts_offset);

    av_assert0(sample >= 0);
    /*
     * If the sample needs to be presented before an open key sample, they may
     * not be decodable properly, even though they come after in decoding
     * order.
     */
    return !is_open_key_sample(sc, sample) ||
           mov_sample_pts(sc, cffstream(st), sample) <= requested_pts;
}

/* How many samples, and how many bytes of them, a seek with
 * AVSEEK_FLAG_PREROLL parses to find a key sample from which the video is
 * whole at the target. */
#define MOV_RECOVERY_MAX_SAMPLES 300
#define MOV_RECOVERY_MAX_BYTES (64 << 20)

typedef struct MOVRecoveryProbe {
    AVCodecContext *avctx;
    AVCodecParserContext *parser;
    uint8_t *buf;
    unsigned buf_size;
    int scanned;
    int64_t bytes;
} MOVRecoveryProbe;

/**
 * Give a sample to the codec parser.
 *
 * @param full_picture set to what avpriv_parser_full_picture() returns
 */
static int mov_parse_sample(AVStream *st, MOVRecoveryProbe *probe, int sample,
                            int *full_picture)
{
    MOVStreamContext *sc = st->priv_data;
    const AVIndexEntry *e = &ffstream(st)->index_entries[sample];
    uint8_t *out;
    int out_size;

    if (++probe->scanned > MOV_RECOVERY_MAX_SAMPLES ||
        e->size > MOV_RECOVERY_MAX_BYTES - probe->bytes)
        return AVERROR(ERANGE);
    if (e->size <= 0 || e->pos < 0)
        return AVERROR_INVALIDDATA;
    probe->bytes += e->size;
    if (avio_seek(sc->pb, e->pos, SEEK_SET) != e->pos)
        return AVERROR(EIO);
    av_fast_padded_malloc(&probe->buf, &probe->buf_size, e->size);
    if (!probe->buf)
        return AVERROR(ENOMEM);
    if (avio_read(sc->pb, probe->buf, e->size) != e->size)
        return AVERROR_INVALIDDATA;
    av_parser_parse2(probe->parser, probe->avctx, &out, &out_size,
                     probe->buf, e->size, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
    *full_picture = avpriv_parser_full_picture(probe->parser);
    return 0;
}

/**
 * Whether the index holds every sample between two file positions. With a
 * complete fragment index, a seek reads only the fragments it lands in.
 */
static int mov_index_is_contiguous(MOVContext *mov, int64_t start, int64_t end)
{
    MOVFragmentIndex *frag_index = &mov->frag_index;

    if (!frag_index->complete)
        return 1;
    /* A cached sidx prefix locates a moof but does not account for
     * intervening fragments omitted from the index. */
    for (int i = FFMAX(search_frag_moof_offset(frag_index, start) - 1, 0);
         i < frag_index->nb_items && frag_index->item[i].moof_offset < end; i++)
        if (!frag_index->item[i].moof_end)
            return 0;
    return 1;
}

static int mov_recovery_before_min(const FFFormatContext *si,
                                   const AVStream *st, int64_t pts)
{
    return si->seek_min_ts != INT64_MIN &&
           av_compare_ts(pts, st->time_base,
                         si->seek_min_ts, si->seek_time_base) < 0;
}

/**
 * Find the sample from which the pictures decoded from a key sample are
 * whole, as the codec parser reports it. A key sample the parser knows
 * nothing about is whole.
 *
 * @return 1 when that sample is set in recovered, 0 when it comes after the
 *         target or the recovery is unknown, < 0 to give up
 */
static int mov_recovered_sample(AVFormatContext *s, AVStream *st,
                                MOVRecoveryProbe *probe, int key,
                                int end_sample, int64_t target, int *recovered)
{
    MOVContext *mov = s->priv_data;
    const FFStream *const sti = ffstream(st);
    int i = key, state, ret;
    int64_t end;

    av_parser_close(probe->parser);
    probe->parser = av_parser_init(st->codecpar->codec_id);
    if (!probe->parser)
        return AVERROR(ENOSYS);
    probe->parser->flags |= PARSER_FLAG_COMPLETE_FRAMES;

    ret = mov_parse_sample(st, probe, key, &state);
    if (ret < 0)
        return ret;
    while (!state) {
        if (++i >= end_sample ||
            sti->index_entries[i].timestamp > target)
            break;
        ret = mov_parse_sample(st, probe, i, &state);
        if (ret < 0)
            return ret;
    }
    end = i < sti->nb_index_entries ? sti->index_entries[i].pos : INT64_MAX;
    if (!mov_index_is_contiguous(mov, sti->index_entries[key].pos, end))
        return AVERROR(EAGAIN);
    *recovered = i;
    return i == key || state == 1;
}

/**
 * A key sample may be a recovery point, as with the intra refresh of a low
 * latency encoder. Look back for a key sample whose recovered picture is
 * presented by the target, and not before the lower bound of the seek.
 *
 * @return that key sample, or the given one when there is none within
 *         MOV_RECOVERY_MAX_SAMPLES samples
 */
static int mov_recovery_seek(AVFormatContext *s, AVStream *st, int sample,
                             int64_t target)
{
    MOVContext *mov = s->priv_data;
    const MOVStreamContext *sc = st->priv_data;
    const FFStream *const sti = ffstream(st);
    const FFFormatContext *si = ffformatcontext(s);
    const MOVIndexRange *range = sc->current.range;
    const int first = range ? range->start : 0;
    const int end_sample = range && range->end ? range->end : sti->nb_index_entries;
    const int64_t offset = mov_sample_dts(sc, 0);
    MOVRecoveryProbe probe = { 0 };
    int ret = sample;

    if (!sc->pb || sc->stsd_count != 1 ||
        !(sc->pb->seekable & AVIO_SEEKABLE_NORMAL) ||
        sc->cenc.aes_ctr || sc->cenc.encryption_index ||
        sc->cenc.default_encrypted_sample)
        return sample;
    target = av_sat_sub64(target, offset);

    probe.avctx = avcodec_alloc_context3(NULL);
    if (!probe.avctx ||
        avcodec_parameters_to_context(probe.avctx, st->codecpar) < 0)
        goto end;

    for (int key = sample;;) {
        int recovered, found;

        found = mov_recovered_sample(s, st, &probe, key, end_sample,
                                     target, &recovered);
        // A key sample that is whole at once.
        if (found < 0 || (found && key == sample && recovered == sample))
            goto end;
        if (found) {
            int64_t pts = mov_sample_pts(sc, sti, recovered);

            // Looking further back lands earlier.
            if (mov_recovery_before_min(si, st, av_sat_add64(pts, offset)))
                goto end;
            if (pts <= target) {
                if (key != sample)
                    av_log(s, AV_LOG_DEBUG, "stream %d, sample %d recovers "
                           "after the target, seeking to sample %d\n",
                           st->index, sample, key);
                ret = key;
                goto end;
            }
        }

        do {
            if (key-- <= first || sample - key > MOV_RECOVERY_MAX_SAMPLES)
                goto end;
        } while (!(sti->index_entries[key].flags & AVINDEX_KEYFRAME));
        if (!mov_index_is_contiguous(mov, sti->index_entries[key].pos,
                                     sti->index_entries[sample].pos))
            goto end;
    }

end:
    av_parser_close(probe.parser);
    avcodec_free_context(&probe.avctx);
    av_freep(&probe.buf);
    return ret;
}

/* The terminating range covers samples indexed after the edits. */
static MOVSampleCursor mov_search_range(const FFStream *sti, const MOVIndexRange *range,
                                       int64_t timestamp, int flags)
{
    int end = range->end ? range->end : sti->nb_index_entries;
    int sample = ff_index_search_timestamp(sti->index_entries + range->start,
                                           end - range->start, timestamp, flags);
    return (MOVSampleCursor){ range, sample < 0 ? sample : range->start + sample };
}

static MOVSampleCursor mov_search_edit_index(AVStream *st, int64_t timestamp,
                                            int64_t presentation, int flags, int nb_entries)
{
    const MOVStreamContext *sc = st->priv_data;
    const FFStream *sti = cffstream(st);
    const MOVIndexRange *range = sc->index_ranges;
    const MOVIndexRange *tail = sc->index_tail;
    MOVSampleCursor found;

    if (!range) {
        timestamp = av_sat_add64(timestamp, sc->time_offset);
        return (MOVSampleCursor){ NULL, ff_index_search_timestamp(sti->index_entries, nb_entries,
                                                                  timestamp, flags) };
    }
    /* IAMF substreams share the edits of the stream that has the index. */
    if (!sti->nb_index_entries)
        return (MOVSampleCursor){ NULL, -1 };

    while (range->end && range[1].end && range[1].presentation_start <= presentation)
        range++;
    if (!range->end || (!range[1].end && !sc->open_edit && presentation >=
        av_sat_add64(range->presentation_start, av_sat_sub64(range->media_end, range->media_start)) &&
        tail->start < sti->nb_index_entries))
        return mov_search_range(sti, tail, av_sat_add64(timestamp, sc->time_offset), flags);

    /* A packet decoded before the edit begins may still present its start. */
    if (presentation == range->presentation_start &&
        (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO ||
         st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) &&
        (range->first_dts == INT64_MIN || (flags & AVSEEK_FLAG_ANY) ||
         (sti->index_entries[range->start].flags & AVINDEX_KEYFRAME)))
        return (MOVSampleCursor){ range, range->start };
    if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
        timestamp = av_sat_sub64(timestamp, av_sat_add64(sc->min_corrected_pts, sc->dts_shift));
    timestamp = av_sat_sub64(timestamp, range->dts_offset);
    if (range == sc->open_edit && tail->start < sti->nb_index_entries &&
        timestamp >= sti->index_entries[tail->start].timestamp) {
        found = mov_search_range(sti, tail, timestamp, flags);
        if (found.index >= 0)
            return found;
    }
    found = mov_search_range(sti, range, timestamp, flags);
    /* A continued video edit can share its first GOP with the preceding edit. */
    while (found.index < 0 && (flags & AVSEEK_FLAG_BACKWARD) && range->first_dts != INT64_MIN)
        found = mov_search_range(sti, --range, INT64_MAX, flags);
    if (found.index >= 0)
        return found;
    /* Before this edit seeks to its start, past it to the next edit. */
    if (flags & AVSEEK_FLAG_BACKWARD)
        return (MOVSampleCursor){ range, range->start };
    range++;
    return (MOVSampleCursor){ range, range->end ? range->start : -1 };
}

/**
 * @param target the presentation time a recovery point must recover by, the
 *               requested one for every stream
 * @param check_pts whether a video key must also be presented by target
 */
static int mov_seek_stream(AVFormatContext *s, AVStream *st, int64_t timestamp,
                           int64_t presentation, int64_t target, int flags, int check_pts)
{
    MOVContext *mov = s->priv_data;
    MOVStreamContext *sc = st->priv_data;
    FFStream *const sti = ffstream(st);
    const int key_seek = (flags & AVSEEK_FLAG_BACKWARD) && !(flags & AVSEEK_FLAG_ANY) &&
                         st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && st->discard < AVDISCARD_ALL;
    MOVSampleCursor sample;
    int fragment, nb_entries, ret;
    int64_t dts;

    check_pts &= key_seek;
retry:
    dts = av_sat_sub64(timestamp, av_sat_add64(sc->min_corrected_pts, sc->dts_shift));
    fragment = mov_seek_fragment(s, st, sc->index_ranges ? timestamp : dts, presentation);
    if (fragment < 0)
        return fragment;
    nb_entries = sti->nb_index_entries;

search:
    /* Rebuild the edit map before searching newly indexed samples. */
    ret = mov_update_edit_timeline(mov, st);
    if (ret < 0)
        return ret;
    if (!sc->index_ranges)
        timestamp = dts;
    if (presentation == AV_NOPTS_VALUE)
        presentation = timestamp;

    sample = mov_search_edit_index(st, timestamp, presentation, flags, nb_entries);
    /* An earlier indexed key can hide one in an unread fragment. */
    while (check_pts && fragment > 0) {
        MOVFragmentIndex *fi = &mov->frag_index;
        /* A separate sidx entry precedes the actual moof. */
        int moof = fi->item[fragment].moof_end ? fragment : fragment + 1;
        const MOVFragmentIndexItem *item = moof < fi->nb_items ? &fi->item[moof] : NULL;
        const MOVFragmentStreamInfo *info = NULL;

        /* update_frag_index() stores tracks in stream order. */
        if (item && st->index < item->nb_stream_info)
            info = &item->stream_info[st->index];
        if (!info || info->id != sc->id)
            info = get_frag_stream_info(fi, moof, sc->id);

        if (info && info->index_base >= 0 && sample.index >= info->index_base)
            break;
        ret = mov_switch_root(s, -1, --fragment);
        if (ret < 0)
            return ret;
        if (ret > 0) {
            /* Insertion moves index_base past the new samples. Without
             * edits the suffix we already searched cannot gain a key. */
            nb_entries = info && info->index_base >= 0 ? info->index_base : sti->nb_index_entries;
            goto search;
        }
    }
    av_log(s, AV_LOG_TRACE, "stream %d, timestamp %"PRId64", sample %d\n", st->index, timestamp, sample.index);
    /* With edits, the search already handles targets before the start. */
    if (sample.index < 0 && !sc->index_ranges && sti->nb_index_entries &&
        timestamp < sti->index_entries[0].timestamp)
        sample.index = 0;
    if (sample.index < 0)
        return AVERROR_INVALIDDATA;

    while (!can_seek_to_key_sample(st, sample, presentation)) {
        MOVSampleCursor previous;
        int64_t step = FFMAX(sc->min_sample_duration, 1);

        if (sample.range == sc->index_ranges && sample.index == mov_first_sample(sc))
            break;
        timestamp    = av_sat_sub64(timestamp, step);
        presentation = av_sat_sub64(presentation, step);
        previous = mov_search_edit_index(st, timestamp, presentation, flags, sti->nb_index_entries);
        if (previous.index < 0)
            return AVERROR_INVALIDDATA;
        /* Keep the original sample if backing up finds another unusable key. */
        if (previous.range != sample.range || previous.index != sample.index) {
            if (can_seek_to_key_sample(st, previous, presentation))
                sample = previous;
            break;
        }
        if (timestamp == INT64_MIN && presentation == INT64_MIN)
            break;
    }

    /* A later key can lose leading pictures of the preceding GOP. */
    if (check_pts && sample.index > 0) {
        const MOVIndexRange *edit = sample.range && sample.range->end ? sample.range : sc->open_edit;
        int64_t pts = mov_edit_dts(sc, edit, mov_sample_pts(sc, sti, sample.index));
        int64_t before = av_sat_sub64(mov_edit_dts(sc, edit, sti->index_entries[sample.index].timestamp), 1);

        if (pts > target && before < timestamp && before < presentation) {
            timestamp = av_sat_add64(before, av_sat_add64(sc->min_corrected_pts, sc->dts_shift));
            presentation = before;
            goto retry;
        }
    }

    mov_set_current(sc, sample);
    sc->seek_pending = 1;
    if (ffformatcontext(s)->seek_has_preroll_flag && sample.index > 0 && key_seek)
        sc->current.index = mov_recovery_seek(s, st, sample.index, target);
    av_log(s, AV_LOG_TRACE, "stream %d, found sample %d\n", st->index, sc->current.index);

    return sc->current.index;
}

static int64_t mov_get_skip_samples(AVStream *st, int sample)
{
    FFStream *const sti = ffstream(st);
    const MOVStreamContext *sc = st->priv_data;
    int64_t first_ts, ts, off;

    if (st->codecpar->codec_type != AVMEDIA_TYPE_AUDIO ||
        sc->packet_skip ||
        sc->current.range != sc->index_ranges)
        return 0;

    first_ts = sti->index_entries[mov_first_sample(sc)].timestamp;
    ts = sti->index_entries[sample].timestamp;
    off = av_rescale_q(av_sat_sub64(ts, first_ts), st->time_base,
                       (AVRational){1, st->codecpar->sample_rate});
    return FFMAX(st->codecpar->initial_padding - off, 0);
}

static int64_t mov_seek_anchor(const AVStream *st, AVRational time_base,
                               int64_t dts, int64_t pts)
{
    const MOVStreamContext *sc = st->priv_data;

    /* Audio starts with the key in decode order, which leaves its decoder
     * the reordering delay as history before the first picture. A track with
     * non-key samples needs none: its decoder starts clean on a keyframe. */
    if (pts == dts || (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && !sc->has_nonkey))
        return av_rescale_q(dts, time_base, st->time_base);

    /* Rounding the PTS up can skip a cue still active at the seek point. */
    return av_rescale_q_rnd(pts, time_base, st->time_base, AV_ROUND_DOWN);
}

static int mov_read_seek(AVFormatContext *s, int stream_index, int64_t sample_time, int flags)
{
    MOVContext *mc = s->priv_data;
    const FFFormatContext *si = ffformatcontext(s);
    int64_t recovery_target = sample_time;
    AVStream *st;
    FFStream *sti;
    int sample;
    int i;

    if (stream_index >= s->nb_streams)
        return AVERROR_INVALIDDATA;

    st = s->streams[stream_index];
    sti = ffstream(st);
    // The pre-roll moved sample_time back; recovery is due by the request.
    if (si->seek_has_preroll_flag)
        recovery_target = av_rescale_q(si->seek_ts, si->seek_time_base,
                                       st->time_base);
    sample = mov_seek_stream(s, st, sample_time, AV_NOPTS_VALUE, recovery_target, flags, 0);
    if (sample < 0)
        return sample;

    /* Resend sample-description side data after flushing queued packets. */
    for (i = 0; i < s->nb_streams; i++) {
        MOVStreamContext *sc = s->streams[i]->priv_data;
        sc->last_edit_dts = sc->last_shown_dts = AV_NOPTS_VALUE;
        sc->last_stsd = NULL;
        sc->last_palette = NULL;
    }

    if (mc->seek_individually) {
        const AVRational time_base = st->time_base;
        const MOVStreamContext *sc = st->priv_data;
        const MOVIndexRange *edit = mov_current_edit(sc);
        int64_t seek_dts = mov_edit_dts(sc, edit, sti->index_entries[sample].timestamp);
        int64_t next_root_atom = mc->next_root_atom;
        int64_t presentation = AV_NOPTS_VALUE;
        const enum AVMediaType seek_type = st->codecpar->codec_type;
        int64_t seek_pts = seek_dts, audio_pts;

        if (seek_type == AVMEDIA_TYPE_VIDEO)
            presentation = FFMAX(edit ? edit->presentation_start : INT64_MIN,
                                 mov_edit_dts(sc, edit, mov_sample_pts(sc, sti, sample)));
        if ((flags & AVSEEK_FLAG_BACKWARD) && presentation != AV_NOPTS_VALUE &&
            av_compare_ts(presentation, time_base, si->seek_ts, si->seek_time_base) <= 0)
            seek_pts = presentation;
        /* sample_time leaves the audio its pre-roll before the request. */
        audio_pts = (flags & AVSEEK_FLAG_ANY) ? seek_dts : seek_pts;
        if (si->seek_has_preroll_flag)
            audio_pts = FFMAX(FFMIN(audio_pts, sample_time), seek_dts);
        sti->skip_samples = mov_get_skip_samples(st, sample);

        for (i = 0; i < s->nb_streams; i++) {
            AVStream *const st  = s->streams[i];
            FFStream *const sti = ffstream(st);
            const MOVStreamContext *sc = st->priv_data;
            int64_t timestamp, target, edit_time = AV_NOPTS_VALUE;

            if (stream_index == i)
                continue;

            mc->next_root_atom = 0;
            timestamp = mov_seek_anchor(st, time_base, seek_dts,
                                        st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO ? audio_pts : seek_pts);
            /* the video search takes a presentation time, undo its offset */
            if (seek_pts == seek_dts && seek_type == AVMEDIA_TYPE_VIDEO && st->codecpar->codec_type == seek_type)
                timestamp = av_sat_add64(timestamp, av_sat_add64(sc->min_corrected_pts, sc->dts_shift));
            if (presentation != AV_NOPTS_VALUE &&
                (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO || st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO))
                edit_time = av_rescale_q(presentation, time_base, st->time_base);
            target = av_rescale_q_rnd(si->seek_ts, si->seek_time_base, st->time_base, AV_ROUND_DOWN);
            /* Next to seeked audio, its discarded pre-roll must come before. */
            if (si->seek_has_preroll_flag && seek_type == AVMEDIA_TYPE_AUDIO &&
                st->codecpar->codec_type == seek_type &&
                st->codecpar->seek_preroll > 0 && st->codecpar->sample_rate > 0)
                timestamp = av_sat_sub64(timestamp, av_rescale_q(st->codecpar->seek_preroll,
                                                                 (AVRational){ 1, st->codecpar->sample_rate },
                                                                 st->time_base));
            sample = mov_seek_stream(s, st, timestamp, edit_time, target, flags, seek_pts != seek_dts);
            if (sample >= 0)
                sti->skip_samples = mov_get_skip_samples(st, sample);

            /* Reading resumes from the earliest fragment a read stream landed
             * in; a discarded chapter track would send it back to the start. */
            if ((st->discard != AVDISCARD_ALL || sc->iamf) && mc->next_root_atom &&
                (!next_root_atom || mc->next_root_atom < next_root_atom))
                next_root_atom = mc->next_root_atom;
        }
        mc->next_root_atom = next_root_atom;
    } else {
        const MOVStreamContext *target = st->priv_data;
        const MOVIndexRange *range = target->current.range;

        for (i = 0; i < s->nb_streams; i++) {
            MOVStreamContext *sc;
            st = s->streams[i];
            sc = st->priv_data;
            mov_rewind_samples(sc);
            sc->seek_pending = 1;
        }
        while (1) {
            MOVStreamContext *sc;
            AVIndexEntry *entry = mov_find_next_sample(s, &st);
            if (!entry)
                return AVERROR_INVALIDDATA;
            sc = st->priv_data;
            if (sc->ffindex == stream_index && sc->current.index == sample && sc->current.range == range)
                break;
            mov_current_sample_inc(sc);
        }
    }
    return 0;
}

#define OFFSET(x) offsetof(MOVContext, x)
#define FLAGS AV_OPT_FLAG_VIDEO_PARAM | AV_OPT_FLAG_DECODING_PARAM
static const AVOption mov_options[] = {
    {"use_absolute_path",
        "allow using absolute path when opening alias, this is a possible security issue",
        OFFSET(use_absolute_path), AV_OPT_TYPE_BOOL, {.i64 = 0},
        0, 1, FLAGS},
    {"seek_streams_individually",
        "Seek each stream individually to the closest point",
        OFFSET(seek_individually), AV_OPT_TYPE_BOOL, { .i64 = 1 },
        0, 1, FLAGS},
    {"ignore_editlist", "Ignore the edit list atom.", OFFSET(ignore_editlist), AV_OPT_TYPE_BOOL, {.i64 = 0},
        0, 1, FLAGS},
    {"best_fit_ts",
        "fit audio timestamps to known packet lengths in samples",
        OFFSET(best_fit_ts), AV_OPT_TYPE_BOOL, {.i64 = 0},
        0, 1, FLAGS},
    {"advanced_editlist", "Deprecated, has no effect.", OFFSET(advanced_editlist), AV_OPT_TYPE_BOOL, {.i64 = 1},
        0, 1, FLAGS | AV_OPT_FLAG_DEPRECATED},
    {"ignore_chapters", "", OFFSET(ignore_chapters), AV_OPT_TYPE_BOOL, {.i64 = 0},
        0, 1, FLAGS},
    {"use_mfra_for",
        "use mfra as the fragment index and for fragment timestamps",
        OFFSET(use_mfra_for), AV_OPT_TYPE_INT, {.i64 = FF_MOV_FLAG_MFRA_AUTO},
        -1, FF_MOV_FLAG_MFRA_PTS, FLAGS,
        .unit = "use_mfra_for"},
    {"auto", "auto", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_MFRA_AUTO}, 0, 0,
        FLAGS, .unit = "use_mfra_for" },
    {"dts", "dts", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_MFRA_DTS}, 0, 0,
        FLAGS, .unit = "use_mfra_for" },
    {"pts", "pts", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_MFRA_PTS}, 0, 0,
        FLAGS, .unit = "use_mfra_for" },
    {"use_tfdt", "use tfdt for fragment timestamps", OFFSET(use_tfdt), AV_OPT_TYPE_BOOL, {.i64 = 1},
        0, 1, FLAGS},
    { "export_all", "Export unrecognized metadata entries", OFFSET(export_all),
        AV_OPT_TYPE_BOOL, { .i64 = 0 }, 0, 1, .flags = FLAGS },
    { "export_xmp", "Export full XMP metadata", OFFSET(export_xmp),
        AV_OPT_TYPE_BOOL, { .i64 = 0 }, 0, 1, .flags = FLAGS },
    { "activation_bytes", "Secret bytes for Audible AAX files", OFFSET(activation_bytes),
        AV_OPT_TYPE_BINARY, .flags = AV_OPT_FLAG_DECODING_PARAM },
    { "audible_key", "AES-128 Key for Audible AAXC files", OFFSET(audible_key),
        AV_OPT_TYPE_BINARY, .flags = AV_OPT_FLAG_DECODING_PARAM },
    { "audible_iv", "AES-128 IV for Audible AAXC files", OFFSET(audible_iv),
        AV_OPT_TYPE_BINARY, .flags = AV_OPT_FLAG_DECODING_PARAM },
    { "audible_fixed_key", // extracted from libAAX_SDK.so and AAXSDKWin.dll files!
        "Fixed key used for handling Audible AAX files", OFFSET(audible_fixed_key),
        AV_OPT_TYPE_BINARY, {.str="77214d4b196a87cd520045fd20a51d67"},
        .flags = AV_OPT_FLAG_DECODING_PARAM },
    { "decryption_key", "The default media decryption key (hex)", OFFSET(decryption_default_key), AV_OPT_TYPE_BINARY, .flags = AV_OPT_FLAG_DECODING_PARAM },
    { "decryption_keys", "The media decryption keys by KID (hex)", OFFSET(decryption_keys), AV_OPT_TYPE_DICT, .flags = AV_OPT_FLAG_DECODING_PARAM },
    { "enable_drefs", "Enable external track support.", OFFSET(enable_drefs), AV_OPT_TYPE_BOOL,
        {.i64 = 0}, 0, 1, FLAGS },
    { "max_stts_delta", "treat offsets above this value as invalid", OFFSET(max_stts_delta), AV_OPT_TYPE_INT, {.i64 = UINT_MAX-48000*10 }, 0, UINT_MAX, .flags = AV_OPT_FLAG_DECODING_PARAM },
    { "interleaved_read", "Interleave packets from multiple tracks at demuxer level", OFFSET(interleaved_read), AV_OPT_TYPE_BOOL, {.i64 = 1 }, 0, 1, .flags = AV_OPT_FLAG_DECODING_PARAM },

    { NULL },
};

static const AVClass mov_class = {
    .class_name = "mov,mp4,m4a,3gp,3g2,mj2",
    .item_name  = av_default_item_name,
    .option     = mov_options,
    .version    = LIBAVUTIL_VERSION_INT,
};

const FFInputFormat ff_mov_demuxer = {
    .p.name         = "mov,mp4,m4a,3gp,3g2,mj2",
    .p.long_name    = NULL_IF_CONFIG_SMALL("QuickTime / MOV"),
    .p.priv_class   = &mov_class,
    .p.extensions   = "mov,mp4,m4a,3gp,3g2,mj2,psp,m4v,m4b,ism,ismv,isma,f4v,avif,heic,heif",
    .p.flags        = AVFMT_NO_BYTE_SEEK | AVFMT_SEEK_TO_PTS | AVFMT_SHOW_IDS,
    .priv_data_size = sizeof(MOVContext),
    .flags_internal = FF_INFMT_FLAG_INIT_CLEANUP,
    .read_probe     = mov_probe,
    .read_header    = mov_read_header,
    .read_packet    = mov_read_packet,
    .rescale_probed_trims = mov_rescale_probed_trims,
    .read_close     = mov_read_close,
    .read_seek      = mov_read_seek,
};

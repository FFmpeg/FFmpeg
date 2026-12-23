/*
 * ISO Media common code
 * copyright (c) 2001 Fabrice Bellard
 * copyright (c) 2002 Francois Revol <revol@free.fr>
 * copyright (c) 2006 Baptiste Coudurier <baptiste.coudurier@free.fr>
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

#ifndef AVFORMAT_ISOM_H
#define AVFORMAT_ISOM_H

#include <stddef.h>
#include <stdint.h>

#include "libavutil/encryption_info.h"
#include "libavutil/mastering_display_metadata.h"
#include "libavutil/ambient_viewing_environment.h"
#include "libavutil/spherical.h"
#include "libavutil/stereo3d.h"

#include "libavcodec/exif.h"
#include "avio.h"
#include "internal.h"
#include "dv.h"

/* isom.c */
extern const AVCodecTag ff_mp4_obj_type[];
extern const AVCodecTag ff_codec_movvideo_tags[];
extern const AVCodecTag ff_codec_movaudio_tags[];
extern const AVCodecTag ff_codec_movsubtitle_tags[];
extern const AVCodecTag ff_codec_movdata_tags[];

/* ISO/IEC 14496-1 objectTypeIndication of an MPEG-2 video profile, from
 * 0x60 (Simple) to 0x65 (4:2:2); Main when the profile is unknown. */
static inline int ff_mp4_mpeg2_object_type(int profile)
{
    return profile >= AV_PROFILE_MPEG2_422 && profile <= AV_PROFILE_MPEG2_SIMPLE ?
           0x65 - profile : 0x61;
}

#define MOV_LANG_UND 0x55c4 /* packed "und" */

/**
 * Pack a lowercase ISO 639-1 or ISO 639-2 code as ISO 639-2/T.
 *
 * @return the packed 15-bit code, or -1 if the input cannot be packed.
 */
int ff_mov_pack_lang(const char lang[4]);

/**
 * Map a Macintosh or packed language code to ISO 639-2/B when known.
 *
 * @param to receives the null-terminated three-letter code, or an empty string.
 * @return 1 if the code was mapped or unpacked, or 0 otherwise.
 */
int ff_mov_lang_to_iso639(unsigned code, char to[4]);

#define FF_AMR_CONFIG_ATOM_SIZE 17

int ff_amr_write_config_atom(AVIOContext *pb,
                             enum AVCodecID codec_id,
                             int quicktime);

/**
 * Check that an AMR packet holds one RFC 4867 frame per channel.
 * The MOV muxer historically allows a short final AMR-NB frame.
 *
 * @return 0 on success, AVERROR_INVALIDDATA for a missing or invalid frame,
 *         or AVERROR_PATCHWELCOME if more data follows the frame block.
 */
int ff_amr_check_frame_block(enum AVCodecID codec_id,
                             const uint8_t *buf, int size,
                             int channels);

struct AVAESCTR;

/* the QuickTime file format is quite convoluted...
 * it has lots of index tables, each indexing something in another one...
 * Here we just use what is needed to read the chunks
 */

typedef struct MOVTimeToSample {
    uint8_t present; ///< timing supplied for this coded sample
    uint8_t run_start;      ///< first sample of a trun
    unsigned int duration;
    int offset;
} MOVTimeToSample;

typedef struct MOVStts {
    unsigned int count;
    unsigned int duration;
} MOVStts;

typedef struct MOVCtts {
    unsigned int count;
    int offset;
} MOVCtts;

typedef struct MOVStsc {
    int first;
    int count;
    int id;
    int index; ///< first index entry of these chunks or fragment, INT_MAX if none
} MOVStsc;

typedef enum MOVComponentType {
    /* ISO/IEC 23001-17 Table 1 */
    MOV_CMPD_TYPE_MONOCHROME = 0,
} MOVComponentType;

typedef struct MOVCmpd {
    uint32_t component_count;
    uint16_t *component_types;
} MOVCmpd;

typedef struct MOVUnccComponent {
    uint16_t component_index;
    uint16_t component_bit_depth;
    uint8_t component_format;
    uint8_t component_align_size;
} MOVUnccComponent;

typedef struct MOVUncc {
    uint8_t version;
    uint32_t profile;
    uint32_t component_count;
    MOVUnccComponent *components;
    uint8_t sampling_type, interleave_type, block_size;
    uint32_t pixel_size, row_align_size, tile_align_size;
    uint32_t num_tile_cols_minus_one, num_tile_rows_minus_one;
    uint8_t block_flags;
} MOVUncc;

typedef struct MOVElst {
    int64_t duration;
    int64_t time;
    int64_t presentation_start; ///< start on the track timeline, or INT64_MAX until mapped
    float rate;
} MOVElst;

typedef struct MOVDref {
    uint32_t type;
    char *path;
    char *dir;
    char volume[28];
    char filename[64];
    int16_t nlvl_to, nlvl_from;
} MOVDref;

typedef struct MovTref {
    uint32_t    name;
    int         nb_id;
    uint32_t   *id; ///< trackID of the referenced track
} MovTref;

typedef struct MOVAtom {
    uint32_t type;
    int64_t size; /* total size (excluding the size and type fields) */
} MOVAtom;

struct MOVParseTableEntry;

typedef struct MOVFragment {
    int found_tfhd;
    unsigned track_id;
    uint64_t base_data_offset;
    uint64_t moof_offset;
    uint64_t implicit_offset;
    unsigned stsd_id;
    unsigned duration;
    unsigned size;
    unsigned flags;
} MOVFragment;

typedef struct MOVTrackExt {
    unsigned track_id;
    unsigned stsd_id;
    unsigned duration;
    unsigned size;
    unsigned flags;
} MOVTrackExt;

typedef struct MOVSbgp {
    unsigned int count;
    unsigned int index;
} MOVSbgp;

typedef struct MOVEncryptionIndex {
    // Individual encrypted samples.  If there are no elements, then the default
    // settings will be used.
    unsigned int nb_encrypted_samples;
    AVEncryptionInfo **encrypted_samples;

    uint8_t* auxiliary_info_sizes;
    size_t auxiliary_info_sample_count;
    uint8_t auxiliary_info_default_size;
    uint64_t* auxiliary_offsets;  ///< Absolute seek position
    size_t auxiliary_offsets_count;
} MOVEncryptionIndex;

typedef struct MOVFragmentStreamInfo {
    int id;
    int64_t sidx_pts;
    int64_t first_tfra_pts;
    int64_t tfdt_dts;
    int64_t next_trun_dts;
    // Index of the first sample in the fragment.
    int index_base;
    MOVEncryptionIndex *encryption_index;
    int stsd_id; // current fragment stsd_id
} MOVFragmentStreamInfo;

typedef struct MOVFragmentIndexItem {
    int64_t moof_offset;
    int64_t moof_end;
    int headers_read;
    int current;
    int nb_stream_info;
    MOVFragmentStreamInfo * stream_info;
} MOVFragmentIndexItem;

typedef struct MOVFragmentIndex {
    int allocated_size;
    int complete;
    int current;
    int nb_items;
    MOVFragmentIndexItem * item;
} MOVFragmentIndex;

typedef struct MOVIndexRange {
    int64_t start;
    int64_t end;
    int64_t media_start, media_end;
    int64_t presentation_start;
    int64_t dts_offset;
    int64_t first_dts;          ///< earliest decode time when continuing a GOP across edits
    int64_t duration;           ///< edit duration in movie ticks, or track ticks with best_fit_ts
    int buffer_preroll;         ///< the next forward audio edit may reuse the last packet on a pipe
} MOVIndexRange;

/* Repeated edits can present the same coded sample at different times. */
typedef struct MOVSampleCursor {
    const MOVIndexRange *range;
    int index;                  ///< entry in the coded sample index
} MOVSampleCursor;

typedef struct MOVSampleDescription {
    uint32_t *palette;
    uint8_t *extradata;
    int extradata_size;
    struct AVVorbisParseContext *vorbis_parse;
    int sample_rate, frame_size;
} MOVSampleDescription;

typedef struct MOVStreamContext {
    AVIOContext *pb;
    int refcount;
    int pb_is_copied;
    int id;               ///< AVStream id
    int ffindex;          ///< AVStream index
    int next_chunk;
    unsigned int chunk_count;
    int64_t *chunk_offsets;
    unsigned int tts_count;
    unsigned int tts_allocated_size;
    MOVTimeToSample *tts_data;
    unsigned int stts_count;
    unsigned int stts_allocated_size;
    MOVStts *stts_data;
    unsigned int sdtp_count;
    uint8_t *sdtp_data;
    unsigned int ctts_count;
    unsigned int ctts_allocated_size;
    MOVCtts *ctts_data;
    unsigned int stsc_count;
    MOVStsc *stsc_data;
    unsigned int stsc_allocated_size; ///< with fragment runs appended
    unsigned int stsc_fragment_count; ///< fragment runs after the original chunk runs
    unsigned int stsc_index; ///< stsc entry of the last sample description lookup
    unsigned int stps_count;
    unsigned *stps_data;  ///< partial sync sample for mpeg-2 open gop
    MOVCmpd *cmpd;
    MOVUncc *uncc;
    MOVElst *elst_data;
    unsigned int elst_count;
    int elst_updated;       ///< a fragment of a QuickTime file updated the edit list
    int elst_samples;       ///< mapped sample count, -1 to rebuild, INT_MAX if appends need no remapping
    unsigned int sample_size; ///< may contain value calculated from stsd or value from stsz atom
    unsigned int stsz_sample_size; ///< always contains sample size from stsz atom
    unsigned int sample_count;
    unsigned int *sample_sizes;
    int keyframe_absent;
    unsigned int keyframe_count;
    int *keyframes;
    int has_nonkey;       ///< an indexed sample is not a keyframe
    int time_scale;
    int64_t time_offset;  ///< time offset of the edit list entries
    int64_t min_corrected_pts;  ///< minimum Composition time shown by the edits excluding empty edits.
    int stbl_index_entries; ///< initial index entries
    int64_t stbl_end; ///< DTS after the initial sample table
    int64_t media_duration; ///< known media duration before edit mapping
    int64_t first_frag_offset; ///< earliest fragment indexed for this track by SIDX or decode-time TFRA
    int64_t edit_read_end; ///< latest finite edit media end
    MOVSampleCursor current;
    int seek_pending; ///< The sample selected by a seek has not been read yet.
    int tfra_uses_edit_offset;  ///< TFRA + time_offset agreed with the fragment decode time
    int64_t last_edit_dts;      ///< last video DTS returned while the fragment edit map grows
    int64_t last_shown_dts;     ///< DTS of the last video packet not discarded
    int packet_skip;                ///< leading skip goes in packet side data
    PacketList edit_preroll;
    MOVIndexRange* index_ranges;
    MOVIndexRange *index_tail;      ///< terminating range for samples indexed after the edits
    const MOVIndexRange *open_edit; ///< the last edit, when it also maps the samples indexed later
    unsigned int bytes_per_frame;
    unsigned int samples_per_frame;
    int dv_audio_container;
    int pseudo_stream_id; ///< -1 means demux all ids
    int16_t audio_cid;    ///< stsd audio compression id
    unsigned drefs_count;
    MOVDref *drefs;
    int dref_id;
    int nb_tref_tags;
    MovTref *tref_tags;
    int width;            ///< tkhd width
    int height;           ///< tkhd height
    int h_spacing;        ///< pasp hSpacing
    int v_spacing;        ///< pasp vSpacing
    int dts_shift;        ///< dts shift when ctts is negative
    int64_t data_size;
    uint32_t tmcd_flags;  ///< tmcd track flags
    uint8_t tmcd_nb_frames;  ///< tmcd number of frames per tick / second
    int64_t track_end;    ///< used for dts generation in fragmented movie files
    unsigned int rap_group_count;
    MOVSbgp *rap_group;
    unsigned int sync_group_count;
    MOVSbgp *sync_group;
    uint8_t *sgpd_sync;
    uint32_t sgpd_sync_count;
    int sample_offsets_count;
    int *open_key_samples;
    int open_key_samples_count;
    uint32_t min_sample_duration;
    int stored_time_scale; ///< best_fit_ts: time scale the sample table was moved from, 0 if it was not
    int64_t smpb_count;    ///< valid samples of the iTunSMPB tag in use, 0 if there is none
    int64_t smpb_end;      ///< coded sample the iTunSMPB padding starts at, 0 if not known
    int smpb_frame_size;   ///< frame size smpb_end is based on

    int nb_frames_for_fps;
    int64_t duration_for_fps;

    MOVSampleDescription *stsd_data;
    int stsd_count;
    MOVSampleDescription *last_stsd; ///< description last sent to the decoder
    const uint32_t *last_palette; ///< palette last sent, NULL after a seek
    int64_t vorbis_next_index; ///< next media sample for which block history applies
    int stsd_gama_trc;  ///< transfer from the gama atom of the sample description being read
    int stsd_colr_trc;  ///< the colr atom of the sample description being read sets the transfer
    int stsd_version;

    int32_t *display_matrix;
    AVStereo3D *stereo3d;
    size_t stereo3d_size;
    AVSphericalMapping *spherical;
    size_t spherical_size;
    AVMasteringDisplayMetadata *mastering;
    size_t mastering_size;
    AVContentLightMetadata *coll;
    size_t coll_size;
    AVAmbientViewingEnvironment *ambient;
    size_t ambient_size;

    uint32_t format;

    int64_t sidx_end;  ///< indexed presentation endpoint in track ticks
    int has_sidx;  // If there is an sidx entry for this stream.
    struct {
        struct AVAESCTR* aes_ctr;
        struct AVAES *aes_ctx;
        MOVFragmentStreamInfo **sample_frags; ///< fragment of each indexed sample
        unsigned int sample_frags_allocated_size;
        int sample_frags_count;
        int default_is_protected;
        int missing_iv_warned;
        unsigned int per_sample_iv_size;  // Either 0, 8, or 16.
        AVEncryptionInfo *default_encrypted_sample;
        MOVEncryptionIndex *encryption_index;
    } cenc;

    struct IAMFDemuxContext *iamf;
    int iamf_stream_offset;
    struct HEIFItemExtent *heif_extents;
    int nb_heif_extents;
} MOVStreamContext;

typedef struct HEIFItemExtent {
    int64_t offset;
    int64_t length;
} HEIFItemExtent;

typedef struct HEIFItemRef {
    uint32_t type;
    int item_id;
} HEIFItemRef;

typedef struct HEIFItem {
    AVStream *st;
    AVStreamGroup *stg;
    HEIFItemRef *iref_from_list;
    int nb_iref_from_list;
    HEIFItemRef *iref_to_list;
    int nb_iref_to_list;
    int flags;
    char *name;
    int item_id;
    HEIFItemExtent *extents;
    int nb_extents;
    int width;
    int height;
    int rotation;
    int hflip;
    int vflip;
    int type;
    int is_gainmap;
    int is_alpha;
    int is_idat_relative;
    int has_implied_length;  // last extent runs to the end of its container (ISO/IEC 14496-12 8.11.3.1)
    AVExifMetadata ifd;
    uint8_t *icc_profile;
    size_t icc_profile_size;
} HEIFItem;

typedef struct HEIFGroup {
    HEIFItem *item;
    HEIFItem **item_list;
    int16_t *item_id_list;
    unsigned *item_idx_list;
    int nb_items;
} HEIFGroup;

typedef struct MOVContext {
    const AVClass *class; ///< class for private options
    AVFormatContext *fc;
    int time_scale;
    int64_t duration;     ///< duration of the longest track
    int found_moov;       ///< 'moov' atom has been found
    int found_iloc;       ///< 'iloc' atom has been found
    int found_iinf;       ///< 'iinf' atom has been found
    int found_mdat;       ///< 'mdat' atom has been found
    int found_hdlr_mdta;  ///< 'hdlr' atom with type 'mdta' has been found
    int trak_index;       ///< Index of the current 'trak'
    char **meta_keys;
    unsigned meta_keys_count;
    DVDemuxContext *dv_demux;
    AVFormatContext *dv_fctx;
    int isom;             ///< 1 if file is ISO Media (mp4/3gp)
    MOVFragment fragment; ///< current fragment in moof atom
    MOVTrackExt *trex_data;
    unsigned trex_count;
    int itunes_metadata;  ///< metadata are itunes style
    AVDictionary *udta_fallback; ///< movie loci and date, used when no other box has them
    int handbrake_version;
    int *chapter_tracks;
    unsigned int nb_chapter_tracks;
    int use_absolute_path;
    int ignore_editlist;
    int best_fit_ts;
    int advanced_editlist;
    int ignore_chapters;
    int seek_individually;
    int64_t next_root_atom; ///< offset of the next root atom
    int64_t continued_at;   ///< next_root_atom at which more data was found
    int export_all;
    int export_xmp;
    int *bitrates;          ///< bitrates read before streams creation
    int bitrates_count;
    int moov_retry;
    int use_mfra_for;
    int has_looked_for_mfra;
    int use_tfdt;
    MOVFragmentIndex frag_index;
    uint8_t *pssh_side_data;
    unsigned int pssh_side_data_allocated;
    int atom_depth;
    unsigned int aax_mode;  ///< 'aax' file has been detected
    uint8_t file_key[20];
    uint8_t file_iv[20];
    void *activation_bytes;
    int activation_bytes_size;
    void *audible_fixed_key;
    int audible_fixed_key_size;
    void *audible_key;
    int audible_key_size;
    void *audible_iv;
    int audible_iv_size;
    struct AVAES *aes_decrypt;
    uint8_t *decryption_default_key;
    int decryption_default_key_len;
    int enable_drefs;
    int32_t movie_display_matrix[3][3]; ///< display matrix from mvhd
    int have_read_mfra_size;
    uint32_t mfra_size;
    uint32_t max_stts_delta;
    int primary_item_id;
    int cur_item_id;
    HEIFItem **heif_item;
    int nb_heif_item;
    HEIFGroup *heif_group;
    int nb_heif_group;
    int64_t idat_offset;
    int64_t idat_size;
    int interleaved_read;
    AVDictionary* decryption_keys;
    unsigned heif_icc_profile_items;
} MOVContext;

int ff_mp4_read_descr_len(AVIOContext *pb);
int ff_mp4_read_descr(void *logctx, AVIOContext *pb, int *tag);
int ff_mp4_read_dec_config_descr(void *logctx, AVStream *st, AVIOContext *pb);
void ff_mp4_parse_es_descr(AVIOContext *pb, int *es_id);

#define MP4ODescrTag                    0x01
#define MP4IODescrTag                   0x02
#define MP4ESDescrTag                   0x03
#define MP4DecConfigDescrTag            0x04
#define MP4DecSpecificDescrTag          0x05
#define MP4SLDescrTag                   0x06

#define MOV_TFHD_BASE_DATA_OFFSET       0x01
#define MOV_TFHD_STSD_ID                0x02
#define MOV_TFHD_DEFAULT_DURATION       0x08
#define MOV_TFHD_DEFAULT_SIZE           0x10
#define MOV_TFHD_DEFAULT_FLAGS          0x20
#define MOV_TFHD_DURATION_IS_EMPTY  0x010000
#define MOV_TFHD_DEFAULT_BASE_IS_MOOF 0x020000

#define MOV_TRUN_DATA_OFFSET            0x01
#define MOV_TRUN_FIRST_SAMPLE_FLAGS     0x04
#define MOV_TRUN_SAMPLE_DURATION       0x100
#define MOV_TRUN_SAMPLE_SIZE           0x200
#define MOV_TRUN_SAMPLE_FLAGS          0x400
#define MOV_TRUN_SAMPLE_CTS            0x800

#define MOV_FRAG_SAMPLE_FLAG_DEGRADATION_PRIORITY_MASK 0x0000ffff
#define MOV_FRAG_SAMPLE_FLAG_IS_NON_SYNC               0x00010000
#define MOV_FRAG_SAMPLE_FLAG_PADDING_MASK              0x000e0000
#define MOV_FRAG_SAMPLE_FLAG_REDUNDANCY_MASK           0x00300000
#define MOV_FRAG_SAMPLE_FLAG_DEPENDED_MASK             0x00c00000
#define MOV_FRAG_SAMPLE_FLAG_DEPENDS_MASK              0x03000000

#define MOV_FRAG_SAMPLE_FLAG_DEPENDS_NO                0x02000000
#define MOV_FRAG_SAMPLE_FLAG_DEPENDS_YES               0x01000000

#define MOV_TKHD_FLAG_ENABLED       0x0001
#define MOV_TKHD_FLAG_IN_MOVIE      0x0002
#define MOV_TKHD_FLAG_IN_PREVIEW    0x0004
#define MOV_TKHD_FLAG_IN_POSTER     0x0008

#define MOV_INFE_FLAG_HIDDEN            0x01

#define MOV_SAMPLE_DEPENDENCY_UNKNOWN 0x0
#define MOV_SAMPLE_DEPENDENCY_YES     0x1
#define MOV_SAMPLE_DEPENDENCY_NO      0x2

/* https://developer.apple.com/documentation/quicktime-file-format/graphics_modes */
#define MOV_GRAPHICS_MODE_COPY                  0x0
#define MOV_GRAPHICS_MODE_DITHER_COPY           0x40
#define MOV_GRAPHICS_MODE_BLEND                 0x20
#define MOV_GRAPHICS_MODE_TRANSPARENT           0x24
#define MOV_GRAPHICS_MODE_STRAIGHT_ALPHA        0x100
#define MOV_GRAPHICS_MODE_PREMUL_WHITE_ALPHA    0x101
#define MOV_GRAPHICS_MODE_PREMUL_BLACK_ALPHA    0x102
#define MOV_GRAPHICS_MODE_COMPOSITION           0x103
#define MOV_GRAPHICS_MODE_STRAIGHT_ALPHA_BLEND  0x104

#define TAG_IS_AVCI(tag)                    \
    ((tag) == MKTAG('a', 'i', '5', 'p') ||  \
     (tag) == MKTAG('a', 'i', '5', 'q') ||  \
     (tag) == MKTAG('a', 'i', '5', '2') ||  \
     (tag) == MKTAG('a', 'i', '5', '3') ||  \
     (tag) == MKTAG('a', 'i', '5', '5') ||  \
     (tag) == MKTAG('a', 'i', '5', '6') ||  \
     (tag) == MKTAG('a', 'i', '1', 'p') ||  \
     (tag) == MKTAG('a', 'i', '1', 'q') ||  \
     (tag) == MKTAG('a', 'i', '1', '2') ||  \
     (tag) == MKTAG('a', 'i', '1', '3') ||  \
     (tag) == MKTAG('a', 'i', '1', '5') ||  \
     (tag) == MKTAG('a', 'i', '1', '6') ||  \
     (tag) == MKTAG('a', 'i', 'v', 'x') ||  \
     (tag) == MKTAG('A', 'V', 'i', 'n'))


/* Read an ES descriptor, optionally preceded by version and flags. */
int ff_mov_read_esds(AVFormatContext *fc, AVIOContext *pb);
/* Read the WAVEFORMATEX of a MOV wave atom or CAF cookie, keeping the codec tag. */
int ff_mov_read_wfex(AVFormatContext *fc, AVIOContext *pb, AVCodecParameters *par, int size);
int ff_mov_audio_sample_rate(const AVCodecParameters *par);

/** These codecs can signal a shorter block than the nominal packet size. */
static inline int ff_mov_has_variable_frame_size(enum AVCodecID id)
{
    return id == AV_CODEC_ID_FLAC || id == AV_CODEC_ID_ALAC ||
           id == AV_CODEC_ID_OPUS || id == AV_CODEC_ID_VORBIS;
}

/**
 * Decoded length of an audio packet, read from its coded frame headers or
 * else derived from the codec parameters.
 *
 * Pass NULL for pkt to get the nominal MOV frame size from the codec parameters.
 * For Vorbis, pass every packet of the active configuration in decode order.
 * @return the decoded sample count at par->sample_rate, or 0 if it is
 *         unknown or exceeds INT_MAX
 */
int ff_mov_packet_samples(AVCodecParameters *par, const AVPacket *pkt,
                          struct AVVorbisParseContext **vorbis);

int ff_mov_read_stsd_entries(MOVContext *c, AVIOContext *pb, int entries);

/** Locate STREAMINFO in raw or native FLAC extradata for muxing. */
const uint8_t *ff_isom_flac_streaminfo(const uint8_t *data, int64_t size);

/** Read STREAMINFO from a dfLa payload, excluding the atom header. */
int ff_isom_read_dfla(void *logctx, AVCodecParameters *par, AVIOContext *pb, int64_t size);

/** Write a dfLa box from a validated FLAC STREAMINFO block. */
int ff_isom_write_dfla(AVIOContext *pb, const uint8_t *streaminfo);

void ff_mov_write_chan(AVIOContext *pb, int64_t channel_layout);

#define FF_MOV_FLAG_MFRA_AUTO -1
#define FF_MOV_FLAG_MFRA_DTS 1
#define FF_MOV_FLAG_MFRA_PTS 2

/**
 * Compute codec id for 'lpcm' tag.
 * See CoreAudioTypes and AudioStreamBasicDescription at Apple.
 */
static inline enum AVCodecID ff_mov_get_lpcm_codec_id(int bps, int flags)
{
    /* lpcm flags:
     * 0x1 = float
     * 0x2 = big-endian
     * 0x4 = signed
     */
    return ff_get_pcm_codec_id(bps, flags & 1, flags & 2, flags & 4 ? -1 : 0);
}

#define MOV_ISMV_TTML_TAG MKTAG('d', 'f', 'x', 'p')
#define MOV_MP4_TTML_TAG  MKTAG('s', 't', 'p', 'p')
#define MOV_MP4_FPCM_TAG  MKTAG('f', 'p', 'c', 'm')
#define MOV_MP4_IPCM_TAG  MKTAG('i', 'p', 'c', 'm')

#define MOV_MP4_DJMD_TAG  MKTAG('d', 'j', 'm', 'd')
#define MOV_MP4_DBGI_TAG  MKTAG('d', 'b', 'g', 'i')

struct MP4TrackKindValueMapping {
    int         disposition;
    const char *value;
};

struct MP4TrackKindMapping {
    const char   *scheme_uri;
    const struct  MP4TrackKindValueMapping *value_maps;
};

extern const struct MP4TrackKindMapping ff_mov_track_kind_table[];

#endif /* AVFORMAT_ISOM_H */

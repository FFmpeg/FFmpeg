/*
 * copyright (c) 2001 Fabrice Bellard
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

#ifndef AVFORMAT_DEMUX_H
#define AVFORMAT_DEMUX_H

#include <stdint.h>
#include "libavutil/rational.h"
#include "libavcodec/packet.h"
#include "avformat.h"

struct AVDeviceInfoList;

/**
 * For an FFInputFormat with this flag set read_close() needs to be called
 * by the caller upon read_header() failure.
 */
#define FF_INFMT_FLAG_INIT_CLEANUP                             (1 << 0)

/*
 * Prefer the codec framerate for avg_frame_rate computation.
 */
#define FF_INFMT_FLAG_PREFER_CODEC_FRAMERATE                   (1 << 1)

/**
 * Automatically parse ID3v2 metadata
 */
#define FF_INFMT_FLAG_ID3V2_AUTO                               (1 << 2)

/**
 * The demuxer implements FFInputFormat.read_flush. The field must not be
 * accessed without this flag, as the FFInputFormats of an older libavdevice
 * end before it.
 */
#define FF_INFMT_FLAG_READ_FLUSH                               (1 << 3)

/**
 * Input format stream state
 * The stream states to be used for FFInputFormat::read_set_state
 */
enum FFInputFormatStreamState {
     FF_INFMT_STATE_PLAY,
     FF_INFMT_STATE_PAUSE,
 };

/**
 * Command handling options
 * Different options influencing the behaviour of
 * the FFInputFormat::handle_command callback.
 */
enum FFInputFormatCommandOption {
    FF_INFMT_COMMAND_SUBMIT,
    FF_INFMT_COMMAND_GET_REPLY,
};

typedef struct FFInputFormat {
    /**
     * The public AVInputFormat. See avformat.h for it.
     */
    AVInputFormat p;

    /**
     * Raw demuxers store their codec ID here.
     */
    enum AVCodecID raw_codec_id;

    /**
     * Size of private data so that it can be allocated in the wrapper.
     */
    int priv_data_size;

    /**
     * Internal flags. See FF_INFMT_FLAG_* above and FF_FMT_FLAG_* in internal.h.
     */
    int flags_internal;

    /**
     * Tell if a given file has a chance of being parsed as this format.
     * The buffer provided is guaranteed to be AVPROBE_PADDING_SIZE bytes
     * big so you do not have to check for that unless you need more.
     *
     * If the final score is not yet resolvable, the special return value
     * AVERROR(EAGAIN) can be used to signal to the caller that probing must
     * be tried again with more bytes.
     *
     * This is distinct from AVPROBE_SCORE_RETRY, which means "possibly mine,
     * but if another format is more confident, let it have the file", whereas
     * AVERROR(EAGAIN) means "possibly mine, don't let another format claim
     * it until I've seen enough data to make a decision".
     */
    int (*read_probe)(const AVProbeData *);

    /**
     * Read the format header and initialize the AVFormatContext
     * structure. Return 0 if OK. 'avformat_new_stream' should be
     * called to create new streams.
     */
    int (*read_header)(struct AVFormatContext *);

    /**
     * Read one packet and put it in 'pkt'. pts and flags are also
     * set. 'avformat_new_stream' can be called only if the flag
     * AVFMTCTX_NOHEADER is used and only in the calling thread (not in a
     * background thread).
     * @return 0 on success, < 0 on error.
     *         Upon returning an error, pkt must be unreferenced by the caller.
     */
    int (*read_packet)(struct AVFormatContext *, AVPacket *pkt);

    /**
     * Close the stream. The AVFormatContext and AVStreams are not
     * freed by this function
     */
    int (*read_close)(struct AVFormatContext *);

    /**
     * Seek to a given timestamp relative to the frames in
     * stream component stream_index.
     * @param stream_index Must not be -1.
     * @param flags Selects which direction should be preferred if no exact
     *              match is available.
     * @return >= 0 on success (but not necessarily the new offset)
     */
    int (*read_seek)(struct AVFormatContext *,
                     int stream_index, int64_t timestamp, int flags);

    /**
     * Get the next timestamp in stream[stream_index].time_base units.
     * @return the timestamp or AV_NOPTS_VALUE if an error occurred
     */
    int64_t (*read_timestamp)(struct AVFormatContext *s, int stream_index,
                              int64_t *pos, int64_t pos_limit);

    /**
     * Change the stream state - only meaningful if using a network-based format
     * (RTSP).
     */
    int (*read_set_state)(struct AVFormatContext *,
                          enum FFInputFormatStreamState state);

    /**
     * Handle demuxer commands
     * This callback is used to either send a command to a demuxer
     * (FF_INFMT_COMMAND_SUBMIT), or to retrieve the reply for
     * a previously sent command (FF_INFMT_COMMAND_GET_REPLY).
     *
     * Demuxers implementing this must return AVERROR(ENOTSUP)
     * if the provided \p id is not handled by the demuxer.
     * Demuxers should return AVERROR(EAGAIN) if they can handle
     * a specific command but are not able to at the moment.
     * When a reply is requested that is not available yet, the
     * demuxer should also return AVERROR(EAGAIN).
     *
     * Depending on \p opt, the \p data will be either a pointer
     * to the command payload structure for the specified ID, or
     * a pointer to the buffer for the command reply for the
     * specified ID.
     *
     * When a command is submitted, before a previous reply
     * was requested from the demuxer, the demuxer should discard
     * the old reply.
     *
     * @see avformat_send_command()
     * @see avformat_receive_command_reply()
     */
    int (*handle_command)(struct AVFormatContext *,
                          enum FFInputFormatCommandOption opt,
                          enum AVFormatCommandID id, void *data);

    /**
     * Seek to timestamp ts.
     * Seeking will be done so that the point from which all active streams
     * can be presented successfully will be closest to ts and within min/max_ts.
     * Active streams are all streams that have AVStream.discard < AVDISCARD_ALL.
     */
    int (*read_seek2)(struct AVFormatContext *s, int stream_index, int64_t min_ts, int64_t ts, int64_t max_ts, int flags);

    /**
     * Returns device list with it properties.
     * @see avdevice_list_devices() for more details.
     */
    int (*get_device_list)(struct AVFormatContext *s, struct AVDeviceInfoList *device_list);

    /**
     * Discard the demuxer's private read state, as after a discontinuity in
     * the byte stream. Called by avformat_flush() after ff_read_frame_flush(),
     * with s->pb at the position to continue reading from, which may be the
     * position where the last read stopped; a demuxer can then keep its state.
     * It should not read from s->pb; a demuxer that has to resynchronize
     * should do so in the next read_packet() call. Only called if
     * FF_INFMT_FLAG_READ_FLUSH is set.
     *
     * @return >= 0 on success, a negative AVERROR code on failure
     */
    int (*read_flush)(struct AVFormatContext *s);

    /**
     * Update the trims of packets read while probing, after the decoder
     * changed the stream's sample rate from from_rate.
     *
     * @return >= 0 on success, a negative AVERROR code on failure
     */
    int (*rescale_probed_trims)(struct AVFormatContext *s, struct AVStream *st, int from_rate);
} FFInputFormat;

static inline const FFInputFormat *ffifmt(const AVInputFormat *fmt)
{
    return (const FFInputFormat*)fmt;
}

#define MAX_STD_TIMEBASES (30*12+30+3+6)
typedef struct FFStreamInfo {
    int64_t last_dts;
    int64_t duration_gcd;
    int duration_count;
    int64_t rfps_duration_sum;
    double (*duration_error)[2][MAX_STD_TIMEBASES];
    int64_t codec_info_duration; /**< Duration used for the probing budget. */
    int64_t fps_duration;        /**< Duration of non-corrupt FPS samples. */
    int64_t codec_info_duration_fields;
    int frame_delay_evidence;

    /**
     * 0  -> decoder has not been searched for yet.
     * >0 -> decoder found
     * <0 -> decoder with codec_id == -found_decoder has not been found
     */
    int found_decoder;

    int64_t last_duration;

    /**
     * Those are used for average framerate estimation.
     */
    int64_t fps_first_dts;
    int     fps_first_dts_idx;
    int64_t fps_last_dts;
    int     fps_last_dts_idx;
} FFStreamInfo;

/**
 * Returned by demuxers to indicate that data was consumed but discarded
 * (ignored streams or junk data). The framework will re-call the demuxer.
 */
#define FFERROR_REDO FFERRTAG('R','E','D','O')

/**
 * Read a transport packet from a media file.
 *
 * @param s media file handle
 * @param pkt is filled
 * @return 0 if OK, AVERROR_xxx on error
 */
int ff_read_packet(AVFormatContext *s, AVPacket *pkt);

void ff_read_frame_flush(AVFormatContext *s);

/**
 * Reset the read state of one stream as ff_read_frame_flush() does for all
 * of them, without flushing the packet queue.
 */
void ff_read_frame_flush_stream(AVFormatContext *s, AVStream *st);

/**
 * Perform a binary search using av_index_search_timestamp() and
 * FFInputFormat.read_timestamp().
 *
 * @param target_ts target timestamp in the time base of the given stream
 * @param stream_index stream number
 */
int ff_seek_frame_binary(AVFormatContext *s, int stream_index,
                         int64_t target_ts, int flags);

/**
 * Update cur_dts of all streams based on the given timestamp and AVStream.
 *
 * Stream ref_st unchanged, others set cur_dts in their native time base.
 * Only needed for timestamp wrapping or if (dts not set and pts!=dts).
 * @param timestamp new dts expressed in time_base of param ref_st
 * @param ref_st reference stream giving time_base of param timestamp
 */
void avpriv_update_cur_dts(AVFormatContext *s, AVStream *ref_st, int64_t timestamp);

int ff_find_last_ts(AVFormatContext *s, int stream_index, int64_t *ts, int64_t *pos,
                    int64_t (*read_timestamp)(struct AVFormatContext *, int , int64_t *, int64_t ));

/**
 * Perform a binary search using read_timestamp().
 *
 * @param target_ts target timestamp in the time base of the given stream
 * @param stream_index stream number
 */
int64_t ff_gen_search(AVFormatContext *s, int stream_index,
                      int64_t target_ts, int64_t pos_min,
                      int64_t pos_max, int64_t pos_limit,
                      int64_t ts_min, int64_t ts_max,
                      int flags, int64_t *ts_ret,
                      int64_t (*read_timestamp)(struct AVFormatContext *, int , int64_t *, int64_t ));

/**
 * Internal version of av_index_search_timestamp
 */
int ff_index_search_timestamp(const AVIndexEntry *entries, int nb_entries,
                              int64_t wanted_timestamp, int flags);

/**
 * Internal version of av_add_index_entry
 */
int ff_add_index_entry(AVIndexEntry **index_entries,
                       int *nb_index_entries,
                       unsigned int *index_entries_allocated_size,
                       int64_t pos, int64_t timestamp, int size, int distance, int flags);

void ff_configure_buffers_for_index(AVFormatContext *s, int64_t time_tolerance);

/**
 * Ensure the index uses less memory than the maximum specified in
 * AVFormatContext.max_index_size by discarding entries if it grows
 * too large.
 */
void ff_reduce_index(AVFormatContext *s, int stream_index);

/**
 * add frame for rfps calculation.
 *
 * @param dts timestamp of the i-th frame
 * @return 0 if OK, AVERROR_xxx on error
 */
int ff_rfps_add_frame(AVFormatContext *ic, AVStream *st, int64_t dts);

void ff_rfps_calculate(AVFormatContext *ic);

/**
 * Rescales a timestamp and the endpoints of an interval to which the temstamp
 * belongs, from a timebase `tb_in` to a timebase `tb_out`.
 *
 * The upper (lower) bound of the output interval is rounded up (down) such that
 * the output interval always falls within the input interval. The timestamp is
 * rounded to the nearest integer and halfway cases away from zero, then
 * clamped to the output interval.
 *
 * Useful to simplify the rescaling of the arguments of FFInputFormat::read_seek2()
 *
 * @param[in] tb_in      Timebase of the input `min_ts`, `ts` and `max_ts`
 * @param[in] tb_out     Timebase of the output `min_ts`, `ts` and `max_ts`
 * @param[in,out] min_ts Lower bound of the interval
 * @param[in,out] ts     Timestamp
 * @param[in,out] max_ts Upper bound of the interval
 */
void ff_rescale_interval(AVRational tb_in, AVRational tb_out,
                         int64_t *min_ts, int64_t *ts, int64_t *max_ts);

void avpriv_stream_set_need_parsing(AVStream *st, enum AVStreamParseType type);

/**
 * Add a new chapter.
 *
 * @param s media file handle
 * @param id unique ID for this chapter
 * @param start chapter start time in time_base units
 * @param end chapter end time in time_base units
 * @param title chapter title
 *
 * @return AVChapter or NULL on error
 */
AVChapter *avpriv_new_chapter(AVFormatContext *s, int64_t id, AVRational time_base,
                              int64_t start, int64_t end, const char *title);

/**
 * Add an attached pic to an AVStream.
 *
 * @param st   if set, the stream to add the attached pic to;
 *             if unset, a new stream will be added to s.
 * @param pb   AVIOContext to read data from if buf is unset.
 * @param buf  if set, it contains the data and size information to be used
 *             for the attached pic; if unset, data is read from pb.
 * @param size the size of the data to read if buf is unset.
 *
 * @return 0 on success, < 0 on error. On error, this function removes
 *         the stream it has added (if any).
 */
int ff_add_attached_pic(AVFormatContext *s, AVStream *st, AVIOContext *pb,
                        AVBufferRef **buf, int size);

/**
 * Add side data to a packet for changing parameters to the given values.
 * Parameters set to 0 aren't included in the change.
 */
int ff_add_param_change(AVPacket *pkt, int32_t channels,
                        uint64_t channel_layout, int32_t sample_rate,
                        int32_t width, int32_t height);

/**
 * Generate standard extradata for AVC-Intra based on width/height and field
 * order.
 */
int ff_generate_avci_extradata(AVStream *st);

/**
 * Allocate extradata with additional AV_INPUT_BUFFER_PADDING_SIZE at end
 * which is always set to 0 and fill it from pb.
 *
 * @param size size of extradata
 * @return >= 0 if OK, AVERROR_xxx on error
 */
int ff_get_extradata(void *logctx, AVCodecParameters *par, AVIOContext *pb, int size);

/**
 * Find stream index based on format-specific stream ID
 * @return stream index, or < 0 on error
 */
int ff_find_stream_index(const AVFormatContext *s, int id);

/**
 * Parse the gapless playback information Apple encoders store in an iTunSMPB
 * tag. The tag is a list of hexadecimal fields; the ones of interest are
 *
 *   <reserved> <priming> <remainder> <valid samples>
 *
 * The encoded frames hold the three sample counts back to back, the priming
 * and remainder samples being encoder artifacts. The counts are returned as
 * the tag stores them: a caller whose decoder adds a delay of its own, as the
 * MP3 one does, shifts the valid samples later by that delay, adding it to
 * the priming and subtracting it from the remainder.
 *
 * The counts are returned small enough to be added and rescaled without
 * overflowing.
 *
 * @param value     tag contents
 * @param priming   samples the encoder added at the start of the stream
 * @param remainder samples the encoder added at the end of the stream
 * @param samples   number of valid samples between the two
 * @return >= 0 if OK, AVERROR_INVALIDDATA if the tag could not be parsed or
 *         holds counts too large to be sample counts
 */
int ff_itunes_parse_smpb(const char *value, int64_t *priming,
                         int64_t *remainder, int64_t *samples);

int ff_buffer_packet(AVFormatContext *s, AVPacket *pkt);

/**
 * Apply the end trim of the stream to a packet whose decoded length the
 * demuxer read from its payload, for a codec without a fixed frame size.
 * The packet keeps its container duration, which a trimmed last packet
 * shortens below its decoded length.
 *
 * @param samples decoded length of the packet, in samples at the stream
 *                sample rate
 * @return 0 or AVERROR(ENOMEM)
 */
int ff_end_trim_packet(AVStream *st, AVPacket *pkt, int64_t samples);

#endif /* AVFORMAT_DEMUX_H */

FATE_OGG_FLAC += fate-ogg-flac-chained-meta
fate-ogg-flac-chained-meta: REF = $(SRC_PATH)/tests/ref/fate/ogg-flac-chained-meta.txt
fate-ogg-flac-chained-meta: CMD = run $(APITESTSDIR)/api-dump-stream-meta-test$(EXESUF) $(TARGET_SAMPLES)/ogg-flac/chained-meta.ogg

FATE_OGG_COPY_FLAC-$(call PARSERDEMDEC, FLAC, OGG, FLAC, OGG_MUXER) += fate-ogg-flac-copy-chained-meta
fate-ogg-flac-copy-chained-meta: $(APITESTSDIR)/api-dump-stream-meta-test$(EXESUF)
fate-ogg-flac-copy-chained-meta: REF = $(SRC_PATH)/tests/ref/fate/ogg-flac-chained-meta.txt
fate-ogg-flac-copy-chained-meta: CMD = run_with_temp "$(FFMPEG) -nostdin -hide_banner -loglevel quiet -i $(TARGET_SAMPLES)/ogg-flac/chained-meta.ogg -c copy -f ogg -y" "$(APITESTSDIR)/api-dump-stream-meta-test$(EXESUF)" ogg

# The pages of a bitexact remux, whose serial numbers the muxer chooses or
# takes from an explicit offset.
OGG_FLAC_SERIAL_MUX = "$(FFMPEG) -nostdin -hide_banner -loglevel quiet \
    -i $(TARGET_SAMPLES)/ogg-flac/chained-meta.ogg -c copy -fflags +bitexact"

FATE_OGG_COPY_FLAC-$(call PARSERDEMDEC, FLAC, OGG, FLAC, OGG_MUXER) += fate-ogg-flac-serial-default
fate-ogg-flac-serial-default: libavformat/tests/ogg_pages$(EXESUF)
fate-ogg-flac-serial-default: CMD = run_with_temp $(OGG_FLAC_SERIAL_MUX)" -f ogg -y" \
    "libavformat/tests/ogg_pages$(EXESUF)" ogg

FATE_OGG_COPY_FLAC-$(call PARSERDEMDEC, FLAC, OGG, FLAC, OGG_MUXER) += fate-ogg-flac-serial-offset
fate-ogg-flac-serial-offset: libavformat/tests/ogg_pages$(EXESUF)
fate-ogg-flac-serial-offset: CMD = run_with_temp $(OGG_FLAC_SERIAL_MUX)" -serial_offset 67574 -f ogg -y" \
    "libavformat/tests/ogg_pages$(EXESUF)" ogg

# Two links of tones piped as one chained stream, the second encoded with
# options $(2) that the first, encoded with $(1), does not share.
OGG_FLAC_CHAIN = { ffmpeg -auto_conversion_filters -f lavfi -i sine=frequency=440:duration=0.5 \
                     -c:a flac $(1) -flags +bitexact -fflags +bitexact -f ogg - && \
                   ffmpeg -auto_conversion_filters -f lavfi -i sine=frequency=660:duration=0.5 \
                     -c:a flac $(2) -flags +bitexact -fflags +bitexact -serial_offset 1 -f ogg -; } |

OGG_FLAC_CHAINED_BLOCKSIZE = $(call OGG_FLAC_CHAIN,-frame_size 1024,-frame_size 4096) framecrc -i -
OGG_FLAC_CHAINED_BPS = $(call OGG_FLAC_CHAIN,,-sample_fmt s32 -bits_per_raw_sample 24) \
    framecrc -auto_conversion_filters -i - -c:a pcm_s32le

# Each frame-threaded variant expects the output of its single-threaded test.
FATE_OGG_FLAC_CHAIN-$(call TRANSCODE, FLAC, OGG, LAVFI_INDEV SINE_FILTER FLAC_PARSER FD_PROTOCOL PCM_S16LE_DECODER) += fate-ogg-flac-chained-blocksize fate-ogg-flac-chained-blocksize-frame-threads
fate-ogg-flac-chained-blocksize: CMD = $(OGG_FLAC_CHAINED_BLOCKSIZE)
fate-ogg-flac-chained-blocksize-frame-threads: CMD = $(OGG_FLAC_CHAINED_BLOCKSIZE)
fate-ogg-flac-chained-blocksize-frame-threads: REF = $(SRC_PATH)/tests/ref/fate/ogg-flac-chained-blocksize
fate-ogg-flac-chained-blocksize-frame-threads: THREADS = 2
fate-ogg-flac-chained-blocksize-frame-threads: THREAD_TYPE = frame

FATE_OGG_FLAC_CHAIN-$(call TRANSCODE, FLAC, OGG, LAVFI_INDEV SINE_FILTER FLAC_PARSER ARESAMPLE_FILTER PCM_S32LE_ENCODER FD_PROTOCOL PCM_S16LE_DECODER) += fate-ogg-flac-chained-bps fate-ogg-flac-chained-bps-frame-threads
fate-ogg-flac-chained-bps: CMD = $(OGG_FLAC_CHAINED_BPS)
fate-ogg-flac-chained-bps-frame-threads: CMD = $(OGG_FLAC_CHAINED_BPS)
fate-ogg-flac-chained-bps-frame-threads: REF = $(SRC_PATH)/tests/ref/fate/ogg-flac-chained-bps
fate-ogg-flac-chained-bps-frame-threads: THREADS = 2
fate-ogg-flac-chained-bps-frame-threads: THREAD_TYPE = frame

# A packet spanning pages next to a sparse stream whose page ends later:
# the pages of each logical stream keep their packet order.
OGG_FLAC_PAGE_ORDER = tests/data/fate/ogg-flac-page-order.ogg
FATE_OGG_FLAC_CHAIN-$(call ENCMUX, FLAC, OGG, LAVFI_INDEV ANOISESRC_FILTER SINE_FILTER AFORMAT_FILTER ARESAMPLE_FILTER PCM_S16LE_DECODER FILE_PROTOCOL) += fate-ogg-flac-page-order
fate-ogg-flac-page-order: libavformat/tests/ogg_pages$(EXESUF)
fate-ogg-flac-page-order: CMD = \
    ffmpeg -f lavfi -i anoisesrc=r=48000:seed=1,aformat=s16:channel_layouts=7.1 -f lavfi -i sine=r=8000 \
           -t 2 -map 0 -map 1 -c flac -frame_size:0 32768 -frame_size:1 16384 \
           -flags +bitexact -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_FLAC_PAGE_ORDER) && \
    run libavformat/tests/ogg_pages$(EXESUF) $(TARGET_PATH)/$(OGG_FLAC_PAGE_ORDER)
fate-ogg-flac-page-order: CLEANFILES = $(OGG_FLAC_PAGE_ORDER)

# A seek to the first frame on the second of three audio pages.
FATE_OGG_FLAC_SEEK-$(call FILTERDEMDECENCMUX, ANULLSRC ARESAMPLE, OGG, FLAC PCM_U8, FLAC, OGG, LAVFI_INDEV FLAC_PARSER) += fate-ogg-flac-seek-second-page
fate-ogg-flac-seek-second-page: libavformat/tests/seek$(EXESUF)
fate-ogg-flac-seek-second-page: CMD = seek_output ogg "-f lavfi -i anullsrc=r=48000:cl=stereo:d=0.6 -auto_conversion_filters -c:a flac -frame_size 1024 -flags +bitexact -page_duration 200000" \
    -readfirst 32 -stream_id 0 -seekmin 10240 -seekforw 10240 -seekmax 10240 -frames 1 -duration 0

# A nonzero granule origin puts frame numbers and Ogg timestamps on different timelines.
FATE_OGG_FLAC_SEEK-$(call FILTERDEMDECENCMUX, ANULLSRC ARESAMPLE, OGG, FLAC PCM_U8, FLAC, OGG, LAVFI_INDEV FLAC_PARSER) += fate-ogg-flac-seek-shifted-page
fate-ogg-flac-seek-shifted-page: libavformat/tests/seek$(EXESUF)
fate-ogg-flac-seek-shifted-page: CMD = seek_output ogg "-itsoffset 1 -f lavfi -i anullsrc=r=48000:cl=stereo:d=0.6 -copyts -auto_conversion_filters -c:a flac -frame_size 1024 -flags +bitexact -page_duration 200000" \
    -readfirst 32 -stream_id 0 -seekmin 58240 -seekforw 58240 -seekmax 58240 -frames 1 -duration 0

# Probing without a FLAC decoder or parser still reads the sample rate and
# channel layout from STREAMINFO and stops after the first packet.
FATE_OGG_FLAC_CHAIN-$(call ALLYES, LAVFI_INDEV ANULLSRC_FILTER ARESAMPLE_FILTER PCM_U8_DECODER FLAC_ENCODER OGG_MUXER OGG_DEMUXER NULL_MUXER FD_PROTOCOL) += fate-ogg-flac-no-decoder
fate-ogg-flac-no-decoder: CMD = \
    ffmpeg -loglevel error -f lavfi -i anullsrc=r=44100:cl=quad:d=0.5 -auto_conversion_filters \
           -c:a flac -sample_fmt s32 -bits_per_raw_sample 24 -frame_size 1024 \
           -flags +bitexact -fflags +bitexact -f ogg fd: | \
    ffmpeg -loglevel debug -fflags +noparse+nofillin -max_ts_probe 1 \
           -codec_whitelist rawvideo -guess_layout_max 0 -i - -map 0 -c copy -f null -
fate-ogg-flac-no-decoder: CMP = grep
fate-ogg-flac-no-decoder: REF = 0:0, 1, 1/44100: Audio: flac, 44100 Hz, quad

FATE_OGG_FLAC-$(call DEMDEC, OGG, FLAC, FLAC_PARSER) += $(FATE_OGG_FLAC)

FATE_SAMPLES_DUMP_STREAM_META += $(FATE_OGG_FLAC-yes)

FATE_EXTERN += $(FATE_OGG_FLAC-yes)

FATE_SAMPLES_FFMPEG += $(FATE_OGG_COPY_FLAC-yes)

FATE_FFMPEG += $(FATE_OGG_FLAC_CHAIN-yes) $(FATE_OGG_FLAC_SEEK-yes)

fate-ogg-flac: $(FATE_OGG_FLAC-yes) $(FATE_OGG_COPY_FLAC-yes) $(FATE_OGG_FLAC_CHAIN-yes) $(FATE_OGG_FLAC_SEEK-yes)

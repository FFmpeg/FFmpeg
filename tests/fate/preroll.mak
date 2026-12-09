# Codecs that need samples discarded: the priming at the start of a stream,
# and the pre-roll before the target of a seek.
#
# For each sample: the priming and pre-roll declared for the audio stream,
# the first packets read after a seek, and the timing of the decoded output
# after a seek, with and without the samples before the target. The output
# is silenced, as only its timing is compared and the decoders are not
# bit-exact across platforms. The match tests below compare two decodes made
# in the same run instead, which are equal on any platform once converged.

PREROLL_SEEK_TS = 0.53
PREROLL_OPT = -seek_flags preroll

# 1: test name, 2: demuxer, 3: decoder, 4: sample
define FATE_PREROLL_TEST
FATE_PREROLL_FFPROBE-$(call DEMDEC, $(2), $(3)) += fate-preroll-$(1)-declared fate-preroll-$(1)-landing
fate-preroll-$(1)-declared: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -select_streams a:0 -show_entries stream=codec_name,sample_rate,initial_padding,seek_preroll -print_format compact $(TARGET_SAMPLES)/$(4)
fate-preroll-$(1)-landing: CMD = run ffprobe$(PROGSSUF)$(EXESUF) $(PREROLL_OPT) -select_streams a:0 -read_intervals $(PREROLL_SEEK_TS)%+\#3 -show_entries packet=pts,dts,duration -print_format compact $(TARGET_SAMPLES)/$(4)
FATE_PREROLL_FFMPEG-$(call FRAMECRC, $(2), $(3), PCM_S16LE_ENCODER ARESAMPLE_FILTER VOLUME_FILTER) += fate-preroll-$(1)-decode
fate-preroll-$(1)-decode: CMD = framecrc $(PREROLL_OPT) -ss $(PREROLL_SEEK_TS) -t 0.15 -i $(TARGET_SAMPLES)/$(4) -map 0:a:0 -af volume=0,aresample -c:a pcm_s16le
FATE_PREROLL_FFMPEG-$(call FRAMECRC, $(2), $(3), PCM_S16LE_ENCODER ARESAMPLE_FILTER VOLUME_FILTER) += fate-preroll-$(1)-decode-noaccurate
fate-preroll-$(1)-decode-noaccurate: CMD = framecrc $(PREROLL_OPT) -noaccurate_seek -ss $(PREROLL_SEEK_TS) -t 0.15 -i $(TARGET_SAMPLES)/$(4) -map 0:a:0 -af volume=0,aresample -c:a pcm_s16le
endef

$(eval $(call FATE_PREROLL_TEST,aac-mov,MOV,AAC,gapless/102400samples_qt-lc-aac.m4a))
$(eval $(call FATE_PREROLL_TEST,aac-caf,CAF,AAC,caf/aac.caf))
$(eval $(call FATE_PREROLL_TEST,aac-adts,AAC,AAC,aac/id3v2.aac))
$(eval $(call FATE_PREROLL_TEST,aac-flv,FLV,AAC,h264/test-4867.flv))
$(eval $(call FATE_PREROLL_TEST,aac-mkv,MATROSKA,AAC,mkv/test7_cut.mkv))
$(eval $(call FATE_PREROLL_TEST,aac-he-adts,AAC,AAC,audiomatch/tones_afconvert_44100_stereo_aac_he.adts))
$(eval $(call FATE_PREROLL_TEST,aac-he-implicit-mov,MOV,AAC,aac/CT_DecoderCheck/sbr_i-ps_i.mp4))
$(eval $(call FATE_PREROLL_TEST,opus-ogg,OGG,OPUS,audiomatch/tones_opus_48000_stereo.opus))
$(eval $(call FATE_PREROLL_TEST,opus-mkv,MATROSKA,OPUS,mkv/codec_delay_opus.mkv))
$(eval $(call FATE_PREROLL_TEST,opus-caf,CAF,OPUS,caf/opus.caf))
$(eval $(call FATE_PREROLL_TEST,opus-mpegts,MPEGTS,OPUS,opus/test-8-7.1.opus-small.ts))
$(eval $(call FATE_PREROLL_TEST,mp3,MP3,MP3FLOAT,gapless/gapless.mp3))
$(eval $(call FATE_PREROLL_TEST,mp3-itunes,MP3,MP3FLOAT,gapless/gapless-itunes.mp3))

# Decoded output after a seek, compared with the same span decoded from the
# start of the stream: only the frames that match it exactly are printed. A
# decoder that converges to the exact output once its pre-roll is discarded
# prints every frame from the target on.
# 1: test name, 2: demuxer, 3: decoder, 4: decoder name, 5: sample
define FATE_PREROLL_MATCH_TEST
FATE_PREROLL_FFMPEG-$(call FRAMECRC, $(2), $(3), PCM_S16LE_ENCODER ARESAMPLE_FILTER AMIX_FILTER ASTATS_FILTER AMETADATA_FILTER ATRIM_FILTER ASETPTS_FILTER) += fate-preroll-$(1)-match
fate-preroll-$(1)-match: CMD = framecrc $(PREROLL_OPT) -ss $(PREROLL_SEEK_TS) -t 0.3 -c:a $(4) -i $(TARGET_SAMPLES)/$(5) -c:a $(4) -i $(TARGET_SAMPLES)/$(5) -filter_complex "[0:a:0]asetpts=PTS-STARTPTS[seek];[1:a:0]atrim=start=$(PREROLL_SEEK_TS):duration=0.3,asetpts=PTS-STARTPTS[full];[seek][full]amix=inputs=2:weights=1|-1:duration=shortest,astats=metadata=1:reset=1:measure_overall=Peak_level:measure_perchannel=none,ametadata=mode=select:key=lavfi.astats.Overall.Peak_level:value=-inf:function=expr:expr=eq(FRAMEVAL\,USERVAL),aresample" -c:a pcm_s16le
endef

$(eval $(call FATE_PREROLL_MATCH_TEST,mp3,MP3,MP3FLOAT,mp3float,gapless/gapless.mp3))
$(eval $(call FATE_PREROLL_MATCH_TEST,mp3-itunes,MP3,MP3FLOAT,mp3float,gapless/gapless-itunes.mp3))

# A seek that lands inside the priming, which here spans the first three
# packets: the rest of the priming, or the pre-roll if longer, is skipped.
FATE_PREROLL_FFMPEG-$(call FRAMECRC, CAF, AAC, PCM_S16LE_ENCODER ARESAMPLE_FILTER VOLUME_FILTER) += fate-preroll-aac-caf-decode-in-priming
fate-preroll-aac-caf-decode-in-priming: CMD = framecrc $(PREROLL_OPT) -noaccurate_seek -ss 0.01 -t 0.1 -i $(TARGET_SAMPLES)/caf/aac.caf -af volume=0,aresample -c:a pcm_s16le

# A forward seek, as ffplay does: the range starts before the target and is
# open at the end.
FATE_PREROLL_SEEK-$(call DEMDEC, MOV, AAC) += fate-preroll-aac-mov-seek-forward
fate-preroll-aac-mov-seek-forward: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/gapless/102400samples_qt-lc-aac.m4a -seekforw 530000 -seekmin 400000 -frames 2 -duration 3 $(PREROLL_OPT)

# A seek past the end lands on the last packet, which carries the padding
# to discard at the end of the stream.
FATE_PREROLL_FFPROBE-$(call DEMDEC, CAF, AAC) += fate-preroll-aac-caf-landing-end
fate-preroll-aac-caf-landing-end: CMD = run ffprobe$(PROGSSUF)$(EXESUF) $(PREROLL_OPT) -select_streams a:0 -read_intervals 5.45%+\#2 -show_entries packet=pts,duration:packet_side_data=skip_samples,discard_padding -print_format compact $(TARGET_SAMPLES)/caf/aac.caf
FATE_PREROLL_FFPROBE-$(call DEMDEC, MATROSKA, OPUS) += fate-preroll-opus-mkv-landing-end
fate-preroll-opus-mkv-landing-end: CMD = run ffprobe$(PROGSSUF)$(EXESUF) $(PREROLL_OPT) -select_streams a:0 -read_intervals 1.1%+\#2 -show_entries packet=pts,duration:packet_side_data=skip_samples,discard_padding -print_format compact $(TARGET_SAMPLES)/mkv/codec_delay_opus.mkv

# A seek on the video stream, just after a keyframe: the audio pre-roll
# still needs room.
FATE_PREROLL_SEEK-$(call DEMDEC, MOV, AAC H264) += fate-preroll-aac-mov-seek-video
fate-preroll-aac-mov-seek-video: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/h264/twofields_packet.mp4 -stream_id 0 -seekback 182000 -frames 4 -duration 3 $(PREROLL_OPT)

# A seek on the stream that starts later, close enough to its start that
# the seek targets it: the other stream is already past its own start.
FATE_PREROLL_SEEK-$(call ALLYES, MOV_DEMUXER MOV_MUXER AAC_DECODER FILE_PROTOCOL) += fate-preroll-aac-mov-seek-staggered
fate-preroll-aac-mov-seek-staggered: CMD = seek_staggered $(TARGET_SAMPLES)/gapless/102400samples_qt-lc-aac.m4a 1 -stream_id 1 -seekback 42500 -frames 4 -duration 3 $(PREROLL_OPT)

# A seek through the concat demuxer, which seeks in the file it reads.
FATE_PREROLL_SEEK-$(call ALLYES, CONCAT_DEMUXER MOV_DEMUXER AAC_DECODER FILE_PROTOCOL) += fate-preroll-aac-concat-seek
fate-preroll-aac-concat-seek: tests/data/samples/gapless/102400samples_qt-lc-aac.m4a
fate-preroll-aac-concat-seek: CMD = seek_concat $(SRC_PATH)/tests/preroll.ffconcat ../samples/gapless_102400samples_qt-lc-aac.m4a -seekback 530000 -frames 3 -duration 3 $(PREROLL_OPT)

# An inpoint on a video keyframe: the cut starts at that keyframe.
FATE_PREROLL_FFPROBE-$(call ALLYES, CONCAT_DEMUXER MATROSKA_DEMUXER H264_DECODER AAC_DECODER FILE_PROTOCOL PIPE_PROTOCOL) += fate-preroll-aac-concat-inpoint
fate-preroll-aac-concat-inpoint: CMD = printf "ffconcat version 1.0\nfile file:%s\ninpoint 3\n" $(TARGET_SAMPLES)/mkv/test7_cut.mkv | run ffprobe$(PROGSSUF)$(EXESUF) -protocol_whitelist pipe,file -safe 0 -auto_convert 0 -f concat -i pipe: -read_intervals %+\#4 -show_entries packet=stream_index,pts,flags:packet_side_data=skip_samples -print_format compact

# A seek close to the start of a stream whose start time is unknown.
FATE_PREROLL_SEEK-$(call DEMDEC, AAC, AAC) += fate-preroll-aac-adts-seek-start
fate-preroll-aac-adts-seek-start: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/aac/id3v2.aac -seekback 10000 -frames 2 -duration 3 $(PREROLL_OPT)

# A seek that the pre-roll moves to the start of an Ogg stream, with open
# bounds and with finite ones.
FATE_PREROLL_FFPROBE-$(call DEMDEC, OGG, OPUS) += fate-preroll-opus-ogg-landing-start
fate-preroll-opus-ogg-landing-start: CMD = run ffprobe$(PROGSSUF)$(EXESUF) $(PREROLL_OPT) -select_streams a:0 -read_intervals 0.05%+\#2 -show_entries packet=pts -print_format compact $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, OPUS) += fate-preroll-opus-ogg-landing-start-bounded
fate-preroll-opus-ogg-landing-start-bounded: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -seekforw 50000 -seekmin 0 -seekmax 55000 -frames 2 -duration 0 $(PREROLL_OPT)

# Seeks to the start of an Ogg stream whose pre-skip covers its first page,
# without and with the pre-roll.
PREROLL_OGG_PAGES = "-f lavfi -i anullsrc=r=48000:cl=stereo:d=0.1 -auto_conversion_filters -c:a opus -strict -2 -opus_delay 2.5 -page_duration 1 -flags +bitexact"
PREROLL_OGG_PAGES_DEPS = LAVFI_INDEV ANULLSRC_FILTER PCM_U8_DECODER ARESAMPLE_FILTER OPUS_ENCODER OGG_MUXER OGG_DEMUXER OPUS_DECODER FILE_PROTOCOL
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_PAGES_DEPS)) += fate-preroll-opus-ogg-seek-start-pages
fate-preroll-opus-ogg-seek-start-pages: CMD = seek_output ogg $(PREROLL_OGG_PAGES) -seekback 0 -frames 2 -duration 0
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_PAGES_DEPS)) += fate-preroll-opus-ogg-seek-start-pages-bounded
fate-preroll-opus-ogg-seek-start-pages-bounded: CMD = seek_output ogg $(PREROLL_OGG_PAGES) -seekforw 50000 -seekmin 0 -seekmax 55000 -frames 2 -duration 0 $(PREROLL_OPT)

# Bounded seeks on an Ogg stream with a page every second. The skip of the
# packet they land on gives where its output starts.
PREROLL_OGG_SECONDS = "-i $(TARGET_SAMPLES)/caf/opus.caf -c copy"
PREROLL_OGG_SECONDS_DEPS = CAF_DEMUXER OGG_MUXER OGG_DEMUXER OPUS_DECODER FILE_PROTOCOL

# The first packet of the first page is before the minimum, so the seek
# lands on the next page, without and with the pre-roll.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-before-noflag
fate-preroll-opus-ogg-seek-before-noflag: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 500000 -seekmin 0 -frames 1 -duration 0
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-before
fate-preroll-opus-ogg-seek-before: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 500000 -seekmin 0 -frames 1 -duration 0 $(PREROLL_OPT)

# The page before the target is inside the bounds and the next one is past
# the target.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-inside-noflag
fate-preroll-opus-ogg-seek-inside-noflag: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 1200000 -seekmin 900000 -seekmax 3000000 -frames 1 -duration 0

# The output of the page before the target starts within the bounds after
# the pre-roll, and the next page is past the upper bound.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-bounded
fate-preroll-opus-ogg-seek-bounded: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 1450000 -seekmin 900000 -seekmax 1650000 -frames 1 -duration 0 $(PREROLL_OPT)

# The output of the page before the target starts before the lower bound,
# and the one of the next page within the bounds.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-after
fate-preroll-opus-ogg-seek-after: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 2020000 -seekmin 1500000 -seekmax 2500000 -frames 1 -duration 0 $(PREROLL_OPT)

# The output of the first page starts before the lower bound, and the one of
# the next page after the pre-roll within the bounds, then past them.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-start-next
fate-preroll-opus-ogg-seek-start-next: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 50000 -seekmin 10000 -seekmax 2000000 -frames 1 -duration 0 $(PREROLL_OPT)
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-start-next-none
fate-preroll-opus-ogg-seek-start-next-none: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 50000 -seekmin 10000 -seekmax 900000 -frames 1 -duration 0 $(PREROLL_OPT)

# No page starts its output within the bounds, without and with the pre-roll.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-none-noflag
fate-preroll-opus-ogg-seek-none-noflag: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 1450000 -seekmin 1000000 -seekmax 1500000 -frames 1 -duration 0
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-none
fate-preroll-opus-ogg-seek-none: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 1900000 -seekmin 1100000 -seekmax 1900000 -frames 1 -duration 0 $(PREROLL_OPT)

# A generic index filled by reading packets leaves the landing unchanged.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-after-index
fate-preroll-opus-ogg-seek-after-index: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -readfirst 300 -seekforw 1050000 -seekmin 1020000 -seekmax 1100000 -frames 1 -duration 0 $(PREROLL_OPT)

# The page at the target outputs before the bounds, which are inside the
# stream, and a target past the end of the stream lands on the last page.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-end-inside
fate-preroll-opus-ogg-seek-end-inside: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 4500000 -seekmin 4200000 -seekmax 4800000 -frames 1 -duration 0
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-end-past
fate-preroll-opus-ogg-seek-end-past: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 7000000 -frames 1 -duration 0

# A byte seek on the default stream takes the offset in bytes.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-byte
fate-preroll-opus-ogg-seek-byte: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -seekforw 30000 -seekbyte 1 -frames 1 -duration 0

# A forward av_seek_frame() keeps the pre-roll look-back, with 20 ms pages.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-frame
fate-preroll-opus-ogg-seek-frame: CMD = seek_output ogg "-i $(TARGET_SAMPLES)/caf/opus.caf -c copy -page_duration 20000" -seekforw 1050000 -seekframe 1 -frames 1 -duration 0 $(PREROLL_OPT)

# A seek near the end of the first link of a chained file stays in it.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-chained
fate-preroll-opus-ogg-seek-chained: CMD = seek_chained_output $(PREROLL_OGG_SECONDS) -readfirst 1 -seekforw 4300000 -seekmin 0 -frames 1 -duration 0

PREROLL_OGG_DELAYED = "-stream_loop 2 -i $(TARGET_SAMPLES)/caf/opus.caf -itsoffset 1 -i $(TARGET_SAMPLES)/caf/opus.caf -map 0:a -map 1:a -c copy -page_duration 20000"

# Seek in the delayed, shorter Opus stream before avformat_find_stream_info().
# Its first and last pages are outside the open-time duration probes.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-unprobed
fate-preroll-opus-ogg-seek-unprobed: CMD = seek_output ogg $(PREROLL_OGG_DELAYED) -find_stream_info 0 -stream_id 1 -seekforw 96000 -seekmin 96000 -seekmax 144000 -frames 1 -duration 0 $(PREROLL_OPT)

# The first packet of a delayed stream is not the start of the link.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-delayed-start
fate-preroll-opus-ogg-seek-delayed-start: CMD = seek_output ogg $(PREROLL_OGG_DELAYED) -stream_id 1 -seekmin 47688 -seekforw 47688 -seekmax 47688 -frames 2 -duration 0

# Without stream-info probing, the earlier FLAC track has no public start time.
PREROLL_OGG_FLAC_OPUS = "-f lavfi -i anullsrc=r=48000:cl=stereo:d=15 -itsoffset 1 -i $(TARGET_SAMPLES)/caf/opus.caf -map 0:a -map 1:a -auto_conversion_filters -c:a:0 flac -frame_size:a:0 960 -flags:a:0 +bitexact -c:a:1 copy -page_duration 20000"
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS) LAVFI_INDEV ANULLSRC_FILTER ARESAMPLE_FILTER PCM_U8_DECODER FLAC_ENCODER FLAC_DECODER FLAC_PARSER) += fate-preroll-opus-ogg-seek-unprobed-delayed-start
fate-preroll-opus-ogg-seek-unprobed-delayed-start: CMD = seek_output ogg $(PREROLL_OGG_FLAC_OPUS) -find_stream_info 0 -stream_id 1 -seekmin 47688 -seekforw 47688 -seekmax 47688 -frames 1 -duration 0

# The only page of the stream outputs before the bounds.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-one-page
fate-preroll-opus-ogg-seek-one-page: CMD = seek_output ogg "-i $(TARGET_SAMPLES)/caf/opus.caf -c copy -t 0.1" -seekforw 50000 -seekmin 10000 -seekmax 90000 -frames 1 -duration 0 $(PREROLL_OPT)

# A bounded seek within the first concat segment.
FATE_PREROLL_SEEK-$(call ALLYES, CONCAT_DEMUXER $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-concat-seek-bounded
fate-preroll-opus-ogg-concat-seek-bounded: CMD = seek_concat_output $(PREROLL_OGG_SECONDS) -seekforw 1140000 -seekmin 1050000 -seekmax 1141000 -frames 1 -duration 0 $(PREROLL_OPT)

# The pre-roll of a target at the start of the second segment lands on
# the last page of the first one.
FATE_PREROLL_SEEK-$(call ALLYES, CONCAT_DEMUXER $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-concat-seek-boundary
fate-preroll-opus-ogg-concat-seek-boundary: CMD = seek_concat_output $(PREROLL_OGG_SECONDS) -seekforw 5000000 -seekmin 4999000 -seekmax 5030000 -frames 1 -duration 0 $(PREROLL_OPT)

# No Theora keyframe is within the bounds, then one is.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, THEORA) += fate-preroll-theora-ogg-seek-keyframe
fate-preroll-theora-ogg-seek-keyframe: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg/bear.ogv -seekforw 500000 -seekmin 460000 -seekmax 540000 -frames 1 -duration 0
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, THEORA) += fate-preroll-theora-ogg-seek-keyframe-bounded
fate-preroll-theora-ogg-seek-keyframe-bounded: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg/bear.ogv -seekforw 500000 -seekmin 400000 -seekmax 540000 -frames 1 -duration 0

# Neither endpoint of this microsecond window is an exact Theora tick.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, THEORA) += fate-theora-ogg-seek-between-ticks
fate-theora-ogg-seek-between-ticks: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg/bear.ogv -seekmin 500501 -seekforw 500501 -seekmax 500501 -seek_flags any -frames 1 -duration 0

# The output of the page before the target starts after the upper bound: the
# Vorbis decoder outputs nothing for the first packet of that page.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, VORBIS) += fate-preroll-vorbis-ogg-seek-primer
fate-preroll-vorbis-ogg-seek-primer: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg-vorbis/tos.ogg -seekforw 1012500 -seekmin 0 -seekmax 1012500 -frames 1 -duration 0 $(PREROLL_OPT)

# The target page starts with the tail of a packet from the previous page.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, VORBIS) += fate-preroll-vorbis-ogg-seek-continued
fate-preroll-vorbis-ogg-seek-continued: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/vorbis/1.0-test_small.ogg -stream_id 0 -seekmin 24896 -seekforw 24896 -seekmax 24896 -frames 1 -duration 0

# The first packet of the target page is a short block after a long one: its
# duration depends on the page before.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, VORBIS) += fate-preroll-vorbis-ogg-seek-short-block
fate-preroll-vorbis-ogg-seek-short-block: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/vorbis/1.0-test_small.ogg -stream_id 0 -seekmin 70592 -seekforw 70592 -seekmax 70592 -frames 2 -duration 0

# A seek to the start of a stream whose first pages precede its first sample.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, VORBIS THEORA) += fate-preroll-vorbis-ogg-seek-start
fate-preroll-vorbis-ogg-seek-start: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg/bear.ogv -stream_id 1 -readfirst 1000 -seekmin 0 -seekforw 0 -seekmax 0 -frames 3 -duration 0

# The page after the target is timed 448 samples early when read on its own.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, VORBIS THEORA) += fate-preroll-vorbis-ogg-seek-reconstruct
fate-preroll-vorbis-ogg-seek-reconstruct: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg/bear.ogv -stream_id 1 -readfirst 1000 -seekmin 4352 -seekforw 4352 -seekmax 4352 -frames 2 -duration 0

# A byte seek to a page that starts with a short block.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, VORBIS) += fate-preroll-vorbis-ogg-seek-byte
fate-preroll-vorbis-ogg-seek-byte: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/vorbis/6.ogg -seekframe 1 -seekbyte 1 -seekforw 16018 -frames 2 -duration 0

$(FATE_PREROLL_SEEK-yes): libavformat/tests/seek$(EXESUF)

FATE_SAMPLES_FFPROBE += $(FATE_PREROLL_FFPROBE-yes)
FATE_SAMPLES_AVCONV  += $(FATE_PREROLL_SEEK-yes)
FATE_SAMPLES_FFMPEG  += $(FATE_PREROLL_FFMPEG-yes)

fate-preroll: $(FATE_PREROLL_FFPROBE-yes) $(FATE_PREROLL_FFMPEG-yes) $(FATE_PREROLL_SEEK-yes)

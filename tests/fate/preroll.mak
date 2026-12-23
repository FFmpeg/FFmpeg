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

# The pre-roll declared for DTS and the packets after a seek.
FATE_PREROLL_FFPROBE-$(call DEMDEC, DTS, DCA) += fate-preroll-dts-landing
fate-preroll-dts-landing: CMD = run ffprobe$(PROGSSUF)$(EXESUF) $(PREROLL_OPT) -select_streams a:0 -read_intervals $(PREROLL_SEEK_TS)%+\#3 -show_entries packet=pts,dts,duration:stream=codec_name,sample_rate,initial_padding,seek_preroll -print_format compact $(TARGET_SAMPLES)/dts/dts_es.dts

# Decoded output after a seek, compared with the same span decoded from the
# start of the stream: only the frames that match it exactly are printed. A
# decoder that converges to the exact output once its pre-roll is discarded
# prints every frame from the target on.
# 1: test name, 2: demuxer, 3: decoder, 4: decoder name, 5: sample,
# 6: seek target (optional), 7: decoder options (optional)
define FATE_PREROLL_MATCH_TEST
FATE_PREROLL_FFMPEG-$(call FRAMECRC, $(2), $(3), PCM_S16LE_ENCODER ARESAMPLE_FILTER AMIX_FILTER ASTATS_FILTER AMETADATA_FILTER ATRIM_FILTER ASETPTS_FILTER) += fate-preroll-$(1)-match
fate-preroll-$(1)-match: CMD = framecrc $(PREROLL_OPT) -ss $(or $(6),$(PREROLL_SEEK_TS)) -t 0.3 -c:a $(4) $(7) -i $(TARGET_SAMPLES)/$(5) -c:a $(4) $(7) -i $(TARGET_SAMPLES)/$(5) -filter_complex "[0:a:0]asetpts=PTS-STARTPTS[seek];[1:a:0]atrim=start=$(or $(6),$(PREROLL_SEEK_TS)):duration=0.3,asetpts=PTS-STARTPTS[full];[seek][full]amix=inputs=2:weights=1|-1:duration=shortest,astats=metadata=1:reset=1:measure_overall=Peak_level:measure_perchannel=none,ametadata=mode=select:key=lavfi.astats.Overall.Peak_level:value=-inf:function=expr:expr=eq(FRAMEVAL\,USERVAL),aresample" -c:a pcm_s16le
endef

$(eval $(call FATE_PREROLL_MATCH_TEST,mp3,MP3,MP3FLOAT,mp3float,gapless/gapless.mp3))
$(eval $(call FATE_PREROLL_MATCH_TEST,mp3-itunes,MP3,MP3FLOAT,mp3float,gapless/gapless-itunes.mp3))

# Seed dither from the input frame so that the overlap is tested independently.
$(eval $(call FATE_PREROLL_MATCH_TEST,eac3,EAC3,EAC3,eac3,eac3/the_great_wall_7.1.eac3,2.017,-cons_noisegen 1))

# Decoders that only come close to a continuous decode after a seek: the
# frames printed are those within a peak difference of it, silenced so that
# the output does not depend on the platform. amix halves the difference.
# 1: test name, 2: demuxer, 3: decoder, 4: decoder name, 5: sample,
# 6: seek target, 7: peak level of the halved difference, in dB
define FATE_PREROLL_CLOSE_MATCH_TEST
FATE_PREROLL_FFMPEG-$(call FRAMECRC, $(2), $(3), PCM_S16LE_ENCODER ARESAMPLE_FILTER AMIX_FILTER ASTATS_FILTER AMETADATA_FILTER ATRIM_FILTER ASETPTS_FILTER VOLUME_FILTER) += fate-preroll-$(1)-match
fate-preroll-$(1)-match: CMD = framecrc $(PREROLL_OPT) -ss $(6) -t 0.3 -c:a $(4) -i $(TARGET_SAMPLES)/$(5) -c:a $(4) -i $(TARGET_SAMPLES)/$(5) -filter_complex "[0:a:0]asetpts=PTS-STARTPTS[seek];[1:a:0]atrim=start=$(6):duration=0.3,asetpts=PTS-STARTPTS[full];[seek][full]amix=inputs=2:weights=1|-1:duration=shortest,astats=metadata=1:reset=1:measure_overall=Peak_level:measure_perchannel=none,ametadata=mode=select:key=lavfi.astats.Overall.Peak_level:value=$(7):function=less,volume=0,aresample" -c:a pcm_s16le
endef

# DTS converges to within 1 LSB, -96.3296 dB.
$(eval $(call FATE_PREROLL_CLOSE_MATCH_TEST,dts,DTS,DCA,dca,dts/dts_es.dts,2.017,-96.32959))

# A pre-roll set in ffmpeg, shorter than the declared one, also requests it.
FATE_PREROLL_FFMPEG-$(call FRAMECRC, MP3, MP3FLOAT) += fate-preroll-mp3-set
fate-preroll-mp3-set: CMD = framecrc -copyts -seek_preroll:a 1152 -ss $(PREROLL_SEEK_TS) -i $(TARGET_SAMPLES)/gapless/gapless.mp3 -c copy -frames:a 2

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

# A seek on the video stream without the pre-roll flag, next to an MP3
# track: the pre-roll its decoder declares is for seeks with the flag.
FATE_PREROLL_SEEK-$(call ALLYES, MOV_DEMUXER MP3_DEMUXER MP4_MUXER H264_PARSER H264_DECODER MP3FLOAT_DECODER FILE_PROTOCOL) += fate-preroll-mp3-mov-seek-video-noflag
fate-preroll-mp3-mov-seek-video-noflag: CMD = seek_output mp4 "-i $(TARGET_SAMPLES)/h264/twofields_packet.mp4 -i $(TARGET_SAMPLES)/gapless/gapless.mp3 -map 0:v:0 -map 1:a:0 -c copy" -seekback 1200000 -frames 2 -duration 0

# The same seek next to a USAC track, with one of its few keyframes between
# the DTS and the PTS of the video key: the audio starts from it.
# 1: output options, 2: options of the audio input, 3: seek target
PREROLL_USAC_VIDEO = "-i $(TARGET_SAMPLES)/h264/twofields_packet.mp4 $(2) -stream_loop 4 -i $(TARGET_SAMPLES)/aac/usac/xhe_target_level.m4a -map 1:a:0 -map 0:v:0 -c copy $(1)" -seekback $(3) -frames 4 -duration 0
FATE_PREROLL_SEEK-$(call ALLYES, MOV_DEMUXER MP4_MUXER AAC_DECODER FILE_PROTOCOL) += fate-preroll-usac-mov-seek-video-noflag fate-preroll-usac-mov-seek-video-short
fate-preroll-usac-mov-seek-video-noflag: CMD = seek_output mp4 $(call PREROLL_USAC_VIDEO,,,1200000)
FATE_PREROLL_SEEK-$(call ALLYES, MOV_DEMUXER MP4_MUXER H264_PARSER H264_DECODER AAC_DECODER FILE_PROTOCOL) += fate-preroll-usac-mov-frag-seek-video-noflag
fate-preroll-usac-mov-frag-seek-video-noflag: CMD = seek_output mp4 $(call PREROLL_USAC_VIDEO,-movflags frag_keyframe,,1200000)
# With the flag, a keyframe too close to the target for the pre-roll is not
# used: discarding from there would drop samples past the target.
fate-preroll-usac-mov-seek-video-short: CMD = seek_output mp4 $(call PREROLL_USAC_VIDEO,,-itsoffset 0.06,1080000) $(PREROLL_OPT)

# A forward seek next to an AC-3 track, open at the end: it lands on a video
# packet, and the audio that follows starts less than a frame before the target.
FATE_PREROLL_SEEK-$(call ALLYES, MOV_DEMUXER AC3_DEMUXER MPEGTS_MUXER MPEGTS_DEMUXER H264_MP4TOANNEXB_BSF H264_PARSER H264_DECODER AC3_PARSER AC3_DECODER FILE_PROTOCOL) += fate-preroll-ac3-mpegts-seek-forward
fate-preroll-ac3-mpegts-seek-forward: CMD = seek_output mpegts "-i $(TARGET_SAMPLES)/h264/twofields_packet.mp4 -i $(TARGET_SAMPLES)/ac3/millers_crossing_4.0.ac3 -map 0:v:0 -map 1:a:0 -c copy" -seekforw 1633367 -seekmin 0 -frames 2 -duration 0 $(PREROLL_OPT)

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

# The first packet of the first page is before the minimum, but its output
# starts with the stream, inside the bounds, without and with the pre-roll.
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

# A seek between two pages, after 60 packets, and the packets read next.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-none-resume
fate-preroll-opus-ogg-seek-none-resume: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -readfirst 60 -seekforw 1450000 -seekmin 1000000 -seekmax 1500000 -frames 2 -duration 0

# A generic index filled by reading packets leaves the result unchanged.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-after-index
fate-preroll-opus-ogg-seek-after-index: CMD = seek_output ogg $(PREROLL_OGG_SECONDS) -readfirst 300 -seekforw 1050000 -seekmin 1020000 -seekmax 1100000 -frames 1 -duration 0 $(PREROLL_OPT)

# The page at the target outputs before the bounds, which are inside the
# stream, and a target past the end of the stream: both seeks fail.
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

# Once the second link is read, a seek keeps the pre-roll set by the caller.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-chained-set
fate-preroll-opus-ogg-seek-chained-set: CMD = seek_chained_output $(PREROLL_OGG_SECONDS) -seek_preroll 480 -readfirst 300 -seekforw 4300000 -seekmin 0 -frames 1 -duration 0 $(PREROLL_OPT)

PREROLL_OGG_DELAYED = "-stream_loop 2 -i $(TARGET_SAMPLES)/caf/opus.caf -itsoffset 1 -i $(TARGET_SAMPLES)/caf/opus.caf -map 0:a -map 1:a -c copy -page_duration 20000"

# Seek in the delayed, shorter Opus stream before avformat_find_stream_info().
# Its first and last pages are outside the open-time duration probes.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-unprobed
fate-preroll-opus-ogg-seek-unprobed: CMD = seek_output ogg $(PREROLL_OGG_DELAYED) -find_stream_info 0 -stream_id 1 -seekforw 96000 -seekmin 96000 -seekmax 144000 -frames 1 -duration 0 $(PREROLL_OPT)

# The first packet of a delayed stream is not the start of the link.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-delayed-start
fate-preroll-opus-ogg-seek-delayed-start: CMD = seek_output ogg $(PREROLL_OGG_DELAYED) -stream_id 1 -seekmin 47688 -seekforw 47688 -seekmax 47688 -frames 2 -duration 0

# The output of the first packet of a delayed stream starts at its start time.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-seek-delayed-start-time
fate-preroll-opus-ogg-seek-delayed-start-time: CMD = seek_output ogg $(PREROLL_OGG_DELAYED) -stream_id 1 -seekmin 48000 -seekforw 48000 -seekmax 48000 -frames 1 -duration 0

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

# The first segment has no landing within the bounds, so concat retries
# at the start of the second segment.
FATE_PREROLL_SEEK-$(call ALLYES, CONCAT_DEMUXER $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-concat-seek-boundary
fate-preroll-opus-ogg-concat-seek-boundary: CMD = seek_concat_output $(PREROLL_OGG_SECONDS) -seekforw 5000000 -seekmin 4999000 -seekmax 5030000 -frames 1 -duration 0 $(PREROLL_OPT)

# A seek that lands on the first packet of the second segment discards its
# priming only.
FATE_PREROLL_SEEK-$(call ALLYES, CONCAT_DEMUXER $(PREROLL_OGG_SECONDS_DEPS)) += fate-preroll-opus-ogg-concat-seek-second-start
fate-preroll-opus-ogg-concat-seek-second-start: CMD = seek_concat_output $(PREROLL_OGG_SECONDS) -seekforw 5080000 -seekmin 4993500 -seekmax 6000000 -frames 1 -duration 0 $(PREROLL_OPT)

# No Theora keyframe is within the bounds, then one is.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, THEORA) += fate-preroll-theora-ogg-seek-keyframe
fate-preroll-theora-ogg-seek-keyframe: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg/bear.ogv -seekforw 500000 -seekmin 460000 -seekmax 540000 -frames 1 -duration 0
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, THEORA) += fate-preroll-theora-ogg-seek-keyframe-bounded
fate-preroll-theora-ogg-seek-keyframe-bounded: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg/bear.ogv -seekforw 500000 -seekmin 400000 -seekmax 540000 -frames 1 -duration 0

# Neither endpoint of this microsecond window is an exact Theora tick.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, THEORA) += fate-theora-ogg-seek-between-ticks
fate-theora-ogg-seek-between-ticks: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg/bear.ogv -seekmin 500501 -seekforw 500501 -seekmax 500501 -seek_flags any -frames 1 -duration 0

# Bounds that hold no tick of the stream, before its first packet.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, THEORA) += fate-theora-ogg-seek-no-tick-before-start
fate-theora-ogg-seek-no-tick-before-start: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg/bear.ogv -seekmin -34000 -seekforw -34000 -seekmax -34000 -frames 1 -duration 0

# A seek on the Vorbis stream between two of its pages, after ten packets of
# both streams, and the packets read next.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, VORBIS THEORA) += fate-preroll-vorbis-ogg-seek-none-resume
fate-preroll-vorbis-ogg-seek-none-resume: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg/bear.ogv -stream_id 1 -readfirst 10 -seekmin 4150 -seekforw 4151 -seekmax 4152 -frames 2 -duration 0

# A seek to a tick no packet starts on, after a page that only holds the
# middle of a packet, and the packets read next.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, VORBIS) += fate-preroll-vorbis-ogg-seek-none-resume-continued
fate-preroll-vorbis-ogg-seek-none-resume-continued: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/vorbis/beta4-test_small.ogg -stream_id 0 -readfirst 268 -seekmin 200000 -seekforw 200000 -seekmax 200000 -frames 2 -duration 0

# The output of the page before the target starts after the upper bound: the
# Vorbis decoder outputs nothing for the first packet of that page.
FATE_PREROLL_SEEK-$(call DEMDEC, OGG, VORBIS) += fate-preroll-vorbis-ogg-seek-primer
fate-preroll-vorbis-ogg-seek-primer: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/ogg-vorbis/tos.ogg -seekforw 1012500 -seekmin 0 -seekmax 1012500 -frames 1 -duration 0 $(PREROLL_OPT)

# A FLAC frame, which has no duration in the demuxer, starts on one page and
# ends on the next: a seek to the frame after it, and a seek past the end
# once the first of these pages is read, with the packets read next.
PREROLL_OGG_FLAC = "-i $(TARGET_SAMPLES)/filter/hdcd.flac -c copy"
FATE_PREROLL_SEEK-$(call ALLYES, FLAC_DEMUXER FLAC_DECODER FLAC_PARSER OGG_MUXER OGG_DEMUXER FILE_PROTOCOL) += fate-preroll-flac-ogg-seek-continued fate-preroll-flac-ogg-seek-none-resume
fate-preroll-flac-ogg-seek-continued: CMD = seek_output ogg $(PREROLL_OGG_FLAC) -stream_id 0 -seekmin 262144 -seekforw 262144 -seekmax 262144 -frames 2 -duration 0
fate-preroll-flac-ogg-seek-none-resume: CMD = seek_output ogg $(PREROLL_OGG_FLAC) -stream_id 0 -readfirst 58 -seekmin 500000 -seekforw 500000 -seekmax 500000 -frames 2 -duration 0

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

# Seeks on a Matroska stream with a cue every 320 ms: the skip of the packet
# they land on gives where its output starts.
PREROLL_MKV_CUES = "-i $(TARGET_SAMPLES)/caf/opus.caf -c copy"
PREROLL_MKV_CUES_DEPS = CAF_DEMUXER MATROSKA_MUXER MATROSKA_DEMUXER OPUS_DECODER FILE_PROTOCOL

# The cue before the target is inside the bounds, without and with the
# pre-roll.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-before-noflag
fate-preroll-opus-mkv-seek-before-noflag: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 500000 -seekmin 0 -frames 1 -duration 0
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-before
fate-preroll-opus-mkv-seek-before: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 500000 -seekmin 0 -frames 1 -duration 0 $(PREROLL_OPT)

# The cue before the target is inside the bounds and the next one is past
# the target.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-inside-noflag
fate-preroll-opus-mkv-seek-inside-noflag: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 1200000 -seekmin 900000 -seekmax 3000000 -frames 1 -duration 0

# The output of the cue before the target starts within the bounds after
# the pre-roll, and the next cue is past the upper bound.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-bounded
fate-preroll-opus-mkv-seek-bounded: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 1450000 -seekmin 900000 -seekmax 1650000 -frames 1 -duration 0 $(PREROLL_OPT)

# The cue before the target is before the lower bound, and the next one is
# within the bounds.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-after
fate-preroll-opus-mkv-seek-after: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 1500000 -seekmin 1300000 -seekmax 2000000 -frames 1 -duration 0 $(PREROLL_OPT)

# The first cue is before the lower bound, and the next one is within the
# bounds, then past them.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-start-next
fate-preroll-opus-mkv-seek-start-next: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 50000 -seekmin 10000 -seekmax 2000000 -frames 1 -duration 0 $(PREROLL_OPT)
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-start-next-none
fate-preroll-opus-mkv-seek-start-next-none: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 50000 -seekmin 10000 -seekmax 300000 -frames 1 -duration 0 $(PREROLL_OPT)

# No cue is within the bounds, without and with the pre-roll: blocks
# between two cues are.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-none-noflag
fate-preroll-opus-mkv-seek-none-noflag: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 1100000 -seekmin 1000000 -seekmax 1200000 -frames 1 -duration 0
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-none
fate-preroll-opus-mkv-seek-none: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 1200000 -seekmin 1000000 -seekmax 1200000 -frames 1 -duration 0 $(PREROLL_OPT)

# The blocks read before the seek are landings as well as the cues.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-read-index
fate-preroll-opus-mkv-seek-read-index: CMD = seek_output matroska $(PREROLL_MKV_CUES) -readfirst 300 -seekforw 1050000 -seekmin 1020000 -seekmax 1100000 -frames 1 -duration 0 $(PREROLL_OPT)

# A target past the end of the stream.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-end-past
fate-preroll-opus-mkv-seek-end-past: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 7000000 -frames 1 -duration 0

# A byte seek to an offset inside the cluster that starts at 2.88 s.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-byte
fate-preroll-opus-mkv-seek-byte: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 30000 -seekbyte 1 -frames 1 -duration 0

# A byte seek to an offset inside the last block before the cluster that
# starts at 3.19 s.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-byte-block
fate-preroll-opus-mkv-seek-byte-block: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 32905 -seekbyte 1 -frames 1 -duration 0

# A forward av_seek_frame() with the pre-roll set in the seek flags of the
# context.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-frame
fate-preroll-opus-mkv-seek-frame: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 1050000 -seekframe 1 -frames 1 -duration 0 $(PREROLL_OPT)

# The output of the first block starts at the target after the codec delay,
# with open bounds and with a pre-roll that moves the target onto the start.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-start
fate-preroll-opus-mkv-seek-start: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 0 -seekmin 0 -frames 2 -duration 0
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-start-bounded
fate-preroll-opus-mkv-seek-start-bounded: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 50000 -seekmin 0 -seekmax 55000 -frames 2 -duration 0 $(PREROLL_OPT)

# A seek before avformat_find_stream_info() has the cues only.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-unprobed
fate-preroll-opus-mkv-seek-unprobed: CMD = seek_output matroska $(PREROLL_MKV_CUES) -find_stream_info 0 -seekforw 1450000 -seekmin 900000 -seekmax 1650000 -frames 1 -duration 0 $(PREROLL_OPT)

# No block starts at the target, which is also the upper bound.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-any
fate-preroll-opus-mkv-seek-any: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 500000 -seekmin 0 -seekmax 500000 -seek_flags any -frames 1 -duration 0

# The first block is before the target and its output starts on it.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-any-start
fate-preroll-opus-mkv-seek-any-start: CMD = seek_output matroska $(PREROLL_MKV_CUES) -seekforw 0 -seekmin 0 -seekmax 0 -seek_flags any -frames 1 -duration 0

PREROLL_MKV_DELAYED = "-stream_loop 2 -i $(TARGET_SAMPLES)/caf/opus.caf -itsoffset 1 -i $(TARGET_SAMPLES)/caf/opus.caf -map 0:a -map 1:a -c copy"

# A seek on the second stream, which starts a second later and has its own
# cues: one before the target is inside the bounds.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-delayed
fate-preroll-opus-mkv-seek-delayed: CMD = seek_output matroska $(PREROLL_MKV_DELAYED) -stream_id 1 -seekmin 250000 -seekforw 300000 -seekmax 400000 -frames 2 -duration 0 $(PREROLL_OPT)

# The first block of a delayed stream carries its priming.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-delayed-start
fate-preroll-opus-mkv-seek-delayed-start: CMD = seek_output matroska $(PREROLL_MKV_DELAYED) -stream_id 1 -seekmin 100000 -seekforw 100000 -seekmax 100000 -frames 2 -duration 0

# Before avformat_find_stream_info(), with a cue past that block inside
# the bounds.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-delayed-start-unprobed
fate-preroll-opus-mkv-seek-delayed-start-unprobed: CMD = seek_output matroska $(PREROLL_MKV_DELAYED) -find_stream_info 0 -stream_id 1 -seekmin 100000 -seekforw 100000 -seekmax 150000 -frames 4 -duration 0

PREROLL_MKV_LATE = "-i $(TARGET_SAMPLES)/opus/testvector06.mka -itsoffset 8 -i $(TARGET_SAMPLES)/caf/opus.caf -map 0:a -map 1:a -c copy"

# The second stream starts past the data avformat_find_stream_info() reads.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-late-start
fate-preroll-opus-mkv-seek-late-start: CMD = seek_output matroska $(PREROLL_MKV_LATE) -stream_id 1 -seekmin 800000 -seekforw 800000 -seekmax 850000 -frames 2 -duration 0

PREROLL_MKV_SPARSE = "-stream_loop 4 -i $(TARGET_SAMPLES)/caf/opus.caf -itsoffset 2 -i $(TARGET_SAMPLES)/caf/opus.caf -map 0:a -map 1:a -c copy -bsf:a:1 setts=ts=TS+192000*floor((TS-STARTPTS)/24000) -live 1 -cluster_time_limit 100"

# Without cues and before avformat_find_stream_info(), a target at the first
# block of the second stream, which starts 20 clusters in and then has 500 ms
# of blocks every 4.5 s.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS) SETTS_BSF) += fate-preroll-opus-mkv-seek-sparse-start
fate-preroll-opus-mkv-seek-sparse-start: CMD = seek_output matroska $(PREROLL_MKV_SPARSE) -find_stream_info 0 -stream_id 1 -seekmin 199000 -seekforw 199000 -seekmax 199500 -frames 4 -duration 0

PREROLL_MKV_LARGE = "-i $(TARGET_SAMPLES)/caf/opus-large-priming.caf -c copy -cluster_time_limit 100"

# A seek to the start of a stream with a cue every 100 ms inside a priming
# of 70000 samples, after and before avformat_find_stream_info().
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-large-priming
fate-preroll-opus-mkv-seek-large-priming: CMD = seek_output matroska $(PREROLL_MKV_LARGE) -seekmin 0 -seekforw 0 -seekmax 0 -frames 1 -duration 0
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-large-priming-unprobed
fate-preroll-opus-mkv-seek-large-priming-unprobed: CMD = seek_output matroska $(PREROLL_MKV_LARGE) -find_stream_info 0 -seekmin 0 -seekforw 0 -seekmax 0 -frames 1 -duration 0

PREROLL_MKV_LIVE = "-i $(TARGET_SAMPLES)/caf/opus.caf -c copy -live 1"

# Without cues, the blocks read up to the target are the landings, after
# and before avformat_find_stream_info().
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-live
fate-preroll-opus-mkv-seek-live: CMD = seek_output matroska $(PREROLL_MKV_LIVE) -seekforw 1450000 -seekmin 900000 -seekmax 1650000 -frames 1 -duration 0 $(PREROLL_OPT)
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-live-unprobed
fate-preroll-opus-mkv-seek-live-unprobed: CMD = seek_output matroska $(PREROLL_MKV_LIVE) -find_stream_info 0 -seekforw 1450000 -seekmin 900000 -seekmax 1650000 -frames 1 -duration 0 $(PREROLL_OPT)

# Without cues, a target past the end of the stream.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-live-end-past
fate-preroll-opus-mkv-seek-live-end-past: CMD = seek_output matroska $(PREROLL_MKV_LIVE) -seekforw 7000000 -frames 1 -duration 0

# The file ends inside the Timestamp of its last cluster.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-live-truncated
fate-preroll-opus-mkv-seek-live-truncated: CMD = seek_cut_output 49581 matroska $(PREROLL_MKV_LIVE) -seekforw 5000000 -frames 1 -duration 0

# Without cues and before avformat_find_stream_info(), a seek to the start
# of a stream with a priming of 70000 samples.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-large-priming-live-unprobed
fate-preroll-opus-mkv-seek-large-priming-live-unprobed: CMD = seek_output matroska "-i $(TARGET_SAMPLES)/caf/opus-large-priming.caf -c copy -live 1" -find_stream_info 0 -seekmin 0 -seekforw 0 -seekmax 0 -frames 1 -duration 0

# On a sample with cues at 0, 0.48, 0.92 and 1.52 s, the cue before the
# target starts its output within the bounds after the pre-roll.
FATE_PREROLL_SEEK-$(call DEMDEC, MATROSKA, OPUS) += fate-preroll-opus-mkv-landing-bounded
fate-preroll-opus-mkv-landing-bounded: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.mka -seekforw 1450000 -seekmin 900000 -seekmax 1650000 -frames 1 -duration 0 $(PREROLL_OPT)

# The cue before the target is before the lower bound and starts its output
# within the bounds, and the next cue is past the upper bound.
FATE_PREROLL_SEEK-$(call DEMDEC, MATROSKA, OPUS) += fate-preroll-opus-mkv-landing-bounded-short
fate-preroll-opus-mkv-landing-bounded-short: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.mka -seekforw 1030000 -seekmin 930000 -seekmax 1500000 -frames 1 -duration 0 $(PREROLL_OPT)

# The first cue is before the lower bound, and the next one starts its output
# within the bounds.
FATE_PREROLL_SEEK-$(call DEMDEC, MATROSKA, OPUS) += fate-preroll-opus-mkv-landing-cue-bounded
fate-preroll-opus-mkv-landing-cue-bounded: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.mka -seekforw 550000 -seekmin 50000 -seekmax 600000 -frames 1 -duration 0 $(PREROLL_OPT)

# Seeks on the default video stream of a sample with keyframes at 0, 2 and
# 3 s, and a cue at 1 s that names a damaged cluster.
FATE_PREROLL_SEEK-$(call DEMDEC, MATROSKA, AAC H264) += fate-preroll-aac-mkv-seek-video-bounded
fate-preroll-aac-mkv-seek-video-bounded: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/mkv/test7_cut.mkv -seekforw 2100000 -seekmin 2010000 -seekmax 3010000 -frames 1 -duration 0 $(PREROLL_OPT)
FATE_PREROLL_SEEK-$(call DEMDEC, MATROSKA, AAC H264) += fate-preroll-aac-mkv-seek-active-audio
fate-preroll-aac-mkv-seek-active-audio: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/mkv/test7_cut.mkv -seekforw 1900000 -seekmin 1600000 -seekmax 2025000 -frames 3 -duration 0 $(PREROLL_OPT)

# The audio block before the target is the first of the next cluster, timed
# before its Timestamp.
FATE_PREROLL_SEEK-$(call DEMDEC, MATROSKA, AAC H264) += fate-preroll-aac-mkv-seek-negative-offset
fate-preroll-aac-mkv-seek-negative-offset: CMD = run libavformat/tests/seek$(EXESUF) $(TARGET_SAMPLES)/mkv/test7_cut.mkv -stream_id 1 -seekmin 1988 -seekforw 1996 -seekmax 1996 -frames 1 -duration 0

PREROLL_MKV_VIDEO_DEPS = MATROSKA_DEMUXER MATROSKA_MUXER H264_PARSER H264_DECODER AAC_DECODER FILE_PROTOCOL

# Without cues, the keyframe before the target is inside the bounds.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_VIDEO_DEPS)) += fate-preroll-aac-mkv-seek-live
fate-preroll-aac-mkv-seek-live: CMD = seek_output matroska "-i $(TARGET_SAMPLES)/mkv/test7_cut.mkv -c copy -live 1" -seekforw 600000 -seekmin 0 -seekmax 1300000 -frames 3 -duration 0

PREROLL_MKV_AAC_DEPS = MOV_DEMUXER MATROSKA_MUXER MATROSKA_DEMUXER AAC_DECODER FILE_PROTOCOL

# A seek to the start of an AAC stream whose output starts at its third
# block, after a priming of two frames: with a cluster and a cue at each
# block, and without cues.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_AAC_DEPS)) += fate-preroll-aac-mkv-seek-start-cue
fate-preroll-aac-mkv-seek-start-cue: CMD = seek_output matroska "-i $(TARGET_SAMPLES)/mov/aac-2048-priming.mov -c copy -cluster_time_limit 10" -seekmin 0 -seekforw 0 -seekmax 0 -frames 1 -duration 0
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_AAC_DEPS)) += fate-preroll-aac-mkv-seek-start-live
fate-preroll-aac-mkv-seek-start-live: CMD = seek_output matroska "-i $(TARGET_SAMPLES)/mov/aac-2048-priming.mov -c copy -live 1" -seekmin 0 -seekforw 0 -seekmax 0 -frames 1 -duration 0

# A seek to the start with the pre-roll before avformat_find_stream_info(),
# with cues and without.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-start-unprobed
fate-preroll-opus-mkv-seek-start-unprobed: CMD = seek_output matroska $(PREROLL_MKV_CUES) -find_stream_info 0 -seekmin 0 -seekforw 0 -seekmax 0 -frames 1 -duration 0 $(PREROLL_OPT)
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_CUES_DEPS)) += fate-preroll-opus-mkv-seek-start-live-unprobed
fate-preroll-opus-mkv-seek-start-live-unprobed: CMD = seek_output matroska $(PREROLL_MKV_LIVE) -find_stream_info 0 -seekmin 0 -seekforw 0 -seekmax 0 -frames 1 -duration 0 $(PREROLL_OPT)

PREROLL_MKV_UNCUED_AUDIO = "-i $(TARGET_SAMPLES)/mkv/test7_cut.mkv -i $(TARGET_SAMPLES)/caf/opus-large-priming.caf -map 0:v -map 1:a -c copy"
PREROLL_MKV_UNCUED_AUDIO_DEPS = MATROSKA_DEMUXER CAF_DEMUXER MATROSKA_MUXER H264_PARSER H264_DECODER OPUS_DECODER FILE_PROTOCOL

# The cues name the video stream only. Before avformat_find_stream_info(),
# a seek on the video stream, 20 packets, then a seek on the audio stream to
# 3.1 s, past its priming of 70000 samples.
FATE_PREROLL_SEEK-$(call ALLYES, $(PREROLL_MKV_UNCUED_AUDIO_DEPS)) += fate-preroll-opus-mkv-seek-uncued-audio
fate-preroll-opus-mkv-seek-uncued-audio: CMD = seek_output matroska $(PREROLL_MKV_UNCUED_AUDIO) -find_stream_info 0 -preseek 3000000 -readfirst 20 -stream_id 1 -seekmin 300000 -seekforw 310000 -seekmax 320000 -frames 4 -duration 0

$(FATE_PREROLL_SEEK-yes): libavformat/tests/seek$(EXESUF)

FATE_SAMPLES_FFPROBE += $(FATE_PREROLL_FFPROBE-yes)
FATE_SAMPLES_AVCONV  += $(FATE_PREROLL_SEEK-yes)
FATE_SAMPLES_FFMPEG  += $(FATE_PREROLL_FFMPEG-yes)

fate-preroll: $(FATE_PREROLL_FFPROBE-yes) $(FATE_PREROLL_FFMPEG-yes) $(FATE_PREROLL_SEEK-yes)


MPEG4_RESOLUTION_CHANGE = down-down down-up up-down up-up

fate-mpeg4-resolution-change-%: CMD = framemd5 -flags +bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg4/resize_$(@:fate-mpeg4-resolution-change-%=%).h263 -sws_flags +bitexact

FATE_MPEG4-$(call FRAMEMD5, M4V, MPEG4, MPEG4VIDEO_PARSER SCALE_FILTER) := $(addprefix fate-mpeg4-resolution-change-, $(MPEG4_RESOLUTION_CHANGE))

fate-mpeg4-bsf-unpack-bframes: CMD = md5 -i $(TARGET_SAMPLES)/mpeg4/packed_bframes.avi -flags +bitexact -fflags +bitexact -c:v copy -bsf mpeg4_unpack_bframes -f avi
FATE_MPEG4-$(call DEMMUX, AVI, AVI, MPEG4_UNPACK_BFRAMES_BSF) += fate-mpeg4-bsf-unpack-bframes

fate-mpeg4-packed: CMD = framecrc -flags +bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg4/packed_bframes.avi -flags +bitexact -fflags +bitexact -fps_mode cfr
FATE_MPEG4-$(call FRAMECRC, AVI, MPEG4, MPEG4VIDEO_PARSER) += fate-mpeg4-packed

FATE_MPEG4-$(call FRAMECRC, LMLM4, MPEG4, MPEG4VIDEO_PARSER SUBFILE_PROTOCOL) += fate-mpeg4-valid-padding
fate-mpeg4-valid-padding: CMD = framecrc -flags +bitexact -idct simple -cpuflags 0 \
    -i subfile,,start,0x38000,end,0,,:$(TARGET_SAMPLES)/lmlm4/LMLM4_CIFat30fps.divx \
    -an -fps_mode passthrough -frames:v 32

FATE_MPEG4-$(call FRAMECRC, LMLM4, MPEG4, MPEG4VIDEO_PARSER) += fate-mpeg4-padding-frame-threads
fate-mpeg4-padding-frame-threads: CMD = framecrc -flags +bitexact -idct simple -cpuflags 0 \
    -i $(TARGET_SAMPLES)/lmlm4/LMLM4_CIFat30fps.divx -an -fps_mode passthrough -frames:v 200

# Interlaced P-VOPs with quarter sample field vectors (16x8 blocks).
FATE_MPEG4_FFMPEG-$(call TRANSCODE, MPEG4, M4V, LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER WEAVE_FILTER MPEG4VIDEO_PARSER) += fate-mpeg4-field-qpel
fate-mpeg4-field-qpel: CMD = transcode lavfi "testsrc2=size=352x144:rate=50,weave" m4v \
    "-c:v mpeg4 -qscale 5 -flags +qpel+ildct+ilme -mbd rd -frames:v 12"

FATE_MPEG4-$(call FRAMECRC, M4V, MPEG4, MPEG4VIDEO_PARSER SCALE_FILTER) \
                          += fate-mpeg4-simple-studio-profile
fate-mpeg4-simple-studio-profile: CMD = framecrc -bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg4/mpeg4_sstp_dpcm.m4v -sws_flags +accurate_rnd+bitexact -pix_fmt yuv422p10le -vf scale

FATE_MPEG4-$(call FRAMECRC, M4V, MPEG4, MPEG4VIDEO_PARSER) += fate-m4v
fate-m4v:     CMD = framecrc -flags +bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg4/demo.m4v

FATE_MPEG4-$(call FRAMECRC, M4V, MPEG4, MPEG4VIDEO_PARSER FPS_FILTER) += fate-m4v-cfr
fate-m4v-cfr: CMD = framecrc -flags +bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg4/demo.m4v -vf fps=5

# Test seeking in fragmented MP4 with separate audio/video fragments
# Seeks to 1.04s and extracts 1 frame - should land on I-frame at 1.0s with fix,
# lands at start (0s) without fix due to get_frag_time() bug
FATE_MPEG4-$(call FRAMECRC, MOV, H264, AAC_DECODER) += fate-mpeg4-fragmented-seek
fate-mpeg4-fragmented-seek: CMD = framecrc -use_mfra_for pts -ss 1.04 -copyts -noaccurate_seek -i $(TARGET_SAMPLES)/mpeg4/fragmented.mp4 -frames:v 1 -an

# VO colour description with primaries 0 (forbidden), trc 3 and matrix 3 (reserved)
FATE_MPEG4_FFPROBE-$(call DEMDEC, M4V, MPEG4) += fate-mpeg4-reserved-color-tags
fate-mpeg4-reserved-color-tags: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -v error \
    -show_entries frame=color_primaries,color_transfer,color_space -of default=nw=1 \
    $(TARGET_SAMPLES)/mpeg4/reserved-color-tags.m4v

FATE_MPEG4_LEVEL-$(call ENCDEC, MPEG4, M4V, RAWVIDEO_DEMUXER RAWVIDEO_DECODER MPEG4VIDEO_PARSER EXTRACT_EXTRADATA_BSF) += fate-mpeg4-encoder-level
fate-mpeg4-encoder-level: tests/data/vsynth1.yuv
MPEG4_LEVEL_PROBE = run_with_temp \
    "$(FFMPEG) -nostdin -v error -y -f rawvideo -s 352x288 -pix_fmt yuv420p -r 25 \
     -i $(TARGET_PATH)/tests/data/vsynth1.yuv -frames:v 3 -c:v mpeg4 -threads:v 1 -flags +bitexact $(1) -f m4v" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -bitexact -f m4v -count_frames \
     -show_entries stream=profile,level,nb_read_frames,extradata_hash -show_data_hash adler32 -of csv=p=0" m4v
fate-mpeg4-encoder-level: CMD = \
    $(call MPEG4_LEVEL_PROBE,-b:v 128k) && \
    $(call MPEG4_LEVEL_PROBE,-b:v 1M) && \
    $(call MPEG4_LEVEL_PROBE,-b:v 1M -bf 1) && \
    $(call MPEG4_LEVEL_PROBE,-b:v 3M -profile:v mpeg4_main -bf 1) && \
    $(call MPEG4_LEVEL_PROBE,-b:v 1M -level:v 3) && \
    $(call MPEG4_LEVEL_PROBE,-b:v 250k -maxrate 300k -bufsize 655360 -rc_init_occupancy 435200) && \
    $(call MPEG4_LEVEL_PROBE,-b:v 250k -maxrate 300k -bufsize 655360 -rc_init_occupancy 435201) && \
    $(call MPEG4_LEVEL_PROBE,-b:v 250k -maxrate 300k) && \
    $(call MPEG4_LEVEL_PROBE,-b:v 250k -minrate 250k -maxrate 250k -bufsize 800000 -rc_init_occupancy 300000)

FATE_FFMPEG_FFPROBE += $(FATE_MPEG4_LEVEL-yes)
FATE_SAMPLES_AVCONV += $(FATE_MPEG4-yes)
FATE_FFMPEG += $(FATE_MPEG4_FFMPEG-yes)
FATE_SAMPLES_FFPROBE += $(FATE_MPEG4_FFPROBE-yes)
fate-mpeg4: $(FATE_MPEG4-yes) $(FATE_MPEG4_FFPROBE-yes) $(FATE_MPEG4_FFMPEG-yes) $(FATE_MPEG4_LEVEL-yes)

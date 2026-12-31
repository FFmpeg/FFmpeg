FATE_ENC_EXTERNAL-$(call ENCDEC, LIBX264 H264, MP4 MOV, H264_DEMUXER) += fate-libx264-simple
fate-libx264-simple: CMD = enc_external $(TARGET_SAMPLES)/h264-conformance/BA1_Sony_D.jsv \
    mp4 "-c:v libx264" "-show_entries frame=width,height,pix_fmt,pts,pkt_dts -of flat"

# test for SVT-AV1 MDCV and CLL passthrough during encoding
FATE_ENC_EXTERNAL-$(call ENCDEC, LIBSVTAV1 HEVC, MP4 MOV, HEVC_DEMUXER LIBDAV1D_DECODER) += fate-libsvtav1-hdr10
fate-libsvtav1-hdr10: CMD = enc_external $(TARGET_SAMPLES)/hevc/hdr10_plus_h265_sample.hevc \
    mp4 "-c:v libsvtav1" "-show_frames -show_entries frame=side_data_list -of flat"

# test for x264 MDCV and CLL passthrough during encoding
FATE_ENC_EXTERNAL-$(call ENCDEC, LIBX264 HEVC, MP4 MOV, LIBX264_HDR10 HEVC_DEMUXER H264_DECODER) += fate-libx264-hdr10
fate-libx264-hdr10: CMD = enc_external $(TARGET_SAMPLES)/hevc/hdr10_plus_h265_sample.hevc \
    mp4 "-c:v libx264" "-show_frames -show_entries frame=side_data_list -of flat"

FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_ENC_EXTERNAL-yes)
fate-enc-external: $(FATE_ENC_EXTERNAL-yes)

# Check decoded frame counts without depending on libspeex's encoded bytes.
FATE_LIBSPEEX-$(call ALLYES, LIBSPEEX_ENCODER SPEEX_DECODER OGG_MUXER OGG_DEMUXER \
                               SINE_FILTER ARESAMPLE_FILTER FILE_PROTOCOL) += fate-libspeex-encode fate-libspeex-encode-stereo
fate-libspeex-encode: SPEEX_OPTS = -ac 1
fate-libspeex-encode-stereo: SPEEX_OPTS = -ac 2 -frames_per_packet 2
$(FATE_LIBSPEEX-yes): CMD = run_with_temp \
    "$(FFMPEG) -nostdin -hide_banner -loglevel error \
    -filter_complex sine=frequency=1000:sample_rate=32000:duration=1 \
    -c:a libspeex -b:a 30k $(SPEEX_OPTS) -f ogg -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -bitexact -count_frames \
    -show_entries stream=codec_name,sample_rate,channels,nb_read_frames" ogg

FATE_FFMPEG_FFPROBE += $(FATE_LIBSPEEX-yes)
fate-enc-external: $(FATE_LIBSPEEX-yes)

# has_b_frames must match the B-frame setup x265_encoder_open() settles on
FATE_LIBX265_ENCINFO = default b-pyramid=0 bframes=1 bframes=0 keyint=1
FATE_ENC_EXTERNAL_ENCINFO-$(CONFIG_LIBX265_ENCODER) += fate-libx265-encinfo
fate-libx265-encinfo: $(APITESTSDIR)/api-enc-info-test$(EXESUF)
fate-libx265-encinfo: CMD = $(foreach p,$(FATE_LIBX265_ENCINFO),echo $(p): && \
    run $(APITESTSDIR)/api-enc-info-test$(EXESUF) libx265 has_b_frames x265-params=log-level=error:pools=none:$(if $(filter default,$(p)),,$(p)) &&) true

FATE-yes += $(FATE_ENC_EXTERNAL_ENCINFO-yes)
fate-enc-external: $(FATE_ENC_EXTERNAL_ENCINFO-yes)

# Check startup order for forced and native interlacing, and retain it across a switch.
LIBX264_FIELD_DEPS = FFMPEG LIBX264_ENCODER LIBX264_INTERLACED_420_8BIT \
                     CBS_H264 TRACE_HEADERS_BSF LAVFI_INDEV \
                     WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER
FATE_LIBX264-$(call ALLYES, $(LIBX264_FIELD_DEPS) NULL_MUXER) += fate-libx264-progressive-first-bff
FATE_LIBX264-$(call ALLYES, $(LIBX264_FIELD_DEPS) NULL_MUXER SETFIELD_FILTER CONCAT_FILTER) += fate-libx264-bff-pic-struct
LIBX264_FIELD_SRC = testsrc2=size=352x288:rate=25
fate-libx264-bff-pic-struct: LIBX264_FIELD_INPUT = $(LIBX264_FIELD_SRC):duration=0.08,setfield=bff[a];$(LIBX264_FIELD_SRC):duration=0.04,setfield=tff[b];[a][b]concat=n=2:v=1:a=0
fate-libx264-progressive-first-bff: LIBX264_FIELD_INPUT = $(LIBX264_FIELD_SRC):duration=0.04
LIBX264_FIELD_OPTS = -flags +ildct+ilme
fate-libx264-progressive-first-bff: LIBX264_FIELD_OPTS = -x264-params bff=1
LIBX264_FIELD_ENC = -c:v libx264 -threads:v 1 -bf 0 $(LIBX264_FIELD_OPTS) -bsf:v trace_headers
LIBX264_FIELD_TRACE = awk "\$$5 == \"pic_struct\" || \$$5 == \"delta_pic_order_cnt_bottom\" { print \$$5 \"=\" \$$8 }" "$$errfile"
$(FATE_LIBX264-yes): CMD = ffmpeg -loglevel info -f lavfi \
    -i "$(LIBX264_FIELD_INPUT)" $(LIBX264_FIELD_ENC) -f null - && $(LIBX264_FIELD_TRACE)

FATE_FFMPEG += $(FATE_LIBX264-yes)
fate-enc-external: $(FATE_LIBX264-yes)

# Changing several runtime options at once must not restart the encoder.
FATE_LIBX264_RECONF-$(call ALLYES, FFMPEG LIBX264_ENCODER LIBX264_INTERLACED_420_8BIT LAVFI_INDEV \
                                   WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SCALE_FILTER \
                                   NULL_MUXER) += fate-libx264-reconf-options
fate-libx264-reconf-options: CMD = ffmpeg -loglevel debug -f lavfi -i testsrc2=s=64x64:r=5:d=2 \
    -c:v libx264 -threads:v 1 -crf 20 -reinit_opts "pts=1000000|crf=23:crf_max=30" -f null - && \
    awk "/reinitialization arguments were provided/ { reinits++ } /Restarting encoder/ { restarts++ } \
         END { print \"reinits=\" reinits+0 \" restarts=\" restarts+0 }" "$$errfile"

FATE_FFMPEG += $(FATE_LIBX264_RECONF-yes)
fate-enc-external: $(FATE_LIBX264_RECONF-yes)

FATE_LIBX264_MKV-$(call ALLYES, $(LIBX264_FIELD_DEPS) FFPROBE \
                              MATROSKA_MUXER MATROSKA_DEMUXER FILE_PROTOCOL) += fate-libx264-native-field-order \
                                                                              fate-libx264-progressive-first-field-order
fate-libx264-native-field-order: LIBX264_FIELD_OPTS = -x264-params tff=1
$(FATE_LIBX264_MKV-yes): CMD = run_with_temp \
    "$(FFMPEG) -nostdin -nostats -loglevel info -f lavfi -i $(LIBX264_FIELD_SRC) -frames:v 1 $(LIBX264_FIELD_ENC) -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -nofind_stream_info -show_entries stream=field_order -of csv=p=0" mkv && \
    $(LIBX264_FIELD_TRACE)

FATE_FFMPEG_FFPROBE += $(FATE_LIBX264_MKV-yes)
fate-enc-external: $(FATE_LIBX264_MKV-yes)

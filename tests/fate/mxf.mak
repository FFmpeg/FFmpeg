
FATE_MXF-$(call DEMMUX, MXF, CRC, PIPE_PROTOCOL) += fate-mxf-missing-index-demux
fate-mxf-missing-index-demux: CMD = crc -i $(TARGET_SAMPLES)/mxf/opatom_missing_index.mxf -c:a copy

FATE_MXF-$(call FRAMECRC, MXF,) += fate-mxf-essencegroup-demux
fate-mxf-essencegroup-demux: CMD = framecrc -i $(TARGET_SAMPLES)/mxf/opatom_essencegroup_alpha_raw.mxf -c:v copy

FATE_MXF-$(call FRAMECRC, MXF,) += fate-mxf-multiple-components-demux
fate-mxf-multiple-components-demux: CMD = framecrc -i $(TARGET_SAMPLES)/mxf/multiple_components.mxf -c:v copy

FATE_MXF-$(call DEMMUX, MXF, FFMETADATA, PIPE_PROTOCOL) += fate-mxf-metadata-source-ref1 fate-mxf-metadata-source-ref2
fate-mxf-metadata-source-ref1: CMD = fmtstdout ffmetadata -i $(TARGET_SAMPLES)/mxf/track_01_v02.mxf -fflags +bitexact -flags +bitexact -map 0:0 -map 0:2 -map 0:3  -map_metadata:g -1
fate-mxf-metadata-source-ref2: CMD = fmtstdout ffmetadata -i $(TARGET_SAMPLES)/mxf/track_02_a01.mxf -fflags +bitexact -flags +bitexact -map 0:0 -map 0:1 -map 0:3  -map_metadata:g -1

#
# Tests probing MXF format and stream properties
#
PROBE_FORMAT_STREAMS_COMMAND = \
    ffprobe$(PROGSSUF)$(EXESUF) -show_entries format=format_name,duration,bit_rate:format_tags:streams:stream_tags \
    -print_format default -bitexact -v 0

FATE_MXF_PROBE-$(call DEMDEC, MXF, MPEG2VIDEO PCM_S16LE, MPEGVIDEO_PARSER EXTRACT_EXTRADATA_BSF) += fate-mxf-probe-d10
fate-mxf-probe-d10: SRC = $(TARGET_SAMPLES)/mxf/Sony-00001.mxf
fate-mxf-probe-d10: CMD = run $(PROBE_FORMAT_STREAMS_COMMAND) -i "$(SRC)"

# Long GOP AVC must retain its in-band parameter sets, not AVC-Intra defaults.
# Count both fields per packet; discard the sample's truncated final packet.
FATE_MXF_PROBE-$(call DEMDEC, MXF, H264, H264_PARSER EXTRACT_EXTRADATA_BSF) += fate-mxf-probe-h264-extradata
fate-mxf-probe-h264-extradata: SRC = $(TARGET_SAMPLES)/h264/SonyXAVC_LongGOP_green_pixelation_early_Frames.MXF
fate-mxf-probe-h264-extradata: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -bitexact -v 0 -fflags +discardcorrupt -select_streams v -show_entries stream=avg_frame_rate,extradata,extradata_size,extradata_hash -show_data_hash md5 -i "$(SRC)"

# Keep the truncated final packet to exercise corrupt-packet FPS accounting.
FATE_MXF_PROBE-$(call DEMDEC, MXF, H264, H264_PARSER EXTRACT_EXTRADATA_BSF) += fate-mxf-probe-h264-corrupt
fate-mxf-probe-h264-corrupt: SRC = $(TARGET_SAMPLES)/h264/SonyXAVC_LongGOP_green_pixelation_early_Frames.MXF
fate-mxf-probe-h264-corrupt: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -bitexact -v 0 -select_streams v -show_entries stream=avg_frame_rate -i "$(SRC)"

FATE_MXF_PROBE-$(call DEMDEC, MXF, DNXHD) += fate-mxf-probe-dnxhd
fate-mxf-probe-dnxhd: SRC = $(TARGET_SAMPLES)/mxf/multiple_components.mxf
fate-mxf-probe-dnxhd: CMD = run $(PROBE_FORMAT_STREAMS_COMMAND) -i "$(SRC)"

FATE_MXF_PROBE-$(call DEMDEC, MXF, JPEG2000) += fate-mxf-probe-j2k
fate-mxf-probe-j2k: SRC = $(TARGET_SAMPLES)/imf/countdown/countdown-small.mxf
fate-mxf-probe-j2k: CMD = run $(PROBE_FORMAT_STREAMS_COMMAND) -i "$(SRC)"

FATE_MXF_PROBE-$(call DEMDEC, MXF, DVVIDEO PCM_S16LE) += fate-mxf-probe-dv25
fate-mxf-probe-dv25: SRC = $(TARGET_SAMPLES)/mxf/Avid-00005.mxf
fate-mxf-probe-dv25: CMD = run $(PROBE_FORMAT_STREAMS_COMMAND) -i "$(SRC)"

FATE_MXF_PROBE-$(call DEMDEC, MXF, PRORES PCM_S24LE) += fate-mxf-probe-applehdr10
fate-mxf-probe-applehdr10: SRC = $(TARGET_SAMPLES)/mxf/Meridian-Apple_ProResProxy-HDR10.mxf
fate-mxf-probe-applehdr10: CMD = run $(PROBE_FORMAT_STREAMS_COMMAND) -i "$(SRC)"

# JPEG 2000 sub descriptor Rsiz, Xsiz and Ysiz from a codestream with a nonzero image origin
FATE_MXF-$(call DEMMUX, IMAGE_J2K_PIPE, MXF, JPEG2000_DECODER) += fate-mxf-jpeg2000-siz
fate-mxf-jpeg2000-siz: CMD = md5 -y -i $(TARGET_SAMPLES)/jpeg2000/itu-iso/codestreams_profile1/p1_01.j2k -c:v copy -fflags +bitexact -f mxf

# Tests remuxing ProRes as well as writing mastering display metadata.
FATE_MXF_FFMPEG_FFPROBE-$(call REMUX, MXF, PRORES_DECODER) += fate-mxf-remux-applehdr10
fate-mxf-remux-applehdr10: CMD = transcode mxf $(TARGET_SAMPLES)/mxf/Meridian-Apple_ProResProxy-HDR10.mxf mxf "-map 0 -c copy" "-c copy -t 0.3" "-show_entries format_tags:stream_side_data_list:stream=index,codec_name,codec_tag:stream_tags"

FATE_MXF-$(call DEMMUX, MXF, MXF, MPEGVIDEO_PARSER MPEG2VIDEO_DECODER) += fate-mxf-reel_name fate-mxf-user-comments
fate-mxf-reel_name: CMD = md5 -y -i $(TARGET_SAMPLES)/mxf/Sony-00001.mxf  -c copy -timecode 00:00:00:00 -metadata "reel_name=test_reel" -fflags +bitexact -f mxf
fate-mxf-user-comments: CMD = md5 -y -i $(TARGET_SAMPLES)/mxf/Sony-00001.mxf -c copy -metadata "comment_test=value" -fflags +bitexact -f mxf

# Tests the header metadata repeated in the footer when not seekable.
FATE_MXF-$(call DEMMUX, MXF, MXF, MPEGVIDEO_PARSER MPEG2VIDEO_DECODER MD5_PROTOCOL) += fate-mxf-user-comments-nonseekable
fate-mxf-user-comments-nonseekable: CMD = md5pipe -i $(TARGET_SAMPLES)/mxf/Sony-00001.mxf -c copy -metadata "comment_test=value" -fflags +bitexact -f mxf

# The CBE footer repeats header metadata without repeating the index.
FATE_MXF-$(call DEMMUX, MXF, MXF, DVVIDEO_DECODER MD5_PROTOCOL) += fate-mxf-dv-nonseekable
fate-mxf-dv-nonseekable: CMD = md5pipe -i $(TARGET_SAMPLES)/mxf/Avid-00005.mxf -map 0:v:0 -c copy -fflags +bitexact -f mxf

FATE_MXF_FFMPEG_FFPROBE-$(call REMUX, MXF_D10 MXF, DVVIDEO_DECODER SCALE_FILTER MPEG2VIDEO_ENCODER EXTRACT_EXTRADATA_BSF MPEGVIDEO_PARSER) += fate-mxf-d10-user-comments
fate-mxf-d10-user-comments: CMD = transcode mxf $(TARGET_SAMPLES)/mxf/Avid-00005.mxf mxf_d10 "-c:v mpeg2video -b:v 30000k -minrate:v 30000k -maxrate:v 30000k -bufsize:v 30000k -rc_init_occupancy 30000k -vf scale=w=1280:h=720 -an -metadata comment_test=value -metadata company_name=FATE-company -metadata product_name=FATE-test -metadata product_version=3.14159 -store_user_comments 1" "-c copy -frames:v 5" "-show_entries format_tags"

# Tests muxing sparse EIA-608 packets, each holding the byte pairs of several frames.
FATE_MXF_FFMPEG_FFPROBE-$(call REMUX, MXF, LAVFI_INDEV TESTSRC2_FILTER MPEG2VIDEO_ENCODER SCC_DEMUXER EIA608_TO_SMPTE436M_BSF \
                                                     WRAPPED_AVFRAME_DECODER MPEGVIDEO_PARSER EXTRACT_EXTRADATA_BSF) += fate-mxf-eia608-sparse
fate-mxf-eia608-sparse: CMD = transcode lavfi testsrc2=r=30000/1001:d=4 mxf "-map 0:v -map 1:s -c:v mpeg2video -bf 2 -c:s copy" "-map 0 -c copy" "-show_entries format=duration" "-ss 59 -i $(TARGET_SAMPLES)/sub/witch.scc"

# Same with video starting on an open GOP, whose first stored picture is not the first displayed.
tests/data/fate/mxf-open-gop.mxf: TAG = GEN
tests/data/fate/mxf-open-gop.mxf: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data/fate
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -f lavfi -i testsrc2=r=30000/1001:d=2 \
	-c:v mpeg2video -bf 2 -threads 1 -dct fastint -idct simple -flags +bitexact -fflags +bitexact -y $(TARGET_PATH)/$@ 2>/dev/null

FATE_MXF_FFMPEG_FFPROBE-$(call REMUX, MXF, LAVFI_INDEV TESTSRC2_FILTER MPEG2VIDEO_ENCODER SCC_DEMUXER EIA608_TO_SMPTE436M_BSF \
                                                     WRAPPED_AVFRAME_DECODER MPEG2VIDEO_DECODER MPEGVIDEO_PARSER EXTRACT_EXTRADATA_BSF) += fate-mxf-eia608-open-gop
fate-mxf-eia608-open-gop: tests/data/fate/mxf-open-gop.mxf
fate-mxf-eia608-open-gop: CMD = transcode mxf $(TARGET_PATH)/tests/data/fate/mxf-open-gop.mxf mxf "-map 0:v -map 1:s -c copy" "-map 0 -c copy" "-show_entries format=duration" "-ss 59 -i $(TARGET_SAMPLES)/sub/witch.scc" "" "-ss 0.4004"

FATE_MXF-$(call DEMMUX, MXF, MXF_OPATOM, MPEGVIDEO_PARSER MPEG2VIDEO_DECODER) += fate-mxf-opatom-user-comments
fate-mxf-opatom-user-comments: CMD = md5 -y -i $(TARGET_SAMPLES)/mxf/Sony-00001.mxf -an -vcodec copy -metadata "comment_test=value" -fflags +bitexact -f mxf_opatom

# Tests remuxing DV into clip wrapped OPAtom.
FATE_MXF-$(call REMUX, MXF_OPATOM MXF, DVVIDEO_DECODER) += fate-mxf-remux-opatom-dv25
fate-mxf-remux-opatom-dv25: CMD = transcode mxf $(TARGET_SAMPLES)/mxf/Avid-00005.mxf mxf_opatom "-map 0:v -c copy" "-c copy"

# Interlaced ProRes BFF on a 625 line raster: DisplayF2Offset -1, read from the descriptor.
MXF_PRORES_DEPS = FFMPEG FFPROBE RAWVIDEO_DEMUXER RAWVIDEO_DECODER SCALE_FILTER FORMAT_FILTER SETFIELD_FILTER
FATE_MXF_PRORES_FIELDS-$(call TRANSCODE, PRORES, MXF, $(MXF_PRORES_DEPS)) += fate-mxf-prores-bff
fate-mxf-prores-bff: CMD = transcode "rawvideo -s 352x288 -pix_fmt yuv420p" tests/data/vsynth1.yuv mxf \
    "-frames:v 2 -vf scale=720:576,format=yuv422p10,setfield=bff -c:v prores -flags +ildct" "-c copy" "-nofind_stream_info -show_entries stream=field_order"
$(FATE_MXF_PRORES_FIELDS-yes): tests/data/vsynth1.yuv

# The stored FFV1 raster retains its field order without an interface line map.
FATE_MXF_FFV1-$(call ENCDEC, FFV1, MXF, FFMPEG FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER \
    TESTSRC2_FILTER SETFIELD_FILTER) += fate-mxf-ffv1-no-line-map
fate-mxf-ffv1-no-line-map: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -f lavfi -i testsrc2=size=640x486:rate=25,setfield=tff -frames:v 1 -c:v ffv1 -level 1 -threads 1 -flags +bitexact -fflags +bitexact -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -bitexact -v error -fflags +noparse+nofillin -show_entries stream=field_order:frame=interlaced_frame,top_field_first -of compact" mxf && mxf_video_line_map "$$tmpfile"

FATE_FFMPEG_FFPROBE += $(FATE_MXF_FFV1-yes)

# Check closing and opening field pairs, then retain the bottom-first order
# of the progressive opener in the mixed HHI sequence.
FATE_MXF_FFMPEG_FFPROBE-$(call ALLYES, FFMPEG FFPROBE FILE_PROTOCOL MPEGVIDEO_DEMUXER \
    MPEGVIDEO_PARSER MPEG2VIDEO_DECODER MXF_MUXER MXF_DEMUXER) += fate-mxf-mpeg2-field-pair
fate-mxf-mpeg2-field-pair: CLEANFILES = tests/data/fate/mxf-mpeg2-progressive-picture.bits
fate-mxf-mpeg2-field-pair: CMD = mxf_field_order stream=field_order:frame=interlaced_frame,top_field_first \
    -f mpegvideo -i "$(TARGET_SAMPLES)/mpeg2/hhi_burst_422_short.bits" -map 0:v -c:v copy && \
    mxf_expected_layout=1 mxf_field_order stream=field_order:frame=interlaced_frame,top_field_first \
    -f mpegvideo -i "$(TARGET_SAMPLES)/mpeg2/sony-ct3.bs" -frames:v 2 -map 0:v -c:v copy && \
    cp "$(SAMPLES)/mpeg2/hhi_burst_422_short.bits" tests/data/fate/mxf-mpeg2-progressive-picture.bits && \
    patch_bytes tests/data/fate/mxf-mpeg2-progressive-picture.bits 175 "\0036\0200" && \
    mxf_expected_layout=1 mxf_field_order stream=field_order:frame=interlaced_frame,top_field_first \
    -f mpegvideo -i "$(TARGET_PATH)/tests/data/fate/mxf-mpeg2-progressive-picture.bits" -map 0:v -c:v copy

# Cover the 486- and 480-line SD maps and unmapped interlaced rasters.
MXF_FIELD_ORDER_ENTRIES = stream=height,field_order:frame=interlaced_frame,top_field_first
MXF_FIELD_ORDER = mxf_field_order $(MXF_FIELD_ORDER_ENTRIES) -f lavfi -i "testsrc=size=$(1):rate=30000/1001,setfield=$(2),format=yuv420p" \
    -frames:v 1 -c:v mpeg2video -flags +ildct+ilme

FATE_MXF_GENERATED_FFPROBE-$(call ENCMUX, MPEG2VIDEO, MXF, FFMPEG FFPROBE LAVFI_INDEV \
    TESTSRC_FILTER SETFIELD_FILTER FORMAT_FILTER SCALE_FILTER WRAPPED_AVFRAME_DECODER \
    MXF_DEMUXER MPEG2VIDEO_DECODER MPEGVIDEO_PARSER FILE_PROTOCOL) += fate-mxf-field-order
fate-mxf-field-order: CMD = $(call MXF_FIELD_ORDER,720x486,tff) && $(call MXF_FIELD_ORDER,720x486,bff) && \
    $(call MXF_FIELD_ORDER,720x480,tff) && $(call MXF_FIELD_ORDER,1280x720,tff) && \
    $(call MXF_FIELD_ORDER,640x360,bff)

MXF_DV_FIELD_ORDER_DEPS = FFMPEG FFPROBE LAVFI_INDEV \
    TESTSRC2_FILTER SETFIELD_FILTER FORMAT_FILTER SCALE_FILTER WRAPPED_AVFRAME_DECODER \
    MXF_DEMUXER DVVIDEO_DECODER FILE_PROTOCOL
FATE_MXF_GENERATED_FFPROBE-$(call ENCMUX, DVVIDEO, MXF, $(MXF_DV_FIELD_ORDER_DEPS)) += fate-mxf-dv-field-order
fate-mxf-dv-field-order: CMD = mxf_field_order $(MXF_FIELD_ORDER_ENTRIES) -f lavfi \
    -i "testsrc2=size=720x480:rate=30000/1001,format=yuv411p,setfield=tff" -frames:v 1 -c:v dvvideo && \
    mxf_field_order $(MXF_FIELD_ORDER_ENTRIES) -f lavfi \
    -i "testsrc2=size=1440x1080:rate=25,format=yuv422p,setfield=prog" -frames:v 1 -c:v dvvideo

FATE_MXF_GENERATED_FFPROBE-$(call ENCMUX, DVVIDEO, MXF, $(MXF_DV_FIELD_ORDER_DEPS) \
    DV_MUXER DV_DEMUXER) += fate-mxf-dv-redundant-control
# Leave the first usable control pack in the second DVCPRO50 DIF channel.
# For IEC DV, the recovered pack signals 14:9 letterbox in a 4:3 raster.
fate-mxf-dv-redundant-control: CLEANFILES = tests/data/fate/mxf-dv-redundant-control.dv
fate-mxf-dv-redundant-control: CMD = ffmpeg -y -f lavfi \
    -i "testsrc2=size=720x480:rate=30000/1001,format=yuv422p,setfield=tff" -frames:v 1 -c:v dvvideo \
    -f dv "$(TARGET_PATH)/tests/data/fate/mxf-dv-redundant-control.dv" && \
    (for off in 453 12248 24453 36248 48453 60248 72453 84248 96453 108248 120453; do \
        patch_bytes tests/data/fate/mxf-dv-redundant-control.dv "$$off" "\0377\0377\0377\0377\0377" || exit 1; \
    done) && \
    mxf_field_order stream=field_order -f dv -i "$(TARGET_PATH)/tests/data/fate/mxf-dv-redundant-control.dv" -map 0:v -c:v copy && \
    ffmpeg -y -f lavfi -i "testsrc2=size=720x576:rate=25,format=yuv420p,setfield=bff" -frames:v 1 -c:v dvvideo \
    -f dv "$(TARGET_PATH)/tests/data/fate/mxf-dv-redundant-control.dv" && \
    patch_bytes tests/data/fate/mxf-dv-redundant-control.dv 453 "\0377\0377\0377\0377\0377" && \
    patch_bytes tests/data/fate/mxf-dv-redundant-control.dv 12250 "\0312\0375" && \
    mxf_field_order stream=display_aspect_ratio -f dv -i "$(TARGET_PATH)/tests/data/fate/mxf-dv-redundant-control.dv" -map 0:v -c:v copy

FATE_MXF_GENERATED_FFPROBE-$(call ALLYES, FFMPEG FFPROBE MXF_MUXER MXF_DEMUXER FILE_PROTOCOL \
    H264_DEMUXER H264_PARSER H264_DECODER) += fate-mxf-avc-field-order
# Progressive 16x32 IDR from x264 fake-interlaced=1:pic-struct=1.
# The SPS allows fields, but pic_struct is 0 and the field POCs agree.
tests/data/mxf-avc-progressive.h264: TAG = GEN
tests/data/mxf-avc-progressive.h264: | tests/data
	$(M){ printf '\000\000\000\001\147\144\000\025\254\331\131\140\042\000\000\003\000\002\000\000\003\000\144\076\054\133\054' && \
	      printf '\000\000\000\001\150\353\343\313\042\300' && \
	      printf '\000\000\000\001\006\001\001\004\200' && \
	      printf '\000\000\000\001\145\210\202\000\025\377\376\366\163\174\012\153\155\257\365\037'; } > $@

# An opening progressive picture does not establish the layout of the track.
tests/data/mxf-avc-mixed.h264: TAG = GEN
tests/data/mxf-avc-mixed.h264: tests/data/mxf-avc-progressive.h264 tests/data/h264-pic-struct-mismatch.h264
	$(M)cat $^ > $@

fate-mxf-avc-field-order: tests/data/h264-pic-struct-mismatch.h264 tests/data/mxf-avc-mixed.h264
# The TFF variant changes delta_pic_order_cnt_bottom from -1 to +1.
fate-mxf-avc-field-order: CLEANFILES = tests/data/fate/mxf-avc-tff.h264
fate-mxf-avc-field-order: CMD = mxf_field_order stream=field_order:frame=interlaced_frame,top_field_first \
    -f h264 -i "$(TARGET_PATH)/tests/data/h264-pic-struct-mismatch.h264" -c:v copy && \
    cp tests/data/h264-pic-struct-mismatch.h264 tests/data/fate/mxf-avc-tff.h264 && \
    patch_bytes tests/data/fate/mxf-avc-tff.h264 53 "\002" && \
    mxf_field_order stream=field_order:frame=interlaced_frame,top_field_first \
    -f h264 -i "$(TARGET_PATH)/tests/data/fate/mxf-avc-tff.h264" -c:v copy && \
    mxf_expected_layout=1 mxf_field_order stream=field_order:frame=interlaced_frame,top_field_first \
    -f h264 -i "$(TARGET_PATH)/tests/data/mxf-avc-mixed.h264" -c:v copy

# 512 lines that are not 720 wide carry no VBI, no display crop, no line map
FATE_MXF_NON_VBI-$(call ENCMUX, MPEG2VIDEO, MXF, FFMPEG COLOR_FILTER FILE_PROTOCOL) += fate-mxf-non-vbi-512
MXF_NON_VBI_ARGS = -filter_complex color=s=512x512:r=25 -frames:v 1 -c:v mpeg2video -threads 1 -dct fastint -flags +bitexact -fflags +bitexact -f mxf
fate-mxf-non-vbi-512: CMD = md5 $(MXF_NON_VBI_ARGS)

# Unknown picture properties require a Closed and Incomplete footer.
FATE_MXF_NON_VBI-$(call ENCMUX, MPEG2VIDEO, MXF, FFMPEG COLOR_FILTER MD5_PROTOCOL) += fate-mxf-non-vbi-512-nonseekable
fate-mxf-non-vbi-512-nonseekable: CMD = md5pipe $(MXF_NON_VBI_ARGS)

FATE_MXF_NON_VBI-$(call ENCMUX, MPEG2VIDEO, MXF, FFMPEG COLOR_FILTER MD5_PROTOCOL FILTER_UNITS_BSF CBS_MPEG2) += fate-mxf-no-gop-header
fate-mxf-no-gop-header: CMD = md5pipe $(MXF_NON_VBI_ARGS) -bsf:v filter_units=remove_types=184

# Drop the first I-frame so two P pictures precede the first closed GOP.
FATE_MXF_NON_VBI-$(call ENCMUX, MPEG2VIDEO, MXF, FFMPEG COLOR_FILTER MD5_PROTOCOL NOISE_BSF) += fate-mxf-leading-p
fate-mxf-leading-p: CMD = md5pipe -filter_complex color=s=64x64:r=25 -frames:v 4 -c:v mpeg2video -threads 1 -dct fastint \
    -flags +bitexact+cgop -sc_threshold 1000000000 -g 3 -bsf:v "noise=drop=not(n)" -fflags +bitexact -f mxf

FATE_MXF_NON_VBI-$(call ENCMUX, FFV1, MXF, LAVFI_INDEV WRAPPED_AVFRAME_DECODER COLOR_FILTER SETSAR_FILTER MD5_PROTOCOL) += fate-mxf-ffv1-no-aspect-nonseekable
fate-mxf-ffv1-no-aspect-nonseekable: CMD = md5pipe -f lavfi -i color=s=720x576:r=25 -vf setsar=0 -frames:v 1 -c:v ffv1 -threads 1 -flags +bitexact -fflags +bitexact -f mxf

FATE_FFMPEG += $(FATE_MXF_NON_VBI-yes)

# Three-component codestreams need the picture descriptor to distinguish
# RGB from YUV 4:4:4.
MXF_JPEG2000_TEST_DEPS = FFMPEG MXF_MUXER LAVFI_INDEV FORMAT_FILTER WRAPPED_AVFRAME_DECODER JPEG2000_ENCODER
FATE_MXF_GENERATED-$(call DEMDEC, MXF, JPEG2000, FFPROBE RGBTESTSRC_FILTER $(MXF_JPEG2000_TEST_DEPS)) += fate-mxf-jpeg2000-rgb
fate-mxf-jpeg2000-rgb: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -noauto_conversion_filters -f lavfi -i rgbtestsrc=s=64x64:r=25,format=rgb24 -frames:v 1 -c:v jpeg2000 -format j2k -pred 1 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -nofind_stream_info -show_entries stream=pix_fmt,color_range -of csv=p=0" mxf
fate-mxf-jpeg2000-rgb: CMP = oneline
fate-mxf-jpeg2000-rgb: REF = rgb24,pc

# Check that the linked subdescriptor supplies layout, profile and coded depth.
MXF_JPEG2000_YUV_DEPS = YUVTESTSRC_FILTER $(MXF_JPEG2000_TEST_DEPS)
MXF_JPEG2000_YUV_FORMAT = yuv444p10$(if $(filter yes,$(HAVE_BIGENDIAN)),be,le)

tests/data/mxf-jpeg2000-yuv444.mxf: TAG = GEN
tests/data/mxf-jpeg2000-yuv444.mxf: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -noauto_conversion_filters -f lavfi \
	    -i yuvtestsrc=s=64x64:r=25,format=$(MXF_JPEG2000_YUV_FORMAT) \
	    -frames:v 1 -c:v jpeg2000 -format j2k -pred 1 -y $(TARGET_PATH)/$@

FATE_MXF_GENERATED-$(call DEMDEC, MXF, JPEG2000, FFPROBE $(MXF_JPEG2000_YUV_DEPS)) += fate-mxf-jpeg2000-yuv444
fate-mxf-jpeg2000-yuv444: tests/data/mxf-jpeg2000-yuv444.mxf
fate-mxf-jpeg2000-yuv444: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -v error -bitexact -nofind_stream_info \
    -show_entries stream=profile,pix_fmt,bits_per_raw_sample -of csv=p=0 $(TARGET_PATH)/tests/data/mxf-jpeg2000-yuv444.mxf
fate-mxf-jpeg2000-yuv444: CMP = oneline
fate-mxf-jpeg2000-yuv444: REF = 0,yuv444p10,10

FATE_MXF_GENERATED_FFMPEG-$(call DEMDEC, MXF, JPEG2000, $(MXF_JPEG2000_YUV_DEPS) RAWVIDEO_ENCODER CRC_MUXER PIPE_PROTOCOL) += fate-mxf-jpeg2000-yuv444-pixels
fate-mxf-jpeg2000-yuv444-pixels: tests/data/mxf-jpeg2000-yuv444.mxf
fate-mxf-jpeg2000-yuv444-pixels: CMD = crc -noauto_conversion_filters -i $(TARGET_PATH)/tests/data/mxf-jpeg2000-yuv444.mxf -c:v rawvideo
fate-mxf-jpeg2000-yuv444-pixels: CMP = oneline
fate-mxf-jpeg2000-yuv444-pixels: REF = CRC=$(if $(filter yes,$(HAVE_BIGENDIAN)),0xfe2bd86a,0x26a3d86a)

FATE_FFMPEG += $(FATE_MXF_GENERATED_FFMPEG-yes)
FATE_FFMPEG_FFPROBE += $(FATE_MXF_GENERATED-yes)

FATE_SAMPLES_FFMPEG += $(FATE_MXF-yes)
FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_MXF_FFMPEG_FFPROBE-yes)
FATE_SAMPLES_FFPROBE += $(FATE_MXF_PROBE-yes)
FATE_FFMPEG_FFPROBE += $(FATE_MXF_PRORES_FIELDS-yes) $(FATE_MXF_GENERATED_FFPROBE-yes)

# Cross the 64 KiB IndexEntryArray limit, so that the index table is split.
FATE_MXF_INDEX-$(call ENCMUX, MPEG2VIDEO, MXF_OPATOM, COLOR_FILTER FILE_PROTOCOL) += fate-mxf-opatom-index-segments
fate-mxf-opatom-index-segments: CMD = md5 -filter_complex color=s=64x64:r=25 -frames:v 6000 -c:v mpeg2video -g 12 -bf 2 -threads 1 -dct fastint -flags +bitexact -fflags +bitexact -f mxf_opatom

# Elements without captions and without ANC packets, then a CDP with a time code
# after another ANC packet.
FATE_MXF_INDEX-$(call REMUX, MXF, TESTSRC2_FILTER FORMAT_FILTER DVVIDEO_ENCODER MCC_DEMUXER) += fate-mxf-eia608-extract
fate-mxf-eia608-extract: tests/data/mxf-cdp.mcc
fate-mxf-eia608-extract: CMD = transcode "mcc -eia608_extract 0" tests/data/mxf-cdp.mcc mxf \
    "-filter_complex testsrc2=s=720x480:r=30000/1001:d=0.1001,format=yuv411p[v] -map [v] -map 0:d -c:v dvvideo -c:d copy" \
    "-map 0:s -c copy" "" "" "-eia608_extract 1"

FATE_FFMPEG += $(FATE_MXF_INDEX-yes)

# DV CBE with PCM alternating 1602 and 1601 samples at 30000/1001 and
# 136, 492 and 2 byte ANC packets keeps a constant edit unit byte count.
FATE_MXF_INDEX_FFPROBE-$(call REMUX, MXF, TESTSRC2_FILTER FORMAT_FILTER ANULLSRC_FILTER DVVIDEO_ENCODER PCM_S24LE_ENCODER \
                                          PCM_RECHUNK_BSF MCC_DEMUXER) += fate-mxf-pcm-anc-cbe
tests/data/mxf-anc.mcc tests/data/mxf-cdp.mcc: TAG = COPY
tests/data/mxf-anc.mcc tests/data/mxf-cdp.mcc: tests/data/%: $(SRC_PATH)/tests/% | tests/data
	$(M)cp $< $@

fate-mxf-pcm-anc-cbe: tests/data/mxf-anc.mcc
fate-mxf-pcm-anc-cbe: CMD = transcode "mcc -eia608_extract 0" tests/data/mxf-anc.mcc mxf \
    "-filter_complex testsrc2=s=720x480:r=30000/1001:d=0.1001,format=yuv411p[v];anullsrc=r=48000:cl=5.0:d=0.1001[a] \
     -map [v] -map [a] -map 0:d -c:v dvvideo -c:a pcm_s24le -c:d copy" \
    "-map 0 -c copy" "-show_entries packet=stream_index,pos,size -of compact"

# VBE with 27 channel s16 PCM at 30000/1001: the 1601 sample elements are padded
# so the delta of the next track is constant, and the 1602 sample KLV, which ends
# on the KAG, keeps its fill, ST 379-2 8.3.
FATE_MXF_INDEX_FFPROBE-$(call REMUX, MXF, LAVFI_INDEV TESTSRC2_FILTER ANULLSRC_FILTER AFORMAT_FILTER ARESAMPLE_FILTER \
                                          WRAPPED_AVFRAME_DECODER PCM_U8_DECODER PCM_S16LE_ENCODER PCM_RECHUNK_BSF MPEG2VIDEO_ENCODER \
                                          MPEGVIDEO_PARSER EXTRACT_EXTRADATA_BSF) += fate-mxf-vbe-fill-audio
fate-mxf-vbe-fill-audio: CMD = transcode lavfi "testsrc2=s=128x96:r=30000/1001[out0];anullsrc=r=48000:cl=27C,aformat=sample_fmts=u8[out1];anullsrc=r=48000:cl=mono,aformat=sample_fmts=u8[out2]" mxf "-map 0 -c:v mpeg2video -g 0 -q:v 29 -af aresample=osf=s16 -c:a pcm_s16le -t 0.1001" "-map 0 -c copy" "-show_entries packet=stream_index,pos,size -print_format compact"

FATE_FFMPEG_FFPROBE += $(FATE_MXF_INDEX_FFPROBE-yes)

fate-mxf: $(if $(CONFIG_FFMPEG),$(FATE_MXF-yes) $(FATE_MXF_INDEX-yes) $(FATE_MXF_NON_VBI-yes) $(FATE_MXF_GENERATED_FFMPEG-yes))
fate-mxf: $(if $(CONFIG_FFPROBE),$(FATE_MXF_PROBE-yes))
fate-mxf: $(if $(call ALLYES, FFMPEG FFPROBE),$(FATE_MXF_GENERATED-yes) \
              $(FATE_MXF_FFMPEG_FFPROBE-yes) $(FATE_MXF_INDEX_FFPROBE-yes) $(FATE_MXF_PRORES_FIELDS-yes) \
              $(FATE_MXF_GENERATED_FFPROBE-yes) $(FATE_MXF_FFV1-yes))

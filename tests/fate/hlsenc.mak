tests/data/live_no_endlist.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -f lavfi -v verbose -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=20" -f hls -hls_time 3 -map 0 \
        -hls_flags omit_endlist -codec:a mp2fixed -hls_segment_filename $(TARGET_PATH)/tests/data/live_no_endlist_%03d.ts \
        $(TARGET_PATH)/tests/data/live_no_endlist.m3u8 2>/dev/null

FATE_HLSENC-$(call FILTERDEMDECENCMUX, HDCD AEVALSRC ARESAMPLE, HLS MPEGTS, MP2 PCM_F64LE, MP2FIXED PCM_S24LE, HLS MPEGTS PCM_S24LE, LAVFI_INDEV) += fate-hls-live-no-endlist
fate-hls-live-no-endlist: tests/data/live_no_endlist.m3u8
fate-hls-live-no-endlist: CLEANFILES = tests/data/live_no_endlist.m3u8 tests/data/live_no_endlist_*.ts
fate-hls-live-no-endlist: SRC = $(TARGET_PATH)/tests/data/live_no_endlist.m3u8
fate-hls-live-no-endlist: CMD = md5 -i $(SRC) -af hdcd=process_stereo=false -t 6 -f s24le
fate-hls-live-no-endlist: CMP = oneline
fate-hls-live-no-endlist: REF = d41d8cd98f00b204e9800998ecf8427e

tests/data/event_no_endlist.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -f lavfi -v verbose -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=20" -f hls -hls_time 3 -map 0 \
        -hls_playlist_type event -hls_flags omit_endlist -hls_list_size 0 -codec:a mp2fixed \
        -hls_segment_filename $(TARGET_PATH)/tests/data/event_no_endlist_%03d.ts \
        $(TARGET_PATH)/tests/data/event_no_endlist.m3u8 2>/dev/null

FATE_HLSENC-$(call FILTERDEMDECENCMUX, HDCD AEVALSRC ARESAMPLE, HLS MPEGTS, MP2 PCM_F64LE, MP2FIXED PCM_S24LE, HLS MPEGTS PCM_S24LE, LAVFI_INDEV) += fate-hls-event-no-endlist
fate-hls-event-no-endlist: tests/data/event_no_endlist.m3u8
fate-hls-event-no-endlist: CLEANFILES = tests/data/event_no_endlist.m3u8 tests/data/event_no_endlist_*.ts
fate-hls-event-no-endlist: SRC = $(TARGET_PATH)/tests/data/event_no_endlist.m3u8
fate-hls-event-no-endlist: CMD = md5 -ss 3 -i $(SRC) -af hdcd=process_stereo=false -t 3 -f s24le
fate-hls-event-no-endlist: CMP = oneline
fate-hls-event-no-endlist: REF = d9cd56b6aaebf67a52a63dd44ec5b085

tests/data/live_last_endlist.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -f lavfi -v verbose -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=20" -f hls -hls_time 3 -map 0 \
        -codec:a mp2fixed -hls_segment_filename $(TARGET_PATH)/tests/data/live_last_endlist_%03d.ts \
        $(TARGET_PATH)/tests/data/live_last_endlist.m3u8 2>/dev/null

FATE_HLSENC-$(call FILTERDEMDECENCMUX, HDCD AEVALSRC ARESAMPLE, HLS MPEGTS, MP2 PCM_F64LE, MP2FIXED PCM_S24LE, HLS MPEGTS PCM_S24LE, LAVFI_INDEV) += fate-hls-live-last-endlist
fate-hls-live-last-endlist: tests/data/live_last_endlist.m3u8
fate-hls-live-last-endlist: CLEANFILES = tests/data/live_last_endlist.m3u8 tests/data/live_last_endlist_*.ts
fate-hls-live-last-endlist: SRC = $(TARGET_PATH)/tests/data/live_last_endlist.m3u8
fate-hls-live-last-endlist: CMD = md5 -i $(SRC) -af hdcd=process_stereo=false -t 6 -f s24le
fate-hls-live-last-endlist: CMP = oneline
fate-hls-live-last-endlist: REF = 2ca8567092dcf01e37bedd50454d1ab7


tests/data/live_endlist.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -f lavfi -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=20" -f hls -hls_time 3 -map 0 \
        -hls_list_size 0 -codec:a mp2fixed -hls_segment_filename $(TARGET_PATH)/tests/data/live_endlist_%d.ts \
        $(TARGET_PATH)/tests/data/live_endlist.m3u8 2>/dev/null

FATE_HLSENC-$(call FILTERDEMDECENCMUX, HDCD AEVALSRC ARESAMPLE, HLS MPEGTS, MP2 PCM_F64LE, MP2FIXED PCM_S24LE, HLS MPEGTS PCM_S24LE, LAVFI_INDEV ) += fate-hls-live-endlist
fate-hls-live-endlist: tests/data/live_endlist.m3u8
fate-hls-live-endlist: CLEANFILES = tests/data/live_endlist.m3u8 tests/data/live_endlist_*.ts
fate-hls-live-endlist: SRC = $(TARGET_PATH)/tests/data/live_endlist.m3u8
fate-hls-live-endlist: CMD = md5 -i $(SRC) -af hdcd=process_stereo=false -t 20 -f s24le
fate-hls-live-endlist: CMP = oneline
fate-hls-live-endlist: REF = e189ce781d9c87882f58e3929455167b

tests/data/hls_segment_size.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=20" -f hls -hls_segment_size 300000 -map 0 \
	-hls_list_size 0 -codec:a mp2fixed -hls_segment_filename $(TARGET_PATH)/tests/data/hls_segment_size_%d.ts \
	$(TARGET_PATH)/tests/data/hls_segment_size.m3u8 2>/dev/null

FATE_HLSENC-$(call FILTERDEMDECENCMUX, AEVALSRC ARESAMPLE, HLS MPEGTS, MP2 PCM_F64LE, MP2FIXED, HLS MPEGTS, LAVFI_INDEV) += fate-hls-segment-size
fate-hls-segment-size: tests/data/hls_segment_size.m3u8
fate-hls-segment-size: CLEANFILES = tests/data/hls_segment_size.m3u8 tests/data/hls_segment_size_*.ts
fate-hls-segment-size: CMD = framecrc -auto_conversion_filters -flags +bitexact -i $(TARGET_PATH)/tests/data/hls_segment_size.m3u8 -vf setpts=N*23

tests/data/hls_segment_single.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=20" -f hls -hls_flags single_file -map 0 \
	-hls_list_size 0 -codec:a mp2fixed -hls_segment_filename $(TARGET_PATH)/tests/data/hls_segment_single.ts \
	$(TARGET_PATH)/tests/data/hls_segment_single.m3u8 2>/dev/null

FATE_HLSENC-$(call FILTERDEMDECENCMUX, AEVALSRC ARESAMPLE, HLS MPEGTS, MP2 PCM_F64LE, MP2FIXED, HLS MPEGTS, LAVFI_INDEV) += fate-hls-segment-single
fate-hls-segment-single: tests/data/hls_segment_single.m3u8
fate-hls-segment-single: CLEANFILES = tests/data/hls_segment_single.m3u8 tests/data/hls_segment_single.ts
fate-hls-segment-single: CMD = framecrc -auto_conversion_filters -flags +bitexact -i $(TARGET_PATH)/tests/data/hls_segment_single.m3u8 -vf setpts=N*23

tests/data/hls_init_time.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=11" -f hls -hls_init_time 1 -hls_time 3 -map 0 \
	-hls_list_size 5 -codec:a mp2fixed -hls_segment_filename $(TARGET_PATH)/tests/data/hls_init_time_%d.ts \
	$(TARGET_PATH)/tests/data/hls_init_time.m3u8 2>/dev/null

FATE_HLSENC-$(call FILTERDEMDECENCMUX, AEVALSRC ARESAMPLE, HLS MPEGTS, MP2 PCM_F64LE, MP2FIXED, HLS MPEGTS, LAVFI_INDEV) += fate-hls-init-time
fate-hls-init-time: tests/data/hls_init_time.m3u8
fate-hls-init-time: CLEANFILES = tests/data/hls_init_time.m3u8 tests/data/hls_init_time_*.ts
fate-hls-init-time: CMD = framecrc -auto_conversion_filters -flags +bitexact -i $(TARGET_PATH)/tests/data/hls_init_time.m3u8 -vf setpts=N*23

tests/data/hls_list_size.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=20" -f hls -hls_time 4 -map 0 \
	-hls_list_size 4 -codec:a mp2fixed -hls_segment_filename $(TARGET_PATH)/tests/data/hls_list_size_%d.ts \
	$(TARGET_PATH)/tests/data/hls_list_size.m3u8 2>/dev/null

FATE_HLSENC-$(call FILTERDEMDECENCMUX, AEVALSRC ARESAMPLE, HLS MPEGTS, MP2 PCM_F64LE, MP2FIXED, HLS MPEGTS, LAVFI_INDEV) += fate-hls-list-size
fate-hls-list-size: tests/data/hls_list_size.m3u8
fate-hls-list-size: CLEANFILES = tests/data/hls_list_size.m3u8 tests/data/hls_list_size_*.ts
fate-hls-list-size: CMD = framecrc -auto_conversion_filters -flags +bitexact -i $(TARGET_PATH)/tests/data/hls_list_size.m3u8 -vf setpts=N*23

tests/data/hls_fmp4.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -re -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=5" -map 0 -codec:a mp2fixed \
	-hls_segment_type mpegts -hls_fmp4_init_filename now.mp4 -hls_list_size 0 \
	-hls_time 1 -hls_segment_filename "$(TARGET_PATH)/tests/data/hls_fmp4_%d.m4s" \
	$(TARGET_PATH)/tests/data/hls_fmp4.m3u8 2>/dev/null

FATE_HLSENC-$(call FILTERDEMDECENCMUX, AEVALSRC ARESAMPLE, HLS MPEGTS, MP2 PCM_F64LE, MP2FIXED, HLS MPEGTS, LAVFI_INDEV) += fate-hls-fmp4
fate-hls-fmp4: tests/data/hls_fmp4.m3u8
fate-hls-fmp4: CLEANFILES = tests/data/hls_fmp4.m3u8 tests/data/hls_fmp4_[0-9]*.m4s
fate-hls-fmp4: CMD = framecrc -auto_conversion_filters -flags +bitexact -i $(TARGET_PATH)/tests/data/hls_fmp4.m3u8 -vf setpts=N*23

tests/data/hls_fmp4_ac3.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-stream_loop 4 -i $(TARGET_SAMPLES)/ac3/monsters_inc_5.1_448_small.ac3 -c copy -map 0 \
	-hls_segment_type fmp4 -hls_fmp4_init_filename now_ac3.mp4 -hls_list_size 0 \
	-hls_time 2 -hls_segment_filename "$(TARGET_PATH)/tests/data/hls_fmp4_ac3_%d.m4s" \
	$(TARGET_PATH)/tests/data/hls_fmp4_ac3.m3u8 2>/dev/null

FATE_HLSENC-yes := $(if $(call FRAMECRC), $(FATE_HLSENC-yes))

FATE_HLSENC_PROBE-$(call DEMMUX, HLS AC3, HLS MP4, AC3_DECODER) += fate-hls-fmp4_ac3
fate-hls-fmp4_ac3: tests/data/hls_fmp4_ac3.m3u8
fate-hls-fmp4_ac3: CLEANFILES = tests/data/hls_fmp4_ac3.m3u8 tests/data/hls_fmp4_ac3_*.m4s tests/data/now_ac3.mp4
fate-hls-fmp4_ac3: CMD = probeaudiostream $(TARGET_PATH)/tests/data/now_ac3.mp4


tests/data/hls_cmfa.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-i $(TARGET_SAMPLES)/aac/al06_44.mp4 -c copy -map 0 \
	-hls_segment_type fmp4 -hls_fmp4_init_filename now.cmfa -hls_list_size 0 \
	-hls_time 1 -hls_segment_filename "$(TARGET_PATH)/tests/data/hls_fmp4_%d.cmfa" \
	-t 1 $(TARGET_PATH)/tests/data/hls_cmfa.m3u8 2>/dev/null

FATE_HLSENC-yes := $(if $(call FRAMECRC), $(FATE_HLSENC-yes))

FATE_HLSENC_PROBE-$(call FRAMECRC, HLS) += fate-hls-cmfa
fate-hls-cmfa: tests/data/hls_cmfa.m3u8
fate-hls-cmfa: CLEANFILES = tests/data/hls_cmfa.m3u8 tests/data/hls_fmp4_[0-9]*.cmfa tests/data/now.cmfa
fate-hls-cmfa: CMD = framecrc -i $(TARGET_PATH)/tests/data/hls_cmfa.m3u8 -c copy

tests/data/hls_fmp4_eac3_tail.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -y \
	    -i $(TARGET_SAMPLES)/eac3/serenity_english_5.1_1536_small.eac3 -frames:a 23 -c copy -bitexact \
	    -hls_time 0.03 -hls_segment_type fmp4 -hls_flags single_file \
	    -hls_segment_filename $(TARGET_PATH)/tests/data/hls_fmp4_eac3_tail.mp4 \
	    $(TARGET_PATH)/$@

FATE_HLSENC-$(call ALLYES, EAC3_DEMUXER AC3_PARSER HLS_MUXER MP4_MUXER FILE_PROTOCOL) += fate-hls-fmp4-eac3-tail
fate-hls-fmp4-eac3-tail: tests/data/hls_fmp4_eac3_tail.m3u8
fate-hls-fmp4-eac3-tail: CLEANFILES = tests/data/hls_fmp4_eac3_tail.m3u8 tests/data/hls_fmp4_eac3_tail.mp4
fate-hls-fmp4-eac3-tail: CMD = sed -n -e /^\#EXTINF:/p -e /^\#EXT-X-BYTERANGE:/p $(TARGET_PATH)/tests/data/hls_fmp4_eac3_tail.m3u8
fate-hls-fmp4-eac3-tail: CMP = diff

# With only a partial E-AC-3 aggregate, the delayed moov must still include
# the audio track's leading edit.
HLS_FMP4_EAC3_LATE = tests/data/hls_fmp4_eac3_late
$(HLS_FMP4_EAC3_LATE).m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -y \
	    -i $(TARGET_SAMPLES)/mpeg4/fragmented.mp4 \
	    -itsoffset 1 -t 1.026 -i $(TARGET_SAMPLES)/eac3/serenity_english_5.1_1536_small.eac3 \
	    -map 0:v -map 1:a -c copy -hls_time 20 -hls_segment_type fmp4 -hls_flags single_file $(TARGET_PATH)/$@

FATE_HLSENC_PROBE-$(call ALLYES, FFMPEG FFPROBE HLS_DEMUXER MOV_DEMUXER EAC3_DEMUXER AC3_PARSER HLS_MUXER MP4_MUXER FILE_PROTOCOL) += fate-hls-fmp4-eac3-late
fate-hls-fmp4-eac3-late: $(HLS_FMP4_EAC3_LATE).m3u8
fate-hls-fmp4-eac3-late: CLEANFILES = $(addprefix $(HLS_FMP4_EAC3_LATE).,m3u8 m4s)
fate-hls-fmp4-eac3-late: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -v error -select_streams a -show_entries packet=pts -of csv=p=0 $(TARGET_PATH)/$(HLS_FMP4_EAC3_LATE).m3u8

# Whole-file MOV rewrites cannot run on a buffer holding just one segment.
HLS_FMP4_REWRITES = tests/data/hls_fmp4_global_sidx.m3u8 tests/data/hls_fmp4_hybrid_fragmented.m3u8
$(HLS_FMP4_REWRITES): ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -y \
	    -i $(TARGET_SAMPLES)/gapless/102400samples_qt-lc-aac.m4a -c:a copy -bitexact \
	    -hls_time 1 -hls_segment_type fmp4 \
	    -hls_segment_options movflags=+$(patsubst hls_fmp4_%,%,$(@F:.m3u8=)) \
	    $(if $(findstring hybrid_fragmented,$@),-hls_flags single_file -hls_segment_filename $(TARGET_PATH)/$(@:.m3u8=.mp4),-hls_fmp4_init_filename hls_fmp4_global_sidx.mp4) \
	    $(TARGET_PATH)/$@

FATE_HLSENC_PROBE-$(call ALLYES, FFMPEG FFPROBE HLS_DEMUXER MOV_DEMUXER HLS_MUXER MP4_MUXER FILE_PROTOCOL) += fate-hls-fmp4-movflags
fate-hls-fmp4-movflags: $(HLS_FMP4_REWRITES)
fate-hls-fmp4-movflags: CLEANFILES = $(HLS_FMP4_REWRITES) $(HLS_FMP4_REWRITES:.m3u8=.mp4) tests/data/hls_fmp4_global_sidx*.m4s
fate-hls-fmp4-movflags: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -v error -count_packets \
    -show_entries stream=nb_read_packets -of default=nw=1 $(TARGET_PATH)/tests/data/hls_fmp4_global_sidx.m3u8 && \
    run ffprobe$(PROGSSUF)$(EXESUF) -v error -count_packets \
    -show_entries stream=nb_read_packets -of default=nw=1 $(TARGET_PATH)/tests/data/hls_fmp4_hybrid_fragmented.m3u8

FATE_HLSENC-$(call ALLYES, MPEGTS_DEMUXER HLS_MUXER MPEGTS_MUXER LAVFI_INDEV SINE_FILTER PCM_S16$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER MP2FIXED_ENCODER FILE_PROTOCOL) += fate-hls-id3-codecs
fate-hls-id3-codecs: CLEANFILES = tests/data/fate/hls-id3-codecs.dir/*
fate-hls-id3-codecs: CMD = mkdir -p tests/data/fate/hls-id3-codecs.dir && \
    ffmpeg -i $(TARGET_SAMPLES)/mpegts/id3.ts -f lavfi -i sine=r=48000:d=1 -map 0 -map 1 -c copy -c:a mp2fixed -f hls -master_pl_name master.m3u8 \
        -y $(TARGET_PATH)/tests/data/fate/hls-id3-codecs.dir/out.m3u8 && \
    grep -o "CODECS=.*" tests/data/fate/hls-id3-codecs.dir/master.m3u8

# Audio frames are encrypted after 16 bytes, and H.264 slices in 16 of every 160
# bytes.
fate-hls-sample-aes-aac: CMD = sample_aes $(SAMPLES)/aac/foo.aac 787 "" "23 352 1 0" "401 384 1 0"
# The other two frames are only there for the parser.
fate-hls-sample-aes-h264: CMD = sample_aes $(SAMPLES)/h264-conformance/SVA_NL2_E.264 2942 "-bsf:v setts=ts=N*48000 -f mpegts" \
    "57 16 12 160" "1919 16 2 160"
FATE_HLS_SAMPLE_AES-$(call FRAMECRC, HLS AAC DATA, AAC, AAC_PARSER DATA_MUXER CRYPTO_PROTOCOL) += fate-hls-sample-aes-aac
FATE_HLS_SAMPLE_AES-$(call FRAMECRC, HLS H264 MPEGTS DATA, H264, H264_PARSER SETTS_BSF MPEGTS_MUXER DATA_MUXER CRYPTO_PROTOCOL) += fate-hls-sample-aes-h264
FATE_HLSENC-yes += $(FATE_HLS_SAMPLE_AES-yes)

FATE_SAMPLES_FFMPEG += $(FATE_HLSENC-yes)
tests/data/hls-fmp4-cbcs.m3u8: TAG = GEN
tests/data/hls-fmp4-cbcs.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -stream_loop 1 -i $(TARGET_SAMPLES)/h264/dts_5frames.mkv -c:v copy \
        -hls_segment_type fmp4 -bitexact \
        -encryption_key 00112233445566778899aabbccddeeff \
        -encryption_kid 102132435465768798a9b8c7d6e5f4a3 \
        -hls_enc true \
        -hls_enc_key_uri hls-fmp4-cbcs.key \
        -hls_enc_key_url $(TARGET_PATH)/tests/data/hls-fmp4-cbcs.key \
        -hls_fmp4_init_filename hls-fmp4-cbcs-init.mp4 \
        -hls_time 0.6 -hls_list_size 0 -f hls \
        $(TARGET_PATH)/tests/data/hls-fmp4-cbcs.m3u8 2>/dev/null

FATE_HLSENC_PROBE-$(call ALLYES, FFMPEG FFPROBE HLS_DEMUXER HLS_MUXER H264_DECODER FRAMECRC_MUXER PIPE_PROTOCOL FILE_PROTOCOL MATROSKA_DEMUXER MP4_MUXER) += fate-hls-fmp4-cbcs
fate-hls-fmp4-cbcs: tests/data/hls-fmp4-cbcs.m3u8
fate-hls-fmp4-cbcs: CLEANFILES = tests/data/hls-fmp4-cbcs.m3u8 tests/data/hls-fmp4-cbcs.key tests/data/hls-fmp4-cbcs.keyinfo tests/data/hls-fmp4-cbcs-init.mp4 tests/data/hls-fmp4-cbcs0.m4s tests/data/hls-fmp4-cbcs1.m4s
# One input loop has five packets. Probe the start of the second fragment, too.
fate-hls-fmp4-cbcs: CMD = grep ^\#EXT-X-KEY: tests/data/hls-fmp4-cbcs.m3u8 && \
    cat tests/data/hls-fmp4-cbcs-init.mp4 tests/data/hls-fmp4-cbcs0.m4s tests/data/hls-fmp4-cbcs1.m4s | \
    run ffprobe$(PROGSSUF)$(EXESUF) -v error -nofind_stream_info -read_intervals %+\#6 \
    -show_data_hash md5 -show_entries packet=data_hash:packet_side_data=side_data_type \
    -of default=nw=1:nk=1 pipe:0 && \
    framecrc -allowed_extensions ALL -i $(TARGET_PATH)/tests/data/hls-fmp4-cbcs.m3u8 -map 0:v -c:v copy

FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_HLSENC_PROBE-yes)

# -- Tests below do not require FATE samples (lavfi-generated input only) --

tests/data/hls_playlist_type_vod.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "testsrc2=size=128x72:rate=1:d=3" -f hls -hls_time 1 -map 0:v \
	-hls_playlist_type vod -hls_list_size 0 -c:v mpeg2video -g 1 \
	-hls_segment_filename $(TARGET_PATH)/tests/data/hls_playlist_type_vod_%d.ts \
	$(TARGET_PATH)/tests/data/hls_playlist_type_vod.m3u8 2>/dev/null

FATE_HLSENC_LAVFI-$(call ALLYES, TESTSRC2_FILTER LAVFI_INDEV MPEG2VIDEO_ENCODER HLS_MUXER MPEGTS_MUXER FILE_PROTOCOL) += fate-hls-playlist-type-vod
fate-hls-playlist-type-vod: tests/data/hls_playlist_type_vod.m3u8
fate-hls-playlist-type-vod: CLEANFILES = tests/data/hls_playlist_type_vod.m3u8 tests/data/hls_playlist_type_vod_*.ts
fate-hls-playlist-type-vod: CMD = sed -n -e /^\#EXT-X-PLAYLIST-TYPE:/p -e /^\#EXT-X-ENDLIST/p $(TARGET_PATH)/tests/data/hls_playlist_type_vod.m3u8
fate-hls-playlist-type-vod: CMP = diff

tests/data/hls_playlist_type_event.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "testsrc2=size=128x72:rate=1:d=3" -f hls -hls_time 1 -map 0:v \
	-hls_playlist_type event -hls_list_size 0 -c:v mpeg2video -g 1 \
	-hls_segment_filename $(TARGET_PATH)/tests/data/hls_playlist_type_event_%d.ts \
	$(TARGET_PATH)/tests/data/hls_playlist_type_event.m3u8 2>/dev/null

FATE_HLSENC_LAVFI-$(call ALLYES, TESTSRC2_FILTER LAVFI_INDEV MPEG2VIDEO_ENCODER HLS_MUXER MPEGTS_MUXER FILE_PROTOCOL) += fate-hls-playlist-type-event
fate-hls-playlist-type-event: tests/data/hls_playlist_type_event.m3u8
fate-hls-playlist-type-event: CLEANFILES = tests/data/hls_playlist_type_event.m3u8 tests/data/hls_playlist_type_event_*.ts
fate-hls-playlist-type-event: CMD = sed -n -e /^\#EXT-X-PLAYLIST-TYPE:/p -e /^\#EXT-X-ENDLIST/p $(TARGET_PATH)/tests/data/hls_playlist_type_event.m3u8
fate-hls-playlist-type-event: CMP = diff

tests/data/hls_round_durations.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "testsrc2=size=128x72:rate=1:d=3" -f hls -hls_time 1 -map 0:v \
	-hls_flags round_durations -hls_list_size 0 -c:v mpeg2video -g 1 \
	-hls_segment_filename $(TARGET_PATH)/tests/data/hls_round_durations_%d.ts \
	$(TARGET_PATH)/tests/data/hls_round_durations.m3u8 2>/dev/null

FATE_HLSENC_LAVFI-$(call ALLYES, TESTSRC2_FILTER LAVFI_INDEV MPEG2VIDEO_ENCODER HLS_MUXER MPEGTS_MUXER FILE_PROTOCOL) += fate-hls-round-durations
fate-hls-round-durations: tests/data/hls_round_durations.m3u8
fate-hls-round-durations: CLEANFILES = tests/data/hls_round_durations.m3u8 tests/data/hls_round_durations_*.ts
fate-hls-round-durations: CMD = sed -n -e /^\#EXTINF:/p $(TARGET_PATH)/tests/data/hls_round_durations.m3u8
fate-hls-round-durations: CMP = diff

tests/data/hls_discont_start.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "testsrc2=size=128x72:rate=1:d=3" -f hls -hls_time 1 -map 0:v \
	-hls_flags discont_start -hls_list_size 0 -c:v mpeg2video -g 1 \
	-hls_segment_filename $(TARGET_PATH)/tests/data/hls_discont_start_%d.ts \
	$(TARGET_PATH)/tests/data/hls_discont_start.m3u8 2>/dev/null

FATE_HLSENC_LAVFI-$(call ALLYES, TESTSRC2_FILTER LAVFI_INDEV MPEG2VIDEO_ENCODER HLS_MUXER MPEGTS_MUXER FILE_PROTOCOL) += fate-hls-discont-start
fate-hls-discont-start: tests/data/hls_discont_start.m3u8
fate-hls-discont-start: CLEANFILES = tests/data/hls_discont_start.m3u8 tests/data/hls_discont_start_*.ts
fate-hls-discont-start: CMD = sed -n -e /^\#EXT-X-DISCONTINUITY/p -e /^\#EXTINF:/p -e /^[^\#]/p $(TARGET_PATH)/tests/data/hls_discont_start.m3u8
fate-hls-discont-start: CMP = diff

tests/data/hls_independent_segments.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "testsrc2=size=128x72:rate=1:d=3" -f hls -hls_time 1 -map 0:v \
	-hls_flags independent_segments -hls_list_size 0 -c:v mpeg2video -g 1 \
	-hls_segment_filename $(TARGET_PATH)/tests/data/hls_independent_segments_%d.ts \
	$(TARGET_PATH)/tests/data/hls_independent_segments.m3u8 2>/dev/null

FATE_HLSENC_LAVFI-$(call ALLYES, TESTSRC2_FILTER LAVFI_INDEV MPEG2VIDEO_ENCODER HLS_MUXER MPEGTS_MUXER FILE_PROTOCOL) += fate-hls-independent-segments
fate-hls-independent-segments: tests/data/hls_independent_segments.m3u8
fate-hls-independent-segments: CLEANFILES = tests/data/hls_independent_segments.m3u8 tests/data/hls_independent_segments_*.ts
fate-hls-independent-segments: CMD = sed -n -e /^\#EXT-X-INDEPENDENT-SEGMENTS/p $(TARGET_PATH)/tests/data/hls_independent_segments.m3u8
fate-hls-independent-segments: CMP = diff

tests/data/hls_start_number.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "testsrc2=size=128x72:rate=1:d=3" -f hls -hls_time 1 -map 0:v \
	-start_number 100 -hls_list_size 0 -c:v mpeg2video -g 1 \
	-hls_segment_filename $(TARGET_PATH)/tests/data/hls_start_number_%d.ts \
	$(TARGET_PATH)/tests/data/hls_start_number.m3u8 2>/dev/null

FATE_HLSENC_LAVFI-$(call ALLYES, TESTSRC2_FILTER LAVFI_INDEV MPEG2VIDEO_ENCODER HLS_MUXER MPEGTS_MUXER FILE_PROTOCOL) += fate-hls-start-number
fate-hls-start-number: tests/data/hls_start_number.m3u8
fate-hls-start-number: CLEANFILES = tests/data/hls_start_number.m3u8 tests/data/hls_start_number_*.ts
fate-hls-start-number: CMD = sed -n -e /^\#EXT-X-MEDIA-SEQUENCE:/p -e /^[^\#]/p $(TARGET_PATH)/tests/data/hls_start_number.m3u8
fate-hls-start-number: CMP = diff

tests/data/hls_iframes_single_mpegts.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "testsrc2=size=128x72:rate=1:d=3" -f hls -hls_time 1 -map 0:v \
	-hls_list_size 0 -c:v mpeg2video -g 1 -bitexact \
	-hls_segment_type mpegts -hls_flags iframes_only+single_file \
	-hls_segment_filename $(TARGET_PATH)/tests/data/hls_iframes_single_mpegts.ts \
	$(TARGET_PATH)/tests/data/hls_iframes_single_mpegts.m3u8 2>/dev/null

FATE_HLSENC_LAVFI-$(call ALLYES, TESTSRC2_FILTER LAVFI_INDEV MPEG2VIDEO_ENCODER HLS_MUXER MPEGTS_MUXER FILE_PROTOCOL) += fate-hls-iframes-single-mpegts
fate-hls-iframes-single-mpegts: tests/data/hls_iframes_single_mpegts.m3u8
fate-hls-iframes-single-mpegts: CLEANFILES = tests/data/hls_iframes_single_mpegts.m3u8 tests/data/hls_iframes_single_mpegts.ts
fate-hls-iframes-single-mpegts: CMD = sed -n -e /^\#EXT-X-BYTERANGE:/p $(TARGET_PATH)/tests/data/hls_iframes_single_mpegts.m3u8
fate-hls-iframes-single-mpegts: CMP = diff

tests/data/hls_iframes_single_fmp4.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "testsrc2=size=128x72:rate=1:d=3" -f hls -hls_time 1 -map 0:v \
	-hls_list_size 0 -c:v mpeg2video -g 1 -bitexact -dct int \
	-hls_segment_type fmp4 -hls_flags iframes_only+single_file \
	-hls_segment_filename $(TARGET_PATH)/tests/data/hls_iframes_single_fmp4.mp4 \
	$(TARGET_PATH)/tests/data/hls_iframes_single_fmp4.m3u8 2>/dev/null

FATE_HLSENC_LAVFI-$(call ALLYES, TESTSRC2_FILTER LAVFI_INDEV MPEG2VIDEO_ENCODER HLS_MUXER MOV_MUXER FILE_PROTOCOL) += fate-hls-iframes-single-fmp4
fate-hls-iframes-single-fmp4: tests/data/hls_iframes_single_fmp4.m3u8
fate-hls-iframes-single-fmp4: CLEANFILES = tests/data/hls_iframes_single_fmp4.m3u8 tests/data/hls_iframes_single_fmp4.mp4
fate-hls-iframes-single-fmp4: CMD = sed -n -e /^\#EXT-X-MAP:/p -e /^\#EXT-X-BYTERANGE:/p $(TARGET_PATH)/tests/data/hls_iframes_single_fmp4.m3u8
fate-hls-iframes-single-fmp4: CMP = diff

tests/data/hls_fmp4_big_init.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-filter_complex "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=2:s=16000,asplit=100" \
	-codec:a mp2fixed -b:a 8k -bitexact -f hls -hls_time 1 -hls_list_size 0 \
	-hls_segment_type fmp4 -hls_fmp4_init_filename hls_fmp4_big_init.mp4 \
	-hls_segment_filename $(TARGET_PATH)/tests/data/hls_fmp4_big_init_%d.m4s \
	$(TARGET_PATH)/tests/data/hls_fmp4_big_init.m3u8 2>/dev/null

FATE_HLSENC_LAVFI-$(call ALLYES, AEVALSRC_FILTER ASPLIT_FILTER ARESAMPLE_FILTER MP2FIXED_ENCODER HLS_MUXER MP4_MUXER HLS_DEMUXER MOV_DEMUXER FILE_PROTOCOL) += fate-hls-fmp4-big-init
fate-hls-fmp4-big-init: tests/data/hls_fmp4_big_init.m3u8
fate-hls-fmp4-big-init: CLEANFILES = tests/data/hls_fmp4_big_init.m3u8 tests/data/hls_fmp4_big_init.mp4 tests/data/hls_fmp4_big_init_*.m4s
fate-hls-fmp4-big-init: CMD = framecrc -i $(TARGET_PATH)/tests/data/hls_fmp4_big_init.m3u8 -map 0:a:99 -c copy

# Regression test for cross-stream pacing with output -ss. The transcoded
# video's timestamps are rebased before the scheduler observes them, whereas
# copied audio is rebased by of_streamcopy() after the scheduler observes it.
# Comparing these different timelines can starve audio in early HLS segments.
tests/data/hls_sched_v.mkv: TAG = GEN
tests/data/hls_sched_v.mkv: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-filter_complex "testsrc2=size=128x72:rate=24:d=180" \
	-c:v mpeg4 -g 500 -flags +bitexact \
	-an -y $(TARGET_PATH)/tests/data/hls_sched_v.mkv 2>/dev/null

tests/data/hls_sched_a.mka: TAG = GEN
tests/data/hls_sched_a.mka: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-filter_complex "aevalsrc=sin(2*PI*440*t):d=180:sample_rate=44100" \
	-c:a mp2fixed -b:a 128k \
	-vn -y $(TARGET_PATH)/tests/data/hls_sched_a.mka 2>/dev/null

tests/data/hls_sched_extaudio.m3u8: TAG = GEN
tests/data/hls_sched_extaudio.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) tests/data/hls_sched_v.mkv tests/data/hls_sched_a.mka | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-ss 120 -noaccurate_seek -i $(TARGET_PATH)/tests/data/hls_sched_v.mkv \
	-ss 120 -noaccurate_seek -i $(TARGET_PATH)/tests/data/hls_sched_a.mka \
	-ss 120 -map 0:v -map 1:a -c:v mpeg2video -flags +bitexact \
	-c:a copy -copyts -avoid_negative_ts disabled \
	-f hls -hls_time 2 -hls_list_size 0 \
	-hls_segment_filename $(TARGET_PATH)/tests/data/hls_sched_extaudio_%d.ts \
	$(TARGET_PATH)/tests/data/hls_sched_extaudio.m3u8 2>/dev/null

FATE_HLSENC_FFMPEG_FFPROBE-$(call ALLYES, TESTSRC2_FILTER AEVALSRC_FILTER ARESAMPLE_FILTER \
    MPEG4_ENCODER MPEG2VIDEO_ENCODER MP2FIXED_ENCODER \
    MPEG4_DECODER MPEG2VIDEO_DECODER MP2_DECODER \
    MPEG4VIDEO_PARSER MPEGVIDEO_PARSER MPEGAUDIO_PARSER \
    MATROSKA_MUXER MATROSKA_AUDIO_MUXER MATROSKA_DEMUXER MPEGTS_DEMUXER \
    HLS_MUXER MPEGTS_MUXER FILE_PROTOCOL) += fate-hls-sched-extaudio
fate-hls-sched-extaudio: tests/data/hls_sched_extaudio.m3u8
fate-hls-sched-extaudio: CLEANFILES = tests/data/hls_sched_extaudio.m3u8 tests/data/hls_sched_extaudio_*.ts tests/data/hls_sched_v.mkv tests/data/hls_sched_a.mka
# Probe the first HLS segment's audio stream parameters. Without the fix,
# audio is starved during the segment's window and only sample_rate=0,
# channels=0 are reported (the MPEG-TS PSI declares the codec but no audio
# packets are present). With the fix, audio reaches the segment in time.
fate-hls-sched-extaudio: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -bitexact -threads $(THREADS) \
    -analyzeduration 10000000 -probesize 10000000 \
    -show_entries stream=codec_type,codec_name,sample_rate,channels \
    -print_format default=nw=1 \
    $(TARGET_PATH)/tests/data/hls_sched_extaudio_0.ts
fate-hls-sched-extaudio: CMP = diff

# Keyframes inside an HLS segment must not become part of EXT-X-MAP.
# A segment longer than the input exercises initialization in the trailer.
tests/data/hls_fmp4_frag_keyframe.m3u8 tests/data/hls_fmp4_frag_keyframe_short.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "testsrc2=size=128x72:rate=2:d=3" -map 0:v \
	-c:v mpeg2video -g 1 -bitexact -dct int -f hls \
	-hls_time $(if $(findstring short,$@),10,2) -hls_list_size 0 \
	-hls_segment_type fmp4 -hls_flags single_file \
	-hls_segment_options movflags=+cmaf+frag_keyframe \
	-hls_segment_filename $(TARGET_PATH)/$(@:.m3u8=.mp4) \
	$(TARGET_PATH)/$@ 2>/dev/null

FATE_HLSENC_LAVFI-$(call ALLYES, TESTSRC2_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER MPEG2VIDEO_ENCODER HLS_MUXER MP4_MUXER FILE_PROTOCOL) += fate-hls-fmp4-frag-keyframe fate-hls-fmp4-frag-keyframe-short
fate-hls-fmp4-frag-keyframe: tests/data/hls_fmp4_frag_keyframe.m3u8
fate-hls-fmp4-frag-keyframe: CLEANFILES = tests/data/hls_fmp4_frag_keyframe.m3u8 tests/data/hls_fmp4_frag_keyframe.mp4
fate-hls-fmp4-frag-keyframe: CMD = sed -n -e /^\#EXT-X-MAP:/p -e /^\#EXT-X-BYTERANGE:/p $(TARGET_PATH)/tests/data/hls_fmp4_frag_keyframe.m3u8
fate-hls-fmp4-frag-keyframe: CMP = diff

fate-hls-fmp4-frag-keyframe-short: tests/data/hls_fmp4_frag_keyframe_short.m3u8
fate-hls-fmp4-frag-keyframe-short: CLEANFILES = tests/data/hls_fmp4_frag_keyframe_short.m3u8 tests/data/hls_fmp4_frag_keyframe_short.mp4
fate-hls-fmp4-frag-keyframe-short: CMD = sed -n -e /^\#EXT-X-MAP:/p -e /^\#EXT-X-BYTERANGE:/p $(TARGET_PATH)/tests/data/hls_fmp4_frag_keyframe_short.m3u8
fate-hls-fmp4-frag-keyframe-short: CMP = diff

# Local sidx makes MOV retime the opener to the previous indexed endpoint.
# The playlist must use the same boundary, not count the incoming PTS gap twice.
tests/data/hls_fmp4_aac_indexed_cut.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -y \
	    -filter_complex sine=d=0.09288 -c:a aac -bitexact \
	    -bsf:a "setts=dts=N*1024:pts=(N+2*gte(N\,2))*1024:duration=1024" \
	    -hls_time 0.05 -hls_segment_type fmp4 -hls_flags single_file \
	    -hls_segment_filename $(TARGET_PATH)/$(@:.m3u8=.mp4) $(TARGET_PATH)/$@

fate-hls-fmp4-aac-indexed-cut: tests/data/hls_fmp4_aac_indexed_cut.m3u8
fate-hls-fmp4-aac-indexed-cut: CLEANFILES = tests/data/hls_fmp4_aac_indexed_cut.m3u8 tests/data/hls_fmp4_aac_indexed_cut.mp4
fate-hls-fmp4-aac-indexed-cut: CMD = sed -n -e /^\#EXTINF:/p $(TARGET_PATH)/tests/data/hls_fmp4_aac_indexed_cut.m3u8

# Preserve the next segment's opening PTS when the previous AAC packet
# carries trailing discard.
HLS_FMP4_AAC_CONCAT = tests/data/hls_fmp4_aac_concat_cut
$(HLS_FMP4_AAC_CONCAT).m3u8 $(HLS_FMP4_AAC_CONCAT)_signed_cts.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)printf '%s\n' "file 'file:$(TARGET_SAMPLES)/gapless/102400samples_qt-lc-aac.m4a'" \
	                   "file 'file:$(TARGET_SAMPLES)/gapless/102400samples_qt-lc-aac.m4a'" > $(@:.m3u8=.ffconcat)
	$(Q)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -y \
	    -f concat -safe 0 -i $(TARGET_PATH)/$(@:.m3u8=.ffconcat) -c:a copy -bitexact \
	    -hls_time 2.385 -hls_segment_type fmp4 -hls_flags single_file \
	    $(if $(findstring signed_cts,$@),-hls_segment_options movflags=+negative_cts_offsets) \
	    -hls_segment_filename $(TARGET_PATH)/$(@:.m3u8=.mp4) $(TARGET_PATH)/$@

FATE_HLS_AAC_CONCAT = fate-hls-fmp4-aac-concat-cut fate-hls-fmp4-aac-concat-signed-cts
FATE_HLSENC_PROBE-$(call ALLYES, FFMPEG FFPROBE CONCAT_DEMUXER MOV_DEMUXER HLS_MUXER MP4_MUXER FILE_PROTOCOL) += $(FATE_HLS_AAC_CONCAT)
fate-hls-fmp4-aac-concat-cut: $(HLS_FMP4_AAC_CONCAT).m3u8
fate-hls-fmp4-aac-concat-cut: SRC = $(HLS_FMP4_AAC_CONCAT)
fate-hls-fmp4-aac-concat-signed-cts: $(HLS_FMP4_AAC_CONCAT)_signed_cts.m3u8
fate-hls-fmp4-aac-concat-signed-cts: SRC = $(HLS_FMP4_AAC_CONCAT)_signed_cts
fate-hls-fmp4-aac-concat-signed-cts: REF = $(SRC_PATH)/tests/ref/fate/hls-fmp4-aac-concat-cut
$(FATE_HLS_AAC_CONCAT): CLEANFILES = $(addprefix $(SRC).,ffconcat m3u8 mp4)
$(FATE_HLS_AAC_CONCAT): CMD = sed -n -e /^\#EXTINF:/p $(SRC).m3u8 && \
    run ffprobe$(PROGSSUF)$(EXESUF) -v error -fflags +noparse+nofillin \
        -show_entries packet=pts,dts,pos -of csv=p=0 $(TARGET_PATH)/$(SRC).mp4 | \
    awk -F"[@,]" "NR == FNR { if (/EXT-X-BYTERANGE:/) cut = \$$2 + 0; next } \
        \$$3 + 0 >= cut && ++n <= 2 { print \$$1 \",\" \$$2 }" $(SRC).m3u8 -
tests/data/hls_fmp4_audio_alac.m3u8 tests/data/hls_fmp4_audio_flac.m3u8 tests/data/hls_fmp4_audio_opus.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-f lavfi -i "aevalsrc=sin(2*PI*440*t):s=48000:d=1.2" -map 0:a \
	-c:a $(patsubst hls_fmp4_audio_%.m3u8,%,$(notdir $@)) -strict -2 -bitexact \
	-f hls -hls_time 1 -hls_list_size 0 -hls_playlist_type vod \
	-hls_segment_type fmp4 \
	-hls_fmp4_init_filename $(notdir $(@:.m3u8=_init.mp4)) \
	-master_pl_name $(notdir $(@:.m3u8=_master.m3u8)) \
	-hls_segment_filename $(TARGET_PATH)/$(@:.m3u8=_%d.m4s) \
	$(TARGET_PATH)/$@ 2>/dev/null

FATE_HLSENC_LAVFI-yes := $(if $(call FRAMECRC), $(FATE_HLSENC_LAVFI-yes))

FATE_HLSENC_LAVFI-$(call ALLYES, HLS_MUXER MP4_MUXER LAVFI_INDEV SINE_FILTER PCM_S16$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER PCM_S16LE_ENCODER FILE_PROTOCOL) += fate-hls-unsupported-codec
fate-hls-unsupported-codec: CLEANFILES = tests/data/fate/hls-unsupported-codec.dir/*
fate-hls-unsupported-codec: CMD = mkdir -p tests/data/fate/hls-unsupported-codec.dir && \
    ffmpeg -f lavfi -i sine=r=48000:d=0.1 -c:a pcm_s16le -f hls -hls_segment_type fmp4 -master_pl_name master.m3u8 \
        -y $(TARGET_PATH)/tests/data/fate/hls-unsupported-codec.dir/out.m3u8 2>tests/data/fate/hls-unsupported-codec.dir/log; \
    test $$? -ne 0 && grep -o "No codec string for .*" tests/data/fate/hls-unsupported-codec.dir/log

FATE_HLSENC_LAVFI-$(call ALLYES, AEVALSRC_FILTER ARESAMPLE_FILTER LAVFI_INDEV PCM_F64$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER ALAC_ENCODER HLS_MUXER MP4_MUXER FILE_PROTOCOL) += fate-hls-fmp4-audio-alac
FATE_HLSENC_LAVFI-$(call ALLYES, AEVALSRC_FILTER ARESAMPLE_FILTER LAVFI_INDEV PCM_F64$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER FLAC_ENCODER HLS_MUXER MP4_MUXER FILE_PROTOCOL) += fate-hls-fmp4-audio-flac
FATE_HLSENC_LAVFI-$(call ALLYES, AEVALSRC_FILTER ARESAMPLE_FILTER LAVFI_INDEV PCM_F64$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER OPUS_ENCODER HLS_MUXER MP4_MUXER FILE_PROTOCOL) += fate-hls-fmp4-audio-opus
fate-hls-fmp4-audio-alac: tests/data/hls_fmp4_audio_alac.m3u8
fate-hls-fmp4-audio-flac: tests/data/hls_fmp4_audio_flac.m3u8
fate-hls-fmp4-audio-opus: tests/data/hls_fmp4_audio_opus.m3u8
fate-hls-fmp4-audio-%: AUDIO_CODEC = $(subst fate-hls-fmp4-audio-,,$(@))
fate-hls-fmp4-audio-%: CLEANFILES = tests/data/hls_fmp4_audio_$(AUDIO_CODEC).m3u8 tests/data/hls_fmp4_audio_$(AUDIO_CODEC)_master.m3u8 tests/data/hls_fmp4_audio_$(AUDIO_CODEC)_init.mp4 tests/data/hls_fmp4_audio_$(AUDIO_CODEC)_[0-9]*.m4s
fate-hls-fmp4-audio-%: CMP = diff
fate-hls-fmp4-audio-%: CMD = sed -n "s/.*CODECS=\"\([^\"]*\)\".*/\1/p" tests/data/hls_fmp4_audio_$(AUDIO_CODEC)_master.m3u8

FATE_HLSENC_LAVFI-$(call ALLYES, FFMPEG SINE_FILTER ARESAMPLE_FILTER AAC_ENCODER SETTS_BSF HLS_MUXER MP4_MUXER FILE_PROTOCOL) += fate-hls-fmp4-aac-indexed-cut

FATE_FFMPEG_FFPROBE += $(FATE_HLSENC_FFMPEG_FFPROBE-yes)

FATE_FFMPEG += $(FATE_HLSENC_LAVFI-yes)
fate-hlsenc: $(FATE_HLSENC-yes) $(FATE_HLSENC_PROBE-yes) $(FATE_HLSENC_LAVFI-yes) $(FATE_HLSENC_FFMPEG_FFPROBE-yes)

tests/data/dash_mpd_timing.mpd: TAG = GEN
tests/data/dash_mpd_timing.mpd: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(RM) $(TARGET_PATH)/tests/data/dash_mpd_timing*
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -loglevel error -re \
	-f lavfi -i "testsrc2=size=128x72:rate=1" -map 0:v \
	-c:v mpeg4 -g 1 -streaming 1 -window_size 5 \
	-availability_start_time_ms 1700000000123 -suggested_presentation_delay 2s \
	-f dash $(TARGET_PATH)/tests/data/dash_mpd_timing.mpd & \
	pid=$$!; \
	i=0; \
	while ! test -s $(TARGET_PATH)/tests/data/dash_mpd_timing.mpd && test $$i -lt 100; do \
	    sleep 0.1; \
	    i=$$((i + 1)); \
	done; \
	test -s $(TARGET_PATH)/tests/data/dash_mpd_timing.mpd; \
	cp $(TARGET_PATH)/tests/data/dash_mpd_timing.mpd $(TARGET_PATH)/tests/data/dash_mpd_timing.live.mpd; \
	kill $$pid 2>/dev/null || true; \
	wait $$pid 2>/dev/null || true; \
	cp $(TARGET_PATH)/tests/data/dash_mpd_timing.live.mpd $(TARGET_PATH)/tests/data/dash_mpd_timing.mpd; \
	test -s $(TARGET_PATH)/tests/data/dash_mpd_timing.mpd

FATE_DASHENC_LAVFI-$(call ALLYES, TESTSRC2_FILTER LAVFI_INDEV MPEG4_ENCODER DASH_MUXER MP4_MUXER FILE_PROTOCOL) += fate-dash-mpd-timing
fate-dash-mpd-timing: tests/data/dash_mpd_timing.mpd
fate-dash-mpd-timing: CMD = sed -n -e /suggestedPresentationDelay=/p -e /availabilityStartTime=/p $(TARGET_PATH)/tests/data/dash_mpd_timing.mpd
fate-dash-mpd-timing: CMP = diff

tests/data/dash_big_init.mpd: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
	-filter_complex "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=2:s=16000,asplit=100" \
	-codec:a mp2fixed -b:a 8k -bitexact -f hls -hls_time 1 -hls_list_size 0 \
	-hls_segment_type fmp4 -hls_fmp4_init_filename dash_big_init.mp4 \
	-hls_segment_filename $(TARGET_PATH)/tests/data/dash_big_init_%d.m4s \
	$(TARGET_PATH)/tests/data/dash_big_init.m3u8 2>/dev/null
	$(Q)printf '%s\n' \
	'<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" profiles="urn:mpeg:dash:profile:full:2011" type="static" mediaPresentationDuration="PT2S" minBufferTime="PT1S">' \
	'<Period><AdaptationSet mimeType="audio/mp4"><Representation id="0" bandwidth="1000000">' \
	'<SegmentList timescale="16000" duration="16128"><Initialization sourceURL="dash_big_init.mp4"/>' \
	'<SegmentURL media="dash_big_init_0.m4s"/><SegmentURL media="dash_big_init_1.m4s"/>' \
	'</SegmentList></Representation></AdaptationSet></Period></MPD>' > $@

FATE_DASHENC_LAVFI-$(call ALLYES, AEVALSRC_FILTER ASPLIT_FILTER ARESAMPLE_FILTER MP2FIXED_ENCODER HLS_MUXER MP4_MUXER DASH_DEMUXER MOV_DEMUXER FILE_PROTOCOL FRAMECRC_MUXER PIPE_PROTOCOL) += fate-dash-big-init
fate-dash-big-init: tests/data/dash_big_init.mpd
fate-dash-big-init: CLEANFILES = tests/data/dash_big_init.mpd tests/data/dash_big_init.m3u8 tests/data/dash_big_init.mp4 tests/data/dash_big_init_*.m4s
# Exercise MPEG audio stream copy without opening an MP2 decoder.
fate-dash-big-init: CMD = framecrc -codec_whitelist mp3 -i $(TARGET_PATH)/tests/data/dash_big_init.mpd -map 0:a:99 -c copy

tests/data/dash_seek.mpd: TAG = GEN
tests/data/dash_seek.mpd: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -loglevel error \
	-filter_complex "sine=sample_rate=16000:duration=3" \
	-c:a mp2fixed -b:a 8k -bitexact -f dash -seg_duration 1 \
	-init_seg_name dash_seek_init.mp4 -media_seg_name 'dash_seek_$$Number$$.m4s' $(TARGET_PATH)/$@

FATE_DASHENC_LAVFI-$(call ALLYES, SINE_FILTER MP2FIXED_ENCODER DASH_MUXER MP4_MUXER DASH_DEMUXER MOV_DEMUXER FILE_PROTOCOL FRAMECRC_MUXER PIPE_PROTOCOL) += fate-dash-seek-zero fate-dash-seek-reference
fate-dash-seek-zero fate-dash-seek-reference: tests/data/dash_seek.mpd
fate-dash-seek-zero: CMD = framecrc -codec_whitelist mp3 -ss 0 -i $(TARGET_PATH)/tests/data/dash_seek.mpd -c copy
fate-dash-seek-reference: CMD = framecrc -codec_whitelist mp3 -i $(TARGET_PATH)/tests/data/dash_seek.mpd -c copy
fate-dash-seek-reference: REF = $(SRC_PATH)/tests/ref/fate/dash-seek-zero

tests/data/dash_mixed_0.mp4: DASH_MIXED_FLAGS = -movflags +dash+global_sidx
tests/data/dash_mixed_1.mp4: DASH_MIXED_FLAGS = -t 1.2 -movflags +dash
tests/data/dash_mixed_0.mp4 tests/data/dash_mixed_1.mp4: TAG = GEN
tests/data/dash_mixed_0.mp4 tests/data/dash_mixed_1.mp4: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -loglevel error -y \
	-filter_complex "testsrc2=size=128x72:rate=25:duration=3" \
	-c:v mpeg4 -g 18 -threads 1 -idct simple -dct fastint -bitexact \
	$(DASH_MIXED_FLAGS) $(TARGET_PATH)/$@

tests/data/dash_mixed.mpd: TAG = GEN
tests/data/dash_mixed.mpd: tests/data/dash_mixed_0.mp4 tests/data/dash_mixed_1.mp4 tests/data/dash_seek.mpd | tests/data
	$(M)printf '%s\n' \
	'<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" profiles="urn:mpeg:dash:profile:full:2011" type="static" mediaPresentationDuration="PT3S" minBufferTime="PT1S"><Period>' \
	'<AdaptationSet mimeType="video/mp4"><Representation id="0" bandwidth="400000"><BaseURL>dash_mixed_0.mp4</BaseURL></Representation></AdaptationSet>' \
	'<AdaptationSet mimeType="video/mp4"><Representation id="1" bandwidth="400000"><BaseURL>dash_mixed_1.mp4</BaseURL></Representation></AdaptationSet>' \
	'<AdaptationSet mimeType="audio/mp4"><Representation id="2" bandwidth="8000"><SegmentList timescale="1000" duration="1000" startNumber="1">' \
	'<Initialization sourceURL="dash_seek_init.mp4"/><SegmentURL media="dash_seek_1.m4s"/><SegmentURL media="dash_seek_2.m4s"/><SegmentURL media="dash_seek_3.m4s"/>' \
	'</SegmentList></Representation></AdaptationSet>' \
	'<AdaptationSet mimeType="audio/mp4"><Representation id="3" bandwidth="8000"><SegmentTemplate timescale="1000" initialization="dash_seek_init.mp4" media="dash_seek_$$Number$$.m4s">' \
	'<SegmentTimeline><S t="0" d="1000" r="2"/></SegmentTimeline></SegmentTemplate></Representation></AdaptationSet>' \
	'</Period></MPD>' > $@

DASH_VIDEO_COMPONENTS = TESTSRC2_FILTER MPEG4_ENCODER MP4_MUXER DASH_DEMUXER MOV_DEMUXER FILE_PROTOCOL
DASH_MIXED_COMPONENTS = $(DASH_VIDEO_COMPONENTS) SINE_FILTER LAVFI_INDEV PCM_S16LE_DECODER MP2FIXED_ENCODER DASH_MUXER MPEG4_DECODER
FATE_DASHENC_LAVFI-$(call ALLYES, $(DASH_MIXED_COMPONENTS) FRAMECRC_MUXER PIPE_PROTOCOL) += fate-dash-mixed-seek fate-dash-mixed-loop
fate-dash-mixed-seek fate-dash-mixed-loop: tests/data/dash_mixed.mpd
fate-dash-mixed-seek: CMD = framecrc -ss 2.5 -i $(TARGET_PATH)/tests/data/dash_mixed.mpd -map 0 -c copy
fate-dash-mixed-loop: CMD = framecrc -stream_loop 1 -i $(TARGET_PATH)/tests/data/dash_mixed.mpd -map 0:1 -map 0:2 -t 3.5 -c copy

tests/data/dash_single.mpd: TAG = GEN
tests/data/dash_single.mpd: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -loglevel error \
	-filter_complex "sine=sample_rate=16000:duration=3" \
	-c:a mp2fixed -b:a 8k -bitexact -f dash -seg_duration 1 -single_file 1 $(TARGET_PATH)/$@

FATE_DASHENC_LAVFI-$(call ALLYES, SINE_FILTER MP2FIXED_ENCODER DASH_MUXER MP4_MUXER DASH_DEMUXER MOV_DEMUXER FILE_PROTOCOL FRAMECRC_MUXER PIPE_PROTOCOL) += fate-dash-single-file
fate-dash-single-file: tests/data/dash_single.mpd
fate-dash-single-file: CMD = framecrc -i $(TARGET_PATH)/tests/data/dash_single.mpd -c copy
fate-dash-single-file: REF = $(SRC_PATH)/tests/ref/fate/dash-seek-zero

tests/data/dash_complete.mpd: TAG = GEN
tests/data/dash_complete.mpd: ffmpeg$(PROGSSUF)$(EXESUF) tests/data/dash_mixed_0.mp4 | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -loglevel error -y \
	-i $(TARGET_PATH)/tests/data/dash_mixed_0.mp4 -t 1.2 -c copy \
	-f segment -segment_time 0.72 -reset_timestamps 1 $(TARGET_PATH)/tests/data/dash_complete_%d.mp4
	$(Q)printf '%s\n' \
	'<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" profiles="urn:mpeg:dash:profile:full:2011" type="static" mediaPresentationDuration="PT1.7S" minBufferTime="PT0.5S">' \
	'<Period><AdaptationSet mimeType="video/mp4"><Representation id="0" bandwidth="400000"><BaseURL>dash_complete_1.mp4</BaseURL></Representation></AdaptationSet></Period>' \
	'<Period start="PT0.5S"><AdaptationSet mimeType="video/mp4"><Representation id="0" bandwidth="400000">' \
	'<SegmentTemplate timescale="25" duration="18" startNumber="0" media="dash_complete_$$Number$$.mp4"/>' \
	'</Representation></AdaptationSet>' \
	'<AdaptationSet mimeType="video/mp4"><Representation id="1" bandwidth="400000">' \
	'<SegmentTemplate timescale="25" startNumber="0" media="dash_complete_$$Number$$.mp4"><SegmentTimeline><S t="0" d="18" r="-1"/></SegmentTimeline></SegmentTemplate>' \
	'</Representation></AdaptationSet></Period></MPD>' > $@

FATE_DASHENC_LAVFI-$(call ALLYES, $(DASH_VIDEO_COMPONENTS) SEGMENT_MUXER CRC_MUXER PIPE_PROTOCOL) += fate-dash-complete-segments
fate-dash-complete-segments: tests/data/dash_complete.mpd
fate-dash-complete-segments: CMD = crc -xerror -i $(TARGET_PATH)/tests/data/dash_complete.mpd -map 0 -c copy
fate-dash-complete-segments: CMP = oneline
fate-dash-complete-segments: REF = CRC=0x926ff5e7

tests/data/dash_one_range.mpd: TAG = GEN
tests/data/dash_one_range.mpd: ffmpeg$(PROGSSUF)$(EXESUF) tests/data/dash_mixed_0.mp4 | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -loglevel error -y \
	-i $(TARGET_PATH)/tests/data/dash_mixed_0.mp4 -c copy \
	-f dash -single_file 1 -seg_duration 4 $(TARGET_PATH)/$@

FATE_DASHENC_FFPROBE-$(call ALLYES, $(DASH_VIDEO_COMPONENTS) DASH_MUXER FFPROBE) += fate-dash-one-range-seek
fate-dash-one-range-seek: tests/data/dash_one_range.mpd
fate-dash-one-range-seek: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -bitexact -read_intervals 2.5%+\#2,0.3%+\#2 \
    -show_entries packet=pts,data_hash -show_data_hash CRC32 -of compact $(TARGET_PATH)/tests/data/dash_one_range.mpd

# MP3 copied from mp4a has to get the .mp3 sample entry.
FATE_DASHENC_FFPROBE_SAMPLES-$(call DEMMUX, MOV, DASH, FFMPEG FFPROBE) += fate-dash-mp3-copy
fate-dash-mp3-copy: CLEANFILES = tests/data/fate/dash-mp3-copy.dir/*
fate-dash-mp3-copy: CMD = mkdir -p tests/data/fate/dash-mp3-copy.dir && \
	ffmpeg -i $(TARGET_SAMPLES)/mpegaudio/packed_maindata.mp3.mp4 -c copy -f dash -hls_playlist 1 \
	-init_seg_name init.mp4 -media_seg_name seg-\$$Number\$$.m4s \
	$(TARGET_PATH)/tests/data/fate/dash-mp3-copy.dir/out.mpd && \
	sed -n "s/.*\(codecs=[^ >]*\).*/\1/p" tests/data/fate/dash-mp3-copy.dir/out.mpd && \
	sed -n "s/.*\(CODECS=[^,]*\).*/\1/p" tests/data/fate/dash-mp3-copy.dir/master.m3u8 && \
	run ffprobe$(PROGSSUF)$(EXESUF) -show_entries stream=codec_name,codec_tag_string -of compact \
	$(TARGET_PATH)/tests/data/fate/dash-mp3-copy.dir/init.mp4 && \
	ffmpeg -i $(TARGET_SAMPLES)/mpegaudio/packed_maindata.mp3.mp4 -c copy -strict strict -f dash \
	-init_seg_name strict-init.mp4 $(TARGET_PATH)/tests/data/fate/dash-mp3-copy.dir/strict.mpd && \
	run ffprobe$(PROGSSUF)$(EXESUF) -show_entries stream=codec_tag_string -of compact \
	$(TARGET_PATH)/tests/data/fate/dash-mp3-copy.dir/strict-init.mp4

FATE_DASHENC_FFPROBE_SAMPLES-$(call DEMMUX, AVI MOV, DASH, FFMPEG FFPROBE MPEG4_UNPACK_BFRAMES_BSF) += fate-dash-mpeg4-tag-fallback
fate-dash-mpeg4-tag-fallback: CLEANFILES = tests/data/fate/dash-mpeg4-tag-fallback.mpd \
	tests/data/fate/dash-mpeg4-tag-fallback-*.mp4
fate-dash-mpeg4-tag-fallback: CMD = ffmpeg -fflags +genpts -i $(TARGET_SAMPLES)/mpeg4/packed_bframes.avi \
	-map 0:v:0 -map 0:v:0 -c copy -bsf:v mpeg4_unpack_bframes -tag:v:1 avc1 -single_file 1 -f dash \
	$(TARGET_PATH)/tests/data/fate/dash-mpeg4-tag-fallback.mpd && \
	probe -show_entries stream=codec_tag_string -of compact $(TARGET_PATH)/tests/data/fate/dash-mpeg4-tag-fallback-stream0.mp4 && \
	probe -show_entries stream=codec_tag_string -of compact $(TARGET_PATH)/tests/data/fate/dash-mpeg4-tag-fallback-stream1.mp4

# Both manifests must use the MP4 child muxer's Opus sample entry.
FATE_DASHENC_FFPROBE_SAMPLES-$(call ALLYES, MOV_DEMUXER MP4_MUXER DASH_MUXER FILE_PROTOCOL) += fate-dash-opus-copy-tag
fate-dash-opus-copy-tag: CLEANFILES = tests/data/fate/dash-opus-copy-tag.dir/*
fate-dash-opus-copy-tag: CMD = mkdir -p tests/data/fate/dash-opus-copy-tag.dir && \
    ffmpeg -i $(TARGET_SAMPLES)/mov/opus-timescale1000-full.mp4 -c copy -tag:a opus -y \
        -f dash -dash_segment_type mp4 -hls_playlist 1 -init_seg_name init.mp4 \
        $(TARGET_PATH)/tests/data/fate/dash-opus-copy-tag.dir/out.mpd && \
    sed -n "s/.*codecs=\"\([^\"]*\)\".*/\1/p" tests/data/fate/dash-opus-copy-tag.dir/out.mpd && \
    sed -n "s/.*CODECS=\"\([^\"]*\)\".*/\1/p" tests/data/fate/dash-opus-copy-tag.dir/master.m3u8 && \
    probe -show_entries stream=codec_tag_string -of compact $(TARGET_PATH)/tests/data/fate/dash-opus-copy-tag.dir/init.mp4

FATE_DASHENC_FFPROBE_SAMPLES-$(call ALLYES, MOV_DEMUXER MP4_MUXER DASH_MUXER FILE_PROTOCOL) += fate-dash-dovi-codecs
fate-dash-dovi-codecs: CLEANFILES = tests/data/fate/dash-dovi-codecs.dir/*
fate-dash-dovi-codecs: CMD = mkdir -p tests/data/fate/dash-dovi-codecs.dir && \
    ffmpeg -i $(TARGET_SAMPLES)/mov/dovi-p5.mp4 -map 0:v -c copy -tag:v dvh1 -strict unofficial -f dash \
        -y $(TARGET_PATH)/tests/data/fate/dash-dovi-codecs.dir/out.mpd && \
    grep -o " codecs=\"[^\"]*\"" tests/data/fate/dash-dovi-codecs.dir/out.mpd

FATE_DASHENC_LAVFI-$(call ALLYES, DASH_MUXER MP4_MUXER LAVFI_INDEV SINE_FILTER PCM_S16$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER PCM_S16LE_ENCODER FILE_PROTOCOL) += fate-dash-unsupported-codec
fate-dash-unsupported-codec: CLEANFILES = tests/data/fate/dash-unsupported-codec.dir/*
fate-dash-unsupported-codec: CMD = mkdir -p tests/data/fate/dash-unsupported-codec.dir && \
    ffmpeg -f lavfi -i sine=r=48000:d=0.1 -c:a pcm_s16le -f dash -dash_segment_type mp4 \
        -y $(TARGET_PATH)/tests/data/fate/dash-unsupported-codec.dir/out.mpd 2>tests/data/fate/dash-unsupported-codec.dir/log; \
    test $$? -ne 0 && grep -o "No codec string for .*" tests/data/fate/dash-unsupported-codec.dir/log

FATE_FFMPEG += $(FATE_DASHENC_LAVFI-yes)
FATE_FFMPEG_FFPROBE += $(FATE_DASHENC_FFPROBE-yes)
FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_DASHENC_FFPROBE_SAMPLES-yes)
fate-dashenc: $(FATE_DASHENC_LAVFI-yes) $(FATE_DASHENC_FFPROBE-yes) $(if $(SAMPLES),$(FATE_DASHENC_FFPROBE_SAMPLES-yes))

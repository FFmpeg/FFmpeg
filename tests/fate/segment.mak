tests/data/mp4-to-ts.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -i $(TARGET_SAMPLES)/h264/interlaced_crop.mp4 \
        -f ssegment -segment_time 1 -map 0 -flags +bitexact -codec copy \
        -segment_list $(TARGET_PATH)/$@ -y $(TARGET_PATH)/tests/data/mp4-to-ts-%03d.ts 2>/dev/null

tests/data/adts-to-mkv.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a \
        -f segment -segment_time 1 -map 0 -flags +bitexact -codec copy -segment_format_options live=1 \
        -segment_list $(TARGET_PATH)/$@ -y $(TARGET_PATH)/tests/data/adts-to-mkv-%03d.mkv 2>/dev/null

tests/data/adts-to-mkv-header.mkv: TAG = GEN
tests/data/adts-to-mkv-header.mkv: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a \
        -f segment -segment_time 1 -map 0 -flags +bitexact -codec copy -segment_format_options live=1 \
        -segment_header_filename $(TARGET_PATH)/tests/data/adts-to-mkv-header.mkv \
        -y $(TARGET_PATH)/tests/data/adts-to-mkv-header-%03d.mkv 2>/dev/null

tests/data/adts-to-mkv-header-%.mkv: tests/data/adts-to-mkv-header.mkv ;

FATE_SEGMENT_PARTS += 000 001 002

tests/data/adts-to-mkv-cated-all.mkv: TAG = GEN
tests/data/adts-to-mkv-cated-all.mkv: tests/data/adts-to-mkv-header.mkv $(FATE_SEGMENT_PARTS:%=tests/data/adts-to-mkv-header-%.mkv) | tests/data
	$(M)cat $^ >$@

tests/data/adts-to-mkv-cated-%.mkv: TAG = GEN
tests/data/adts-to-mkv-cated-%.mkv: tests/data/adts-to-mkv-header.mkv tests/data/adts-to-mkv-header-%.mkv | tests/data
	$(M)cat $^ >$@

FATE_SEGMENT += fate-segment-mp4-to-ts
fate-segment-mp4-to-ts: tests/data/mp4-to-ts.m3u8
fate-segment-mp4-to-ts: CMD = framecrc -flags +bitexact -i $(TARGET_PATH)/tests/data/mp4-to-ts.m3u8 -c copy
FATE_SEGMENT-$(call FRAMECRC, MOV HLS MATROSKA, H264, H264_PARSER H264_MP4TOANNEXB_BSF MPEGTS_MUXER STREAM_SEGMENT_MUXER EXTRACT_EXTRADATA_BSF) += fate-segment-mp4-to-ts

FATE_SEGMENT += fate-segment-adts-to-mkv
fate-segment-adts-to-mkv: tests/data/adts-to-mkv.m3u8
fate-segment-adts-to-mkv: CMD = framecrc -flags +bitexact -i $(TARGET_PATH)/tests/data/adts-to-mkv.m3u8 -c copy
FATE_SEGMENT-$(call FRAMECRC, AAC HLS MATROSKA, AAC, AAC_ADTSTOASC_BSF MATROSKA_MUXER SEGMENT_MUXER) += fate-segment-adts-to-mkv

FATE_SEGMENT_ALLPARTS = $(FATE_SEGMENT_PARTS)
FATE_SEGMENT_ALLPARTS += all
FATE_SEGMENT_SPLIT += $(FATE_SEGMENT_ALLPARTS:%=fate-segment-adts-to-mkv-header-%)
$(foreach N,$(FATE_SEGMENT_ALLPARTS),$(eval $(N:%=fate-segment-adts-to-mkv-header-%): tests/data/adts-to-mkv-cated-$(N).mkv))
fate-segment-adts-to-mkv-header-%: CMD = framecrc -flags +bitexact -i $(TARGET_PATH)/tests/data/$(@:fate-segment-adts-to-mkv-header-%=adts-to-mkv-cated-%).mkv -c copy
FATE_SEGMENT-$(call FRAMECRC, AAC HLS MATROSKA, AAC, AAC_ADTSTOASC_BSF MATROSKA_MUXER SEGMENT_MUXER) += $(FATE_SEGMENT_SPLIT)

# Cut between six-block samples, even without automatic filters.
FATE_SEGMENT_PROBE-$(call ALLYES, EAC3_DEMUXER AC3_PARSER SEGMENT_MUXER MP4_MUXER MOV_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-segment-eac3-frames
fate-segment-eac3-frames: CLEANFILES = tests/data/segment-eac3-*.mp4
fate-segment-eac3-frames: CMD = ffmpeg -y -i $(TARGET_SAMPLES)/eac3/serenity_english_5.1_1536_small.eac3 \
    -c copy -fflags -autobsf -f segment -segment_frames 5,9 -segment_format_options movflags=+delay_moov \
    -segment_list_type csv -segment_list pipe:1 $(TARGET_PATH)/tests/data/segment-eac3-%d.mp4 && \
    for i in 0 1 2; do \
        probe -fflags +noparse+nofillin -show_entries packet=duration,size -of csv=p=0 $(TARGET_PATH)/tests/data/segment-eac3-$$i.mp4 || exit 1; \
    done

# The first shared-header segment must contain media, not just ftyp and moov.
tests/data/segment_delay_moov-00.mp4: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -y \
	    -i $(TARGET_SAMPLES)/gapless/102400samples_qt-lc-aac.m4a \
	    -frames:a 12 -c:a copy -bitexact -f segment -segment_time 0.1 \
	    -individual_header_trailer 0 \
	    -segment_format_options movflags=+delay_moov+default_base_moof+frag_custom \
	    $(TARGET_PATH)/tests/data/segment_delay_moov-%02d.mp4

FATE_SEGMENT_PROBE-$(call ALLYES, FFMPEG FFPROBE SEGMENT_MUXER MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-segment-delay-moov
fate-segment-delay-moov: tests/data/segment_delay_moov-00.mp4
fate-segment-delay-moov: CLEANFILES = tests/data/segment_delay_moov-*.mp4
fate-segment-delay-moov: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -v error -count_packets \
    -show_entries stream=nb_read_packets -of default=nw=1 $(TARGET_PATH)/tests/data/segment_delay_moov-00.mp4

FATE_SAMPLES_FFMPEG += $(FATE_SEGMENT-yes)
FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_SEGMENT_PROBE-yes)

fate-segment: $(FATE_SEGMENT-yes) $(FATE_SEGMENT_PROBE-yes)

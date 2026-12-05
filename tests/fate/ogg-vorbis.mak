FATE_OGG_VORBIS += fate-ogg-vorbis-chained-meta
fate-ogg-vorbis-chained-meta: REF = $(SRC_PATH)/tests/ref/fate/ogg-vorbis-chained-meta.txt
fate-ogg-vorbis-chained-meta: CMD = run $(APITESTSDIR)/api-dump-stream-meta-test$(EXESUF) $(TARGET_SAMPLES)/ogg-vorbis/chained-meta.ogg

FATE_OGG_COPY_VORBIS-$(call DEMDEC, OGG, VORBIS, OGG_MUXER) += fate-ogg-vorbis-copy-chained-meta
fate-ogg-vorbis-copy-chained-meta: $(APITESTSDIR)/api-dump-stream-meta-test$(EXESUF)
fate-ogg-vorbis-copy-chained-meta: REF = $(SRC_PATH)/tests/ref/fate/ogg-vorbis-chained-meta.txt
fate-ogg-vorbis-copy-chained-meta: CMD = run_with_temp "$(FFMPEG) -nostdin -hide_banner -loglevel quiet -i $(TARGET_SAMPLES)/ogg-vorbis/chained-meta.ogg -c copy -f ogg -y" "$(APITESTSDIR)/api-dump-stream-meta-test$(EXESUF)" ogg

# Chain two streams cut from the same sample, the second one with a comment
# header larger than 64 KiB (as with embedded cover art).
FATE_OGG_COPY_VORBIS-$(call FRAMECRC, OGG, VORBIS, OGG_MUXER) += fate-ogg-vorbis-chained-large-comment
fate-ogg-vorbis-chained-large-comment: CMD = \
    { ffmpeg -i $(TARGET_SAMPLES)/vorbis/moog_small.ogg -c copy -t 0.5 -fflags +bitexact -f ogg - && \
      printf "comment=%070000d" 0 | ffmpeg -i $(TARGET_SAMPLES)/vorbis/moog_small.ogg -/metadata pipe: \
        -c copy -t 0.5 -fflags +bitexact -serial_offset 1 -f ogg -; } | \
    framecrc -i pipe: -c copy

# Splice pages of a single-chain sample: comment and setup headers without
# identification header, then an identification header followed by audio,
# then the complete sample again to check recovery.
# The byte ranges are page boundaries of the sample.
MOOG_SMALL_PAGES = dd if=$(SAMPLES)/vorbis/moog_small.ogg bs=1 skip=$(1) count=$$(($(2) - $(1))) 2>/dev/null
FATE_OGG_VORBIS_PROBE-$(call DEMDEC, OGG, VORBIS, PIPE_PROTOCOL) += fate-ogg-vorbis-chained-misplaced-headers
fate-ogg-vorbis-chained-misplaced-headers: CMD = \
    { $(call MOOG_SMALL_PAGES,0,33991) && \
      $(call MOOG_SMALL_PAGES,58,12762) && \
      $(call MOOG_SMALL_PAGES,0,58) && \
      $(call MOOG_SMALL_PAGES,12762,33991) && \
      $(call MOOG_SMALL_PAGES,58,12762) && \
      $(call MOOG_SMALL_PAGES,12762,33991) && \
      $(call MOOG_SMALL_PAGES,0,12762) && \
      $(call MOOG_SMALL_PAGES,12762,33991); } | \
    probe -show_entries packet=pts:packet_tags:packet_side_data=side_data_type -of compact pipe:

FATE_OGG_VORBIS_PROBE-$(call DEMDEC, OGG, VORBIS) += fate-ogg-vorbis-initial-padding-chained
fate-ogg-vorbis-initial-padding-chained: CMD = ffprobe_demux -of default -show_entries stream=codec_name,initial_padding $(TARGET_SAMPLES)/ogg-vorbis/chained-meta.ogg

# Regression test for encoder delay (ts_offset): pts must stay in sync with accumulated nb_samples across page boundaries
FATE_OGG_VORBIS_PROBE-$(call DEMDEC, OGG, VORBIS) += fate-ogg-vorbis-ts-offset
fate-ogg-vorbis-ts-offset: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -show_frames -of default $(TARGET_SAMPLES)/ogg-vorbis/tos.ogg 2>/dev/null | awk -F= "/nb_samples=/ {predicted_pts += \$$2} /pts=/ {pts = \$$2; printf \"%d-%d=%d\\n\", predicted_pts, pts, predicted_pts-pts}"

FATE_OGG_VORBIS_PROBE-$(call DEMDEC, OGG, VORBIS) += fate-ogg-vorbis-ts-seek
fate-ogg-vorbis-ts-seek: CMD = ffprobe_demux -of default -bitexact -select_streams a -read_intervals 2.5%+\#5 -show_packets -show_entries packet=pts,dts,duration,flags -show_entries stream=codec_name,initial_padding $(TARGET_SAMPLES)/ogg-vorbis/tos.ogg

# AVIO can satisfy some timestamp seeks even without normal seekability.
FATE_OGG_VORBIS_PROBE-$(call DEMDEC, OGG, VORBIS, FILE_PROTOCOL) += fate-ogg-vorbis-ts-seek-buffered
fate-ogg-vorbis-ts-seek-buffered: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -bitexact -seekable 0 -read_intervals 2%+\#2 -show_entries packet=pts,pos -of compact $(TARGET_SAMPLES)/ogg-vorbis/tos.ogg

FATE_OGG_VORBIS_PROBE-$(call DEMDEC, OGG, VORBIS) += fate-ogg-vorbis-ts-seek-1.5s
fate-ogg-vorbis-ts-seek-1.5s: CMD = ffprobe_demux -of default -bitexact -select_streams a -read_intervals 1.5%+\#5 -show_packets -show_entries packet=pts,dts,duration,flags -show_entries stream=codec_name,initial_padding $(TARGET_SAMPLES)/ogg-vorbis/tos.ogg

# Move the first overlap 100 samples before zero. A 10 ms page target
# closes the first audio page after that overlap, before the third packet.
FATE_OGG_VORBIS_REWIND-$(call DEMDEC, OGG, VORBIS, OGG_MUXER) += fate-ogg-vorbis-start-trim-rewind
fate-ogg-vorbis-start-trim-rewind: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -copyts -i $(TARGET_SAMPLES)/ogg-vorbis/tos.ogg \
     -map 0:a -c copy -frames:a 3 -fflags +bitexact -output_ts_offset -0.002268 \
     -page_duration 10000 -f ogg -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -bitexact -threads 1 -read_intervals %+\#3,0%+\#3 \
     -show_entries packet=pts:frame=pts,nb_samples -of compact" ogg

# Regression test for files with granule=0 on audio pages
# See https://trac.ffmpeg.org/ticket/3710
FATE_OGG_VORBIS_PROBE-$(call DEMDEC, OGG, VORBIS) += fate-ogg-vorbis-bear
fate-ogg-vorbis-bear: CMD = ffprobe_demux -of default -bitexact -select_streams a -read_intervals %+\#10 -show_packets -show_entries packet=pts,dts,duration,flags -show_entries stream=codec_name,initial_padding $(TARGET_SAMPLES)/ogg/bear.ogv

FATE_OGG_VORBIS_ENCODE_PROBE-$(call ENCDEC, LIBVORBIS VORBIS, OGG, LAVFI_INDEV SINE_FILTER) += fate-ogg-vorbis-libvorbis-1s
fate-ogg-vorbis-libvorbis-1s: CMD = run_with_temp "$(FFMPEG) -nostdin -hide_banner -loglevel quiet -f lavfi -i sine=frequency=440:duration=1:sample_rate=44100 -c:a libvorbis -bitexact -f ogg -y" "ffprobe$(PROGSSUF)$(EXESUF) -print_filename $$test -of default -bitexact -threads 1 -read_intervals %+\#5 -show_entries stream=codec_name,initial_padding:packet=pts,pts_time,dts,dts_time,duration,duration_time,flags:packet_side_data_list:format=filename,nb_streams,nb_programs,nb_stream_groups,format_name,start_time,duration,probe_score" ogg

FATE_OGG_VORBIS_ENCODE_PROBE-$(call ENCDEC, LIBVORBIS VORBIS, OGG, LAVFI_INDEV SINE_FILTER) += fate-ogg-vorbis-libvorbis-30s
fate-ogg-vorbis-libvorbis-30s: CMD = run_with_temp "$(FFMPEG) -nostdin -hide_banner -loglevel quiet -f lavfi -i sine=frequency=440:duration=30:sample_rate=44100 -c:a libvorbis -bitexact -f ogg -y" "ffprobe$(PROGSSUF)$(EXESUF) -print_filename $$test -of default -bitexact -threads 1 -read_intervals %+\#5 -show_entries stream=codec_name,initial_padding:packet=pts,pts_time,dts,dts_time,duration,duration_time,flags:packet_side_data_list:format=filename,nb_streams,nb_programs,nb_stream_groups,format_name,start_time,duration,probe_score" ogg

# Two links encoded at different qualities, so each has its own codebooks.
# Decoded floats differ across platforms, so the output is the level of each
# half second, in whole decibels.
FATE_OGG_VORBIS_CHAIN-$(call TRANSCODE, LIBVORBIS VORBIS, OGG, FD_PROTOCOL PCM_S16LE_DECODER LAVFI_INDEV SINE_FILTER ARESAMPLE_FILTER ASETNSAMPLES_FILTER ASTATS_FILTER AMETADATA_FILTER NULL_MUXER) += fate-ogg-vorbis-chained-setup
fate-ogg-vorbis-chained-setup: CMD = \
    { ffmpeg -auto_conversion_filters -f lavfi -i sine=frequency=440:duration=1 -c:a libvorbis -q:a 1 \
        -flags +bitexact -fflags +bitexact -f ogg - && \
      ffmpeg -auto_conversion_filters -f lavfi -i sine=frequency=660:duration=1 -c:a libvorbis -q:a 9 \
        -flags +bitexact -fflags +bitexact -serial_offset 1 -f ogg -; } | \
    ffmpeg -auto_conversion_filters -i - -af asetnsamples=n=22050:p=0,astats=metadata=1:reset=1,ametadata=print:key=lavfi.astats.Overall.RMS_level:file=- \
        -f null - | awk -F= "/RMS_level/ { printf \"%.0f\\n\", \$$2 }"

FATE_OGG_VORBIS-$(call DEMDEC, OGG, VORBIS) += $(FATE_OGG_VORBIS)

FATE_SAMPLES_DUMP_STREAM_META += $(FATE_OGG_VORBIS-yes)

FATE_EXTERN += $(FATE_OGG_VORBIS-yes)

FATE_SAMPLES_FFMPEG += $(FATE_OGG_COPY_VORBIS-yes)

FATE_SAMPLES_FFPROBE += $(FATE_OGG_VORBIS_PROBE-yes)

FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_OGG_VORBIS_REWIND-yes)

FATE_FFMPEG_FFPROBE += $(FATE_OGG_VORBIS_ENCODE_PROBE-yes)

FATE_FFMPEG += $(FATE_OGG_VORBIS_CHAIN-yes)

fate-ogg-vorbis: $(FATE_OGG_VORBIS-yes) $(FATE_OGG_COPY_VORBIS-yes) $(FATE_OGG_VORBIS_PROBE-yes) $(FATE_OGG_VORBIS_ENCODE_PROBE-yes) $(FATE_OGG_VORBIS_CHAIN-yes) \
                 $(FATE_OGG_VORBIS_REWIND-yes)

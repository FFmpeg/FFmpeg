# Muxers that write several files or feed several muxers.

# Video GOPs of 0.4, 0.6, 0.4, 0.6, 0.2 and 0.8 seconds, and audio that never
# repeats a packet. What the audio encoder adds when flushed is dropped.
# The second file has another picture size and tone.
SEGOUT_SRC  = tests/data/segmented-output.nut
SEGOUT_SRC2 = tests/data/segmented-output2.nut
$(SEGOUT_SRC):  SEGOUT_GEN = testsrc2=s=64x48:r=10:d=3[v];sine=f=443:r=16000:d=3.024[a]
$(SEGOUT_SRC2): SEGOUT_GEN = testsrc2=s=48x64:r=10:d=3[v];sine=f=887:r=16000:d=3.024[a]
$(SEGOUT_SRC) $(SEGOUT_SRC2): TAG = GEN
$(SEGOUT_SRC) $(SEGOUT_SRC2): ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -y -noauto_conversion_filters \
	-filter_complex "$(SEGOUT_GEN)" -map "[v]" -map "[a]" \
	-c:v mpeg4 -g 100 -force_key_frames 0,0.4,1,1.4,2,2.2 -q:v 5 -threads 1 -idct simple -dct fastint -bsf:v dump_extra \
	-c:a mp2fixed -b:a 32k -bsf:a "setts=ts=N*1152,noise=drop=gte(n\,42)" -bitexact -f nut $(TARGET_PATH)/$@

SEGOUT_DEPS = FFMPEG TESTSRC2_FILTER SINE_FILTER MPEG4_ENCODER MP2FIXED_ENCODER DUMP_EXTRADATA_BSF SETTS_BSF NOISE_BSF \
              NUT_MUXER NUT_DEMUXER FRAMECRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL

# The directory made by output_dir, as ffmpeg sees it
SEGOUT_DIR = $(TARGET_PATH)/tests/data/fate/$(@:fate-%=%)$(FATE_SUFFIX).dir
SEGOUT_IN  = -i $(TARGET_PATH)/$(SEGOUT_SRC)
# For arguments with spaces
SEGOUT_RUN = run ffmpeg$(PROGSSUF)$(EXESUF) -nostdin -v error

# tee
SEGOUT_TEE = -c copy -bitexact -f tee

# Both outputs match a direct mux.
FATE_TEE-yes += fate-tee-packets
fate-tee-packets: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy -bitexact -f framecrc $(SEGOUT_DIR)/direct && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_TEE) "[f=framecrc]$(SEGOUT_DIR)/first|[f=framecrc]$(SEGOUT_DIR)/second" && \
    list_files && cmp $$filesdir/direct $$filesdir/first && cmp $$filesdir/direct $$filesdir/second && \
    grep -c "^[0-9]" $$filesdir/first

# Streams 2 and 3 are the second file, 0.1 seconds later.
SEGOUT_IN2  = $(SEGOUT_IN) -itsoffset 0.1 -i $(TARGET_PATH)/$(SEGOUT_SRC2)
SEGOUT_IN_4 = $(SEGOUT_IN2) -map 0 -map 1

FATE_TEE-yes += fate-tee-select
fate-tee-select: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN_4) -t 0.3 $(SEGOUT_TEE) \
        "[f=framecrc:select=a]$(SEGOUT_DIR)/audio|[f=framecrc:select=a\\\\:1,v\\\\:0]$(SEGOUT_DIR)/mixed|[f=framecrc]$(SEGOUT_DIR)/all" && \
    show_files audio mixed all

# Other outputs and streams stay unfiltered.
FATE_TEE-yes += fate-tee-bsfs
fate-tee-bsfs: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN_4) -t 0.3 $(SEGOUT_TEE) \
        "[f=framecrc:bsfs/a=setts=ts=TS+7:bsfs/2=noise=drop=n]$(SEGOUT_DIR)/perstream|[f=framecrc:bsfs=setts=ts=TS+5]$(SEGOUT_DIR)/every|[f=framecrc]$(SEGOUT_DIR)/none" && \
    show_files perstream every none

FATE_TEE-$(CONFIG_SEGMENT_MUXER) += fate-tee-options
fate-tee-options: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0:v -t 1.3 $(SEGOUT_TEE) \
        "[f=segment:segment_format=framecrc:segment_times=0.4,1]$(SEGOUT_DIR)/part%d|[f=framecrc]$(SEGOUT_DIR)/whole" && \
    list_files && show_files part0 part1 part2 whole

# One output cannot be opened, one has a bad option and one fails on its second
# packet.
FATE_TEE-$(CONFIG_IMAGE2_MUXER) += fate-tee-onfail-ignore
fate-tee-onfail-ignore: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0:v -frames 4 $(SEGOUT_TEE) \
        "[f=framecrc:onfail=ignore]$(SEGOUT_DIR)/missing/x|[f=framecrc:onfail=ignore:bogus=1]$(SEGOUT_DIR)/option|[f=image2:onfail=ignore]$(SEGOUT_DIR)/single.m2v|[f=framecrc]$(SEGOUT_DIR)/good" && \
    show_files good

FATE_TEE-$(CONFIG_IMAGE2_MUXER) += fate-tee-onfail-abort
fate-tee-onfail-abort: CMD = output_dir && \
    try_options "$(SEGOUT_IN) -map 0:v $(SEGOUT_TEE)" "" \
        "[f=framecrc]$(SEGOUT_DIR)/first|[f=framecrc]$(SEGOUT_DIR)/good" \
        "[f=framecrc]$(SEGOUT_DIR)/missing/x|[f=framecrc]$(SEGOUT_DIR)/good" \
        "[f=framecrc:onfail=ignore]$(SEGOUT_DIR)/missing/x|[f=image2:onfail=abort]$(SEGOUT_DIR)/single.m2v|[f=framecrc]$(SEGOUT_DIR)/good" && \
    echo "one of two packets held by the filter:" && \
    try $(SEGOUT_IN) -map 0:v -frames 2 $(SEGOUT_TEE) "[f=image2:bsfs=setts=ts=TS]$(SEGOUT_DIR)/held.m2v|[f=framecrc]$(SEGOUT_DIR)/good"

# The filter of the first output ends after a packet, which closes only this
# output.
FATE_TEE-$(CONFIG_TRIM_BSF) += fate-tee-bsf-end
fate-tee-bsf-end: CMD = output_dir && \
    $(SEGOUT_RUN) $(SEGOUT_IN) -map 0:v -frames 4 $(SEGOUT_TEE) \
        "[f=framecrc:onfail=ignore:bsfs=trim=end=5000]$(SEGOUT_DIR)/first|[f=framecrc]$(SEGOUT_DIR)/second" 2>$$filesdir/log && \
    show_files first second && grep -c "Slave muxer .0 failed: End of file" $$filesdir/log

# The options of the fifo muxer are only checked when it is used.
FATE_TEE-$(call ALLYES, FIFO_MUXER SEGMENT_MUXER) += fate-tee-fifo
fate-tee-fifo: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy -bitexact -f tee -use_fifo 1 -fifo_options queue_size=5 \
        "[f=framecrc]$(SEGOUT_DIR)/first|[f=framecrc:use_fifo=1:fifo_options=queue_size=1]$(SEGOUT_DIR)/second|[f=framecrc:use_fifo=0]$(SEGOUT_DIR)/nofifo|[f=segment:segment_format=framecrc:segment_times=2.2]$(SEGOUT_DIR)/part%d" && \
    cmp $$filesdir/first $$filesdir/second && cmp $$filesdir/first $$filesdir/nofifo && \
    list_files && show_files part1 && \
    try_options "$(SEGOUT_IN) -map 0:v $(SEGOUT_TEE)" "" \
        "[f=framecrc:use_fifo=0:fifo_options=bogus=1]$(SEGOUT_DIR)/x" \
        "[f=framecrc:use_fifo=1:fifo_options=bogus=1]$(SEGOUT_DIR)/x" \
        "-use_fifo 1 -fifo_options bogus=1 [f=framecrc]$(SEGOUT_DIR)/x"

# 250 samples are left in the filter at the end.
FATE_TEE-$(call ALLYES, PCM_S16LE_ENCODER PCM_RECHUNK_BSF) += fate-tee-bsf-flush
fate-tee-bsf-flush: CMD = output_dir && \
    ffmpeg -filter_complex sine=f=443:r=16000:d=0.1:samples_per_frame=500 -c:a pcm_s16le -bitexact -f tee \
        "[f=framecrc:bsfs=pcm_rechunk=n=450\\\\:pad=0]$(SEGOUT_DIR)/rechunk|[f=framecrc]$(SEGOUT_DIR)/plain" && \
    show_files rechunk plain

# The hidden frame gets a pts of 202, where vp9_raw_reorder makes a packet of two
# bytes to show it. That packet belongs to stream 1.
FATE_TEE_SAMPLES-$(call ALLYES, MATROSKA_DEMUXER VP9_SUPERFRAME_SPLIT_BSF VP9_RAW_REORDER_BSF) += fate-tee-bsf-new-packet
fate-tee-bsf-new-packet: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -i $(TARGET_SAMPLES)/vp9-test-vectors/vp90-2-02-size-66x66.webm -map 0:a -map 1:v -t 0.3 $(SEGOUT_TEE) \
        "[f=framecrc:bsfs/v=setts=pts=PTS+202*not(N)\\\\,vp9_superframe_split\\\\,vp9_raw_reorder]$(SEGOUT_DIR)/out" && \
    show_files out

SEGOUT_PROGRAMS = -program program_num=11:st=0:st=1 -program program_num=22:st=2:st=3
SEGOUT_PROBE    = probe -show_entries program=program_num:program_stream=index,codec_type -of compact

# The last file has two audio streams, and the PCR is in the first one.
FATE_TEE_PROBE-$(call ALLYES, MPEGTS_MUXER MPEGTS_DEMUXER) += fate-tee-program
fate-tee-program: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN_4) $(SEGOUT_PROGRAMS) $(SEGOUT_TEE) \
        "[f=mpegts]$(SEGOUT_DIR)/all.ts|[f=mpegts:select=a\\\\:0,v\\\\:1,a\\\\:1]$(SEGOUT_DIR)/three.ts" && \
    $(SEGOUT_PROBE) $(SEGOUT_DIR)/all.ts && $(SEGOUT_PROBE) $(SEGOUT_DIR)/three.ts && \
    ffmpeg $(SEGOUT_IN_4) -program program_num=11:st=1:st=3 $(SEGOUT_TEE) "[f=mpegts:select=a]$(SEGOUT_DIR)/audio.ts" && \
    probe -show_entries program=pcr_pid:program_stream=id -of compact $(SEGOUT_DIR)/audio.ts

FATE_TEE-yes += fate-tee-refuse
fate-tee-refuse: CMD = output_dir && try_options "$(SEGOUT_IN) -map 0:v $(SEGOUT_TEE)" "" \
    $(foreach opts,f=framecrc f=framecrc:onfail=maybe f=framecrc:use_fifo=maybe f=framecrc:select=q f=framecrc:bsfs/q=noise \
        f=framecrc:bsfs=bogus f=framecrc:bogus=1 f=bogus f=framecrc:fifo_options=bogus, \
        "[$(opts)]$(SEGOUT_DIR)/x|[f=framecrc]$(SEGOUT_DIR)/good") "[f=framecrc"

FATE_TEE-yes := $(if $(call ALLYES, $(SEGOUT_DEPS) TEE_MUXER), $(FATE_TEE-yes))
FATE_TEE_PROBE-yes := $(if $(call ALLYES, $(SEGOUT_DEPS) FFPROBE TEE_MUXER), $(FATE_TEE_PROBE-yes))
FATE_TEE_SAMPLES-yes := $(if $(call ALLYES, $(SEGOUT_DEPS) TEE_MUXER), $(FATE_TEE_SAMPLES-yes))
$(FATE_TEE-yes) $(FATE_TEE_PROBE-yes) $(FATE_TEE_SAMPLES-yes): $(SEGOUT_SRC) $(SEGOUT_SRC2)
FATE_SEGOUT_SAMPLES += $(FATE_TEE_SAMPLES-yes)
FATE_SEGOUT_FFMPEG += $(FATE_TEE-yes)
FATE_SEGOUT_FFMPEG_FFPROBE += $(FATE_TEE_PROBE-yes)

# segment, with framecrc to show the packets and a csv list to show the cuts
SEGOUT_SEGMENT = -c copy -bitexact -f segment -segment_format framecrc

# Cuts at the next keyframes, 1.0 and 1.4. The delta makes 1.4 late enough.
FATE_SEGMENTED-yes += fate-segment-times
fate-segment-times: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -t 1.7 $(SEGOUT_SEGMENT) -segment_times 0.5,1.41 -segment_time_delta 0.02 \
        -segment_list $(SEGOUT_DIR)/list.csv $(SEGOUT_DIR)/part%d && \
    list_files && show_files list.csv part0 part1 part2

# Without break_non_keyframes the cuts move to the next keyframe.
FATE_SEGMENTED-yes += fate-segment-frames
fate-segment-frames: CMD = output_dir && \
    $(foreach break,0 1,ffmpeg $(SEGOUT_IN) -map 0:v $(SEGOUT_SEGMENT) -y -segment_frames 3,10,11 -break_non_keyframes $(break) \
        -segment_list $(SEGOUT_DIR)/$(break).csv $(SEGOUT_DIR)/part%d &&) show_files 0.csv 1.csv

# The keyframe at 1.4 is too close to the cut at 1.0.
FATE_SEGMENTED-yes += fate-segment-min-duration
fate-segment-min-duration: CMD = output_dir && \
    $(foreach min,0 0.5,ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_SEGMENT) -y -segment_time 0.6 -min_seg_duration $(min) \
        -segment_list $(SEGOUT_DIR)/$(min).csv $(SEGOUT_DIR)/part%d &&) show_files 0.csv 0.5.csv

# Cuts at audio packets, which are 0.072 seconds long.
FATE_SEGMENTED-yes += fate-segment-reference-stream
fate-segment-reference-stream: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_SEGMENT) -segment_time 0.5 -reference_stream a:0 \
        -segment_list $(SEGOUT_DIR)/list.csv $(SEGOUT_DIR)/part%d && show_files list.csv

# Two of the times pass before the next keyframe.
FATE_SEGMENTED-yes += fate-segment-write-empty
fate-segment-write-empty: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0:v $(SEGOUT_SEGMENT) -segment_times 0.1,0.2,0.5 -write_empty_segments 1 \
        -segment_list $(SEGOUT_DIR)/list.csv $(SEGOUT_DIR)/part%d && list_files && show_files list.csv part1

# Every segment starts at 10 seconds.
FATE_SEGMENTED-yes += fate-segment-reset-timestamps
fate-segment-reset-timestamps: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0:v $(SEGOUT_SEGMENT) -segment_times 1.4,2 -reset_timestamps 1 -initial_offset 10 \
        $(SEGOUT_DIR)/part%d && show_files part0 part1 part2

# Three subtitles in a segment each. TTML has a header and a trailer, and no
# offsets that depend on them.
SEGOUT_SRT  = printf "1\n00:00:00,200 --> 00:00:00,300\nfirst\n\n2\n00:00:01,100 --> 00:00:01,300\nsecond\n\n3\n00:00:02,300 --> 00:00:02,900\nthird\n" > $$filesdir/in.srt
SEGOUT_TTML = -i $(SEGOUT_DIR)/in.srt -c:s ttml -bitexact -f segment -segment_format ttml
FATE_SEGMENTED-$(call ALLYES, SRT_DEMUXER SUBRIP_DECODER TTML_ENCODER TTML_MUXER) += fate-segment-shared-header
fate-segment-shared-header: CMD = output_dir && $(SEGOUT_SRT) && \
    ffmpeg $(SEGOUT_TTML) -segment_times 0.5,1.5 -individual_header_trailer 0 $(SEGOUT_DIR)/part%d && \
    ffmpeg $(SEGOUT_TTML) -segment_times 0.5,1.5 -write_header_trailer 0 $(SEGOUT_DIR)/bare%d && \
    ffmpeg $(SEGOUT_TTML) -segment_time 100 $(SEGOUT_DIR)/whole%d && \
    list_files && cat $$filesdir/part0 $$filesdir/part1 $$filesdir/part2 | cmp - $$filesdir/whole0 && \
    cmp $$filesdir/part1 $$filesdir/bare1 && show_files bare0 bare1 bare2 part2

FATE_SEGMENTED-yes += fate-segment-list-escape
fate-segment-list-escape: CMD = output_dir && \
    $(foreach list,list.csv list.txt list.ffconcat,$(SEGOUT_RUN) $(SEGOUT_IN) -map 0:v -c copy -y -f segment \
        -segment_times 1,2 -segment_list $(SEGOUT_DIR)/$(list) \
        -segment_list_entry_prefix "a \"b\"/" "$(SEGOUT_DIR)/it'\''s, part %d.nut" &&) \
    list_files && show_files list.csv list.txt list.ffconcat

# The concat demuxer reads these names back.
FATE_SEGMENTED-$(call ALLYES, CONCAT_DEMUXER MATROSKA_MUXER MATROSKA_DEMUXER) += fate-segment-ffconcat
fate-segment-ffconcat: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0:v -c copy $(SEGOUT_DIR)/whole.mkv && \
    $(SEGOUT_RUN) $(SEGOUT_IN) -map 0:v -c copy -f segment -segment_times 1,2 -reset_timestamps 1 \
        -segment_list $(SEGOUT_DIR)/list.ffconcat "$(SEGOUT_DIR)/it'\''s, part %d.mkv" && \
    same_packets "-i $(SEGOUT_DIR)/whole.mkv" "-safe 0 -i $(SEGOUT_DIR)/list.ffconcat" && show_files list.ffconcat

# The media sequence number is that of the first listed segment, 7 or 7 + 3.
FATE_SEGMENTED-yes += fate-segment-list-m3u8
fate-segment-list-m3u8: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_SEGMENT) -segment_time 0.1 -segment_start_number 7 \
        -segment_list $(SEGOUT_DIR)/all.m3u8 -segment_list_flags live $(SEGOUT_DIR)/part%03d && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_SEGMENT) -y -segment_time 0.1 -segment_start_number 7 -segment_list_size 3 \
        -segment_list $(SEGOUT_DIR)/last.m3u8 -segment_list_entry_prefix http://host/ $(SEGOUT_DIR)/part%03d && \
    list_files && show_files all.m3u8 last.m3u8

# The names count from 7 modulo 4 and the media sequence from 7 + 4 * 1. First four
# segments, then six of which the last three are listed.
SEGOUT_WRAP = ffmpeg $(SEGOUT_IN) -map 0:v -t $(1) $(SEGOUT_SEGMENT) -segment_time 0.1 -segment_wrap 4 -segment_wrap_number 1 \
        -segment_start_number 7 -segment_list_size $(2) -segment_list $(SEGOUT_DIR)/$(2).m3u8 $(SEGOUT_DIR)/$(2)-part%d
FATE_SEGMENTED-yes += fate-segment-wrap
fate-segment-wrap: CMD = output_dir && \
    $(call SEGOUT_WRAP,2,0) && $(call SEGOUT_WRAP,3,3) && list_files && show_files 0.m3u8 3.m3u8 3-part2 3-part3

# At 10 fps the segments are 4, 6, 4, 6, 2 and 8 frames long.
FATE_SEGMENTED-$(CONFIG_FFMETADATA_MUXER) += fate-segment-increment-tc
fate-segment-increment-tc: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0:v -c copy -r 10 -bitexact -f segment -segment_format ffmetadata -segment_time 0.1 -increment_tc 1 \
        -metadata timecode=01:00:00:00 -metadata:s:v timecode=02:59:59:01 $(SEGOUT_DIR)/part%d && \
    show_files part0 part1 part2 part3 part4 part5

FATE_SEGMENTED_PROBE-$(call ALLYES, MPEGTS_MUXER MPEGTS_DEMUXER) += fate-segment-program
fate-segment-program: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN_4) $(SEGOUT_PROGRAMS) -c copy -bitexact -f segment -segment_times 2.2 $(SEGOUT_DIR)/part%d.ts && \
    $(SEGOUT_PROBE) $(SEGOUT_DIR)/part1.ts

FATE_SEGMENTED-$(CONFIG_IMAGE2_MUXER) += fate-segment-refuse
fate-segment-refuse: CMD = output_dir && try_options "$(SEGOUT_IN) -map 0:v $(SEGOUT_SEGMENT)" $(SEGOUT_DIR)/part%d \
    "-segment_times 1,2" "-segment_times 2,1" "-segment_times 1,x" "-segment_times 1,,2" "-segment_frames 2,1" "-segment_frames 1,x" \
    "-segment_times 1 -segment_frames 1" "-segment_time 1 -min_seg_duration 2" "-segment_format bogus" "-segment_format image2" \
    "-segment_format_options bogus=1" "-reference_stream s" "-segment_atclocktime 1 -segment_time 0" && \
    try_options "$(SEGOUT_IN) -map 0:v $(SEGOUT_SEGMENT)" "" $(SEGOUT_DIR)/part%d $(SEGOUT_DIR)/part

FATE_SEGMENTED-yes := $(if $(call ALLYES, $(SEGOUT_DEPS) SEGMENT_MUXER), $(FATE_SEGMENTED-yes))
FATE_SEGMENTED_PROBE-yes := $(if $(call ALLYES, $(SEGOUT_DEPS) FFPROBE SEGMENT_MUXER), $(FATE_SEGMENTED_PROBE-yes))
$(FATE_SEGMENTED-yes) $(FATE_SEGMENTED_PROBE-yes): $(SEGOUT_SRC) $(SEGOUT_SRC2)
FATE_SEGOUT_FFMPEG += $(FATE_SEGMENTED-yes)
FATE_SEGOUT_FFMPEG_FFPROBE += $(FATE_SEGMENTED_PROBE-yes)
fate-segment: $(FATE_SEGMENTED-yes) $(FATE_SEGMENTED_PROBE-yes)

# HLS, with a segment per video keyframe
SEGOUT_HLS = -c copy -bitexact -f hls -hls_time 0.1
# Playlists without time zone, codecs and the values that depend on sizes
SEGOUT_M3U8 = sed -e "s/BANDWIDTH=[0-9]*/BANDWIDTH=N/g" -e "s/CODECS=\"[^\"]*\",*//" -e "s/\(TIME:.*\)[+-]....$$/\1/"
# Play a copy without the directory of the key, a relative one does not resolve.
SEGOUT_LOCAL = grep -q -F "URI=\"$(SEGOUT_DIR)/$(1)\"" $$filesdir/list.m3u8 && \
    sed "s,URI=\".*/,URI=\"," $$filesdir/list.m3u8 > $$filesdir/local.m3u8 && \
    same_packets "-i $(SEGOUT_DIR)/direct.ts" "-allowed_extensions ALL -i $(SEGOUT_DIR)/local.m3u8"
# In playlists that lose or inherit segments the target duration changes.
SEGOUT_M3U8_LIVE = $(SEGOUT_M3U8) -e /TARGETDURATION/d

FATE_HLS_OUT-yes += fate-hlsenc-packets
fate-hlsenc-packets: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy $(SEGOUT_DIR)/direct.ts && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -hls_flags temp_file -hls_allow_cache 0 $(SEGOUT_DIR)/list.m3u8 && \
    same_packets "-i $(SEGOUT_DIR)/direct.ts" "-i $(SEGOUT_DIR)/list.m3u8" && list_files && $(SEGOUT_M3U8) $$filesdir/list.m3u8

FATE_HLS_OUT-$(CONFIG_CRYPTO_PROTOCOL) += fate-hlsenc-encrypt
fate-hlsenc-encrypt: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy $(SEGOUT_DIR)/direct.ts && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -hls_enc 1 -hls_enc_key 0123456789abcdef \
        -hls_enc_iv ABCDEFGHIJKLMNOP -hls_enc_key_url $(SEGOUT_DIR)/secret.key $(SEGOUT_DIR)/list.m3u8 && \
    $(call SEGOUT_LOCAL,secret.key) && show_files local.m3u8 secret.key

# A random key in a file next to the playlist
FATE_HLS_OUT-$(CONFIG_CRYPTO_PROTOCOL) += fate-hlsenc-encrypt-default
fate-hlsenc-encrypt-default: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy $(SEGOUT_DIR)/direct.ts && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -hls_enc 1 -hls_enc_iv ABCDEFGHIJKLMNOP $(SEGOUT_DIR)/list.m3u8 && \
    $(call SEGOUT_LOCAL,list.m3u8.key) && list_files && show_files local.m3u8

# Each segment is encrypted separately.
FATE_HLS_OUT-$(CONFIG_CRYPTO_PROTOCOL) += fate-hlsenc-encrypt-single-file
fate-hlsenc-encrypt-single-file: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy $(SEGOUT_DIR)/direct.ts && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -hls_flags single_file -hls_enc 1 -hls_enc_iv ABCDEFGHIJKLMNOP \
        $(SEGOUT_DIR)/list.m3u8 && \
    $(call SEGOUT_LOCAL,list.m3u8.key) && grep KEY $$filesdir/local.m3u8 && grep -c BYTERANGE $$filesdir/local.m3u8

# When the key info file is read again for each segment, a missing IV is the
# sequence number.
SEGOUT_KEY_INFO = ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -start_number 10 -hls_flags $(1) \
        -hls_key_info_file $(SEGOUT_DIR)/$(2) $(SEGOUT_DIR)/$(1)-$(2).m3u8 && \
    same_packets "-i $(SEGOUT_DIR)/direct.ts" "-allowed_extensions ALL -live_start_index 0 -i $(SEGOUT_DIR)/$(1)-$(2).m3u8" && \
    grep -e KEY -e ts $$filesdir/$(1)-$(2).m3u8
FATE_HLS_OUT-$(CONFIG_CRYPTO_PROTOCOL) += fate-hlsenc-key-info
fate-hlsenc-key-info: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy $(SEGOUT_DIR)/direct.ts && \
    printf "0123456789abcdef" > $$filesdir/secret.key && \
    printf "secret.key\n$(SEGOUT_DIR)/secret.key\n" > $$filesdir/noiv && \
    printf "secret.key\n$(SEGOUT_DIR)/secret.key\n00112233445566778899aabbccddeeff\n" > $$filesdir/iv && \
    $(call SEGOUT_KEY_INFO,0,iv) && $(call SEGOUT_KEY_INFO,periodic_rekey,iv) && $(call SEGOUT_KEY_INFO,periodic_rekey,noiv)

# The playlist replaces the key info file, so the second segment has no output.
# The trailer must not write to it, and the first segment is kept.
FATE_HLS_OUT-$(CONFIG_CRYPTO_PROTOCOL) += fate-hlsenc-key-info-lost
fate-hlsenc-key-info-lost: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy $(SEGOUT_DIR)/direct.ts && \
    printf "0123456789abcdef" > $$filesdir/secret.key && \
    printf "secret.key\n$(SEGOUT_DIR)/secret.key\n00112233445566778899aabbccddeeff\n" > $$filesdir/list.m3u8 && \
    try $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -hls_flags single_file+periodic_rekey \
        -hls_key_info_file $(SEGOUT_DIR)/list.m3u8 $(SEGOUT_DIR)/list.m3u8 && \
    $(SEGOUT_M3U8) $$filesdir/list.m3u8 && \
    same_packets "-t 0.4 -i $(SEGOUT_DIR)/direct.ts" "-allowed_extensions ALL -i $(SEGOUT_DIR)/list.m3u8"

# Two segments fill a file. Each range starts where the last one ended and has a
# PAT, a PMT and video. The last range of a file ends where the file does.
SEGOUT_CHECK_RANGES = (for name in list0.ts list1.ts list2.ts; do \
        end=0 && \
        for range in $$(sed -n -e /RANGE/h -e "/$$name/{x;s/.*://;p;}" $$filesdir/list.m3u8); do \
            test $${range\#*@} -eq $$end && test $$(($${range%@*} % 188)) -eq 0 && \
                dd if=$$filesdir/$$name bs=188 skip=$$(($$end / 188)) count=$$(($${range%@*} / 188)) 2>/dev/null | \
                    od -An -v -tx1 | tr -d " \n" | grep -q "^\(474011.*\)*474000.*475000.*474100" && \
                end=$$(($$end + $${range%@*})) || exit; \
        done && \
        test $$end -eq $$(($$(wc -c < $$filesdir/$$name))) || exit; \
    done)
FATE_HLS_OUT-yes += fate-hlsenc-segment-size
fate-hlsenc-segment-size: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy $(SEGOUT_DIR)/direct.ts && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -hls_segment_size 9000 $(SEGOUT_DIR)/list.m3u8 && \
    same_packets "-i $(SEGOUT_DIR)/direct.ts" "-i $(SEGOUT_DIR)/list.m3u8" && list_files && \
    grep ts $$filesdir/list.m3u8 && $(SEGOUT_CHECK_RANGES)

# Two segments are listed, and as many others stay as the threshold says.
FATE_HLS_OUT-yes += fate-hlsenc-delete
fate-hlsenc-delete: CMD = output_dir && \
    $(foreach keep,1 2,mkdir $$filesdir/$(keep) && \
        ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 2 -hls_flags delete_segments -hls_delete_threshold $(keep) \
            $(SEGOUT_DIR)/$(keep)/seg.m3u8 &&) \
    list_files && $(SEGOUT_M3U8_LIVE) $$filesdir/1/seg.m3u8

# The tags of the old segments stay, and the new ones start with a discontinuity.
FATE_HLS_OUT-yes += fate-hlsenc-append
fate-hlsenc-append: CMD = output_dir && \
    printf "%s\n" "\#EXTM3U" "\#EXT-X-VERSION:3" "\#EXT-X-TARGETDURATION:9" "\#EXT-X-MEDIA-SEQUENCE:40" "\#EXT-X-DISCONTINUITY-SEQUENCE:3" \
        "\#EXTINF:8.25," old40.ts "\#EXT-X-DISCONTINUITY" "\#EXTINF:7.25," "\#EXT-X-PROGRAM-DATE-TIME:2020-01-15T12:00:00.250+0000" old41.ts \
        "\#EXTINF:6.5," old42.ts "\#EXT-X-ENDLIST" > $$filesdir/old.m3u8 && \
    $(foreach name,old40.ts old41.ts old42.ts,echo old > $$filesdir/$(name) &&) \
    $(foreach size,0 7,cp $$filesdir/old.m3u8 $$filesdir/list.m3u8 && \
        ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size $(size) -hls_flags append_list $(SEGOUT_DIR)/list.m3u8 && \
        $(SEGOUT_M3U8_LIVE) $$filesdir/list.m3u8 &&) \
    list_files

# The old segment keeps its key.
FATE_HLS_OUT-$(CONFIG_CRYPTO_PROTOCOL) += fate-hlsenc-append-encrypted
fate-hlsenc-append-encrypted: CMD = output_dir && \
    printf "%s\n" "\#EXTM3U" "\#EXT-X-MEDIA-SEQUENCE:40" "\#EXT-X-KEY:METHOD=AES-128,URI=\"old.key\",IV=0x000102030405060708090a0b0c0d0e0f" \
        "\#EXTINF:8.5," old40.ts > $$filesdir/list.m3u8 && \
    $(foreach name,old40.ts old.key,echo old > $$filesdir/$(name) &&) \
    printf "0123456789abcdef" > $$filesdir/new.key && \
    printf "new.key\n$(SEGOUT_DIR)/new.key\n00112233445566778899aabbccddeeff\n" > $$filesdir/info && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -hls_flags append_list -hls_key_info_file $(SEGOUT_DIR)/info $(SEGOUT_DIR)/list.m3u8 && \
    $(SEGOUT_M3U8_LIVE) $$filesdir/list.m3u8

# Two videos that share two audio renditions
SEGOUT_VARIANT = ffmpeg $(SEGOUT_IN2) -map $(2) -c copy -y $(SEGOUT_DIR)/direct.ts && \
    same_packets "-i $(SEGOUT_DIR)/direct.ts" "-i $(SEGOUT_DIR)/$(1)/list.m3u8"
FATE_HLS_OUT-yes += fate-hlsenc-variant-audio
fate-hlsenc-variant-audio: CMD = output_dir && \
    $(SEGOUT_RUN) $(SEGOUT_IN_4) $(SEGOUT_HLS) -hls_list_size 0 -master_pl_name master.m3u8 \
        -var_stream_map "a:0,agroup:snd,name:en,language:eng a:1,agroup:snd,name:fr,language:fre,default:yes v:0,agroup:snd,name:low v:1,agroup:snd,name:high" \
        $(SEGOUT_DIR)/%v/list.m3u8 && \
    $(SEGOUT_M3U8) $$filesdir/master.m3u8 && \
    $(call SEGOUT_VARIANT,en,0:a) && $(call SEGOUT_VARIANT,low,0:v) && $(call SEGOUT_VARIANT,fr,1:a) && $(call SEGOUT_VARIANT,high,1:v)

# Variants without names are numbered.
FATE_HLS_OUT-yes += fate-hlsenc-variant-delete
fate-hlsenc-variant-delete: CMD = output_dir && \
    $(SEGOUT_RUN) $(SEGOUT_IN_4) $(SEGOUT_HLS) -hls_list_size 1 -hls_flags delete_segments -var_stream_map "v:0,a:0 v:1,a:1" \
        -hls_segment_filename $(SEGOUT_DIR)/v%v/%03d.ts $(SEGOUT_DIR)/v%v/list.m3u8 && \
    $(SEGOUT_RUN) $(SEGOUT_IN_4) $(SEGOUT_HLS) -hls_list_size 1 -hls_flags delete_segments -var_stream_map "v:0,a:0,name:x v:1,a:1,name:y" \
        -hls_segment_filename $(SEGOUT_DIR)/n%v/%03d.ts $(SEGOUT_DIR)/n%v/list.m3u8 && \
    list_files $(foreach dir,v0 v1 nx ny,&& (cd $$filesdir/$(dir) && ls $$(grep ts list.m3u8)))

# Only the second of the two videos has subtitles.
FATE_HLS_OUT-$(call ALLYES, SRT_DEMUXER SUBRIP_DECODER WEBVTT_ENCODER WEBVTT_MUXER) += fate-hlsenc-subtitles
fate-hlsenc-subtitles: CMD = output_dir && $(SEGOUT_SRT) && \
    $(SEGOUT_RUN) $(SEGOUT_IN2) -i $(SEGOUT_DIR)/in.srt -map 0:v -map 1:v -map 2 $(SEGOUT_HLS) -c:s webvtt -hls_list_size 0 \
        -master_pl_name master.m3u8 -hls_subtitle_path $(SEGOUT_DIR)/text%v.m3u8 \
        -var_stream_map "v:1 v:0,s:0,sgroup:txt,sname:words,language:eng" $(SEGOUT_DIR)/list%v.m3u8 && \
    list_files && $(SEGOUT_M3U8) $$filesdir/master.m3u8 $$filesdir/text1.m3u8 && \
    show_files list10.vtt list11.vtt list12.vtt list13.vtt list14.vtt list15.vtt

FATE_HLS_OUT-$(call ALLYES, SRT_DEMUXER SUBRIP_DECODER WEBVTT_ENCODER WEBVTT_MUXER) += fate-hlsenc-subtitles-delete
fate-hlsenc-subtitles-delete: CMD = output_dir && $(SEGOUT_SRT) && \
    ffmpeg $(SEGOUT_IN) -i $(SEGOUT_DIR)/in.srt -map 0 -map 1 $(SEGOUT_HLS) -c:s webvtt -hls_list_size 1 -hls_flags delete_segments \
        $(SEGOUT_DIR)/list.m3u8 && list_files && $(SEGOUT_M3U8_LIVE) $$filesdir/list_vtt.m3u8

# The old text segments stay in the playlist.
FATE_HLS_OUT-$(call ALLYES, SRT_DEMUXER SUBRIP_DECODER WEBVTT_ENCODER WEBVTT_MUXER) += fate-hlsenc-subtitles-append
fate-hlsenc-subtitles-append: CMD = output_dir && $(SEGOUT_SRT) && \
    printf "%s\n" "\#EXTM3U" "\#EXT-X-TARGETDURATION:9" "\#EXT-X-MEDIA-SEQUENCE:40" "\#EXTINF:8.5," list40.ts "\#EXTINF:7.5," list41.ts > $$filesdir/list.m3u8 && \
    sed "s/ts$$/vtt/" $$filesdir/list.m3u8 > $$filesdir/list_vtt.m3u8 && \
    $(foreach name,list40.ts list41.ts list40.vtt list41.vtt,echo old > $$filesdir/$(name) &&) \
    ffmpeg $(SEGOUT_IN) -i $(SEGOUT_DIR)/in.srt -map 0 -map 1 $(SEGOUT_HLS) -c:s webvtt -hls_list_size 0 -hls_flags append_list \
        $(SEGOUT_DIR)/list.m3u8 && list_files && $(SEGOUT_M3U8_LIVE) $$filesdir/list_vtt.m3u8 && show_files list40.vtt list41.vtt list42.vtt

FATE_HLS_OUT-yes += fate-hlsenc-captions
fate-hlsenc-captions: CMD = output_dir && \
    $(SEGOUT_RUN) $(SEGOUT_IN_4) $(SEGOUT_HLS) -master_pl_name master.m3u8 \
        -cc_stream_map "ccgroup:cc,instreamid:CC1,language:en ccgroup:cc,instreamid:CC3" \
        -var_stream_map "v:0,a:0,ccgroup:cc v:1,a:1" $(SEGOUT_DIR)/list%v.m3u8 && \
    $(SEGOUT_M3U8) $$filesdir/master.m3u8

# The duration is in microseconds.
SEGOUT_CHECK_SIZES = (for name in $$(grep ts $$filesdir/size.m3u8); do \
        test $$(expr $$name : "size-[0-5]-\([0-9]*\)") -eq $$(($$(wc -c < $$filesdir/$$name))) && echo same size || exit; \
    done)
FATE_HLS_OUT-yes += fate-hlsenc-second-level
fate-hlsenc-second-level: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -strftime 1 -hls_flags second_level_segment_index+second_level_segment_duration \
        -hls_segment_filename $(SEGOUT_DIR)/%%03d-%%08t.ts $(SEGOUT_DIR)/list.m3u8 && \
    list_files && grep ts $$filesdir/list.m3u8 && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -strftime 1 -hls_flags second_level_segment_index+second_level_segment_size \
        -hls_segment_filename $(SEGOUT_DIR)/size-%%d-%%s.ts $(SEGOUT_DIR)/size.m3u8 && \
    $(SEGOUT_CHECK_SIZES)

# Numbers from the clock of the target. The microseconds have to be between two
# runs with seconds, the date is only checked for its number of digits.
SEGOUT_NUMBER = ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -hls_start_number_source $(1) $(SEGOUT_DIR)/$(2)-.m3u8 && \
    $(2)=$$(sed -n "s/.*SEQUENCE://p" $$filesdir/$(2)-.m3u8) && grep -c "^$(2)-$$$(2).ts" $$filesdir/$(2)-.m3u8
FATE_HLS_OUT-yes += fate-hlsenc-start-number-source
fate-hlsenc-start-number-source: CMD = output_dir && \
    $(call SEGOUT_NUMBER,epoch,before) && $(call SEGOUT_NUMBER,epoch_us,us) && $(call SEGOUT_NUMBER,epoch,after) && \
    test $$before -gt 0 && test $${us%??????} -ge $$before && test $${us%??????} -le $$after && \
    $(call SEGOUT_NUMBER,datetime,date) && echo $$date | sed "s/[0-9]/N/g"

# A directory per segment, and the old files deleted
FATE_HLS_OUT-yes += fate-hlsenc-mkdir
fate-hlsenc-mkdir: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 2 -strftime 1 -strftime_mkdir 1 -hls_flags second_level_segment_index+delete_segments \
        -hls_segment_filename $(SEGOUT_DIR)/dir%%d/%%d.ts $(SEGOUT_DIR)/list.m3u8 && list_files

# independent_segments is dropped, segments do not start with keyframes. All are
# shorter than half a second, which makes the target duration 0.
FATE_HLS_OUT-yes += fate-hlsenc-split-by-time
fate-hlsenc-split-by-time: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy $(SEGOUT_DIR)/direct.ts && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy -bitexact -f hls -hls_time 0.35 -hls_list_size 0 -hls_flags split_by_time+independent_segments \
        -hls_base_url http://host/ $(SEGOUT_DIR)/list.m3u8 && \
    sed "s,http://host/,," $$filesdir/list.m3u8 > $$filesdir/local.m3u8 && \
    same_packets "-i $(SEGOUT_DIR)/direct.ts" "-i $(SEGOUT_DIR)/local.m3u8" && \
    sed /TARGETDURATION/d $$filesdir/list.m3u8

# An init section per variant, which is written again after each segment with
# hls_fmp4_init_resend
SEGOUT_FMP4 = mkdir $$filesdir/$(1) && \
    run ffmpeg$(PROGSSUF)$(EXESUF) -nostdin -v verbose $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_list_size 0 -hls_segment_type fmp4 -hls_fmp4_init_resend $(1) \
        -var_stream_map "v:0 a:0" $(SEGOUT_DIR)/$(1)/%v.m3u8 2>$$filesdir/log && \
    grep -c "Opening .*init_0.mp4. for writing" $$filesdir/log && grep -c "Opening .*init_1.mp4. for writing" $$filesdir/log && \
    grep -c m4s $$filesdir/$(1)/0.m3u8 && grep -c m4s $$filesdir/$(1)/1.m3u8 && \
    $(SEGOUT_RUN) $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -hls_segment_type fmp4 -hls_fmp4_init_resend $(1) -hls_fmp4_init_filename head-%v.mp4 \
        -var_stream_map "v:0,name:pic a:0,name:snd" $(SEGOUT_DIR)/$(1)/%v.m3u8
FATE_HLS_OUT-$(CONFIG_MP4_MUXER) += fate-hlsenc-variant-fmp4
fate-hlsenc-variant-fmp4: CMD = output_dir && $(call SEGOUT_FMP4,0) && $(call SEGOUT_FMP4,1) \
    $(foreach name,0 1 pic snd,&& grep MAP $$filesdir/0/$(name).m3u8) \
    $(foreach name,init_0 init_1 head-pic head-snd,&& cmp $$filesdir/0/$(name).mp4 $$filesdir/1/$(name).mp4)

FATE_HLS_OUT-yes += fate-hlsenc-refuse
fate-hlsenc-refuse: CMD = output_dir && printf "secret.key\n" > $$filesdir/nokey && \
    try_options "$(SEGOUT_IN) -map 0 $(SEGOUT_HLS)" $(SEGOUT_DIR)/list.m3u8 "-start_number 1" \
        "-hls_flags second_level_segment_index" "-hls_flags second_level_segment_size" "-hls_flags second_level_segment_duration" \
        "-hls_enc 1 -hls_enc_key short" "-hls_enc 1 -hls_enc_iv short" \
        "-hls_key_info_file $(SEGOUT_DIR)/missing" "-hls_key_info_file $(SEGOUT_DIR)/nokey" "-hls_segment_filename $(SEGOUT_DIR)/same.ts" && \
    try_options "$(SEGOUT_IN) -map 0:v $(SEGOUT_HLS)" $(SEGOUT_DIR)/list.m3u8 "-var_stream_map v:0" \
        "-var_stream_map v:0,v:0" "-var_stream_map v:0,v:9" "-var_stream_map v:x" "-var_stream_map v:0,color:red" && \
    try_options "$(SEGOUT_IN) -map 0 $(SEGOUT_HLS)" $(SEGOUT_DIR)/list.m3u8 "-cc_stream_map ccgroup:cc,instreamid:CC4" \
        "-cc_stream_map ccgroup:cc" "-cc_stream_map ccgroup:cc,instreamid:CC5" "-cc_stream_map ccgroup:cc,instreamid:SERVICE64" \
        "-cc_stream_map ccgroup:cc,instreamid:XDS" "-cc_stream_map ccgroup:cc,instreamid:CC4,color:red" \
    $(foreach name,list%v list l%v/%v,&& echo "$(name):" && try $(SEGOUT_IN) -map 0 $(SEGOUT_HLS) -var_stream_map "v:0 a:0" $(SEGOUT_DIR)/$(name).m3u8) && \
    echo "twice the same stream:" && try $(SEGOUT_IN) -map 0:v $(SEGOUT_HLS) -var_stream_map "v:0 v:0" $(SEGOUT_DIR)/list%v.m3u8

# A program per variant. The subtitles are not in the TS segments.
FATE_HLS_OUT_PROBE-$(call ALLYES, SRT_DEMUXER SUBRIP_DECODER WEBVTT_ENCODER WEBVTT_MUXER) += fate-hlsenc-program
fate-hlsenc-program: CMD = output_dir && $(SEGOUT_SRT) && \
    $(SEGOUT_RUN) $(SEGOUT_IN2) -i $(SEGOUT_DIR)/in.srt -map 0 -map 1 -map 2 $(SEGOUT_PROGRAMS) $(SEGOUT_HLS) -c:s webvtt \
        -var_stream_map "v:0,a:0 s:0,v:1,a:1" $(SEGOUT_DIR)/list%v-.m3u8 && \
    $(SEGOUT_PROBE) $(SEGOUT_DIR)/list0-0.ts && $(SEGOUT_PROBE) $(SEGOUT_DIR)/list1-0.ts

SEGOUT_HLS_DEPS = $(SEGOUT_DEPS) HLS_MUXER MPEGTS_MUXER HLS_DEMUXER MPEGTS_DEMUXER \
                  MPEG4VIDEO_PARSER MPEG4_DECODER MPEGAUDIO_PARSER
FATE_HLS_OUT-yes := $(if $(call ALLYES, $(SEGOUT_HLS_DEPS)), $(FATE_HLS_OUT-yes))
FATE_HLS_OUT_PROBE-yes := $(if $(call ALLYES, $(SEGOUT_HLS_DEPS) FFPROBE), $(FATE_HLS_OUT_PROBE-yes))
$(FATE_HLS_OUT-yes) $(FATE_HLS_OUT_PROBE-yes): $(SEGOUT_SRC) $(SEGOUT_SRC2)
FATE_SEGOUT_FFMPEG += $(FATE_HLS_OUT-yes)
FATE_SEGOUT_FFMPEG_FFPROBE += $(FATE_HLS_OUT_PROBE-yes)
fate-hlsenc: $(FATE_HLS_OUT-yes) $(FATE_HLS_OUT_PROBE-yes)

# smoothstreaming, where times are in units of 100 ns. The sample has a keyframe
# per second.
SEGOUT_ISM_IN = -i $(TARGET_SAMPLES)/filter/sample-in-issue-505.mov
SEGOUT_ISM    = -map 0 -c copy -bitexact -f smoothstreaming -min_frag_duration 500000

FATE_SMOOTH-yes += fate-smoothstreaming-manifest
fate-smoothstreaming-manifest: CMD = output_dir && \
    ffmpeg $(SEGOUT_ISM_IN) $(SEGOUT_ISM) $(SEGOUT_DIR)/out && list_files && show_files out/Manifest

# A FragmentInfo is the moof box at the start of its fragment. All fragments
# after a header give the packets of a plain ismv file.
SEGOUT_ISMV = -map 0:$(patsubst video,v,$(1:audio=a)) -c copy -bitexact -f ismv -movflags empty_moov+frag_custom
SEGOUT_FRAGMENTS = \
    ffmpeg $(SEGOUT_ISM_IN) $(call SEGOUT_ISMV,$(1)) $(SEGOUT_DIR)/$(1)-whole && \
    ffmpeg $(SEGOUT_ISM_IN) $(call SEGOUT_ISMV,$(1)) -t 0 $(SEGOUT_DIR)/$(1)-header && \
    joined="concat:$(SEGOUT_DIR)/$(1)-header" && \
    (for time in $(3); do \
        name="out/QualityLevels($(2))/Fragments($(1)=$$time)" && file="$$filesdir/$$name" && \
        set -- $$(od -An -v -tu1 -N 4 "$$file") && \
        dd if="$$file" bs=$$((($$1 << 24) + ($$2 << 16) + ($$3 << 8) + $$4)) count=1 2>/dev/null | \
            cmp - "$$filesdir/out/QualityLevels($(2))/FragmentInfo($(1)=$$time)" || exit; \
        joined="$$joined|$(SEGOUT_DIR)/$$name"; \
    done && same_packets "-i $(SEGOUT_DIR)/$(1)-whole" "-i $$joined")
FATE_SMOOTH-$(call ALLYES, CONCAT_PROTOCOL MOV_DEMUXER) += fate-smoothstreaming-fragments
fate-smoothstreaming-fragments: CMD = output_dir && \
    ffmpeg $(SEGOUT_ISM_IN) $(SEGOUT_ISM) $(SEGOUT_DIR)/out && \
    $(call SEGOUT_FRAGMENTS,video,712938,0 10000000 20000000 30000000) && \
    $(call SEGOUT_FRAGMENTS,audio,63971,0 10216780 20201361 30185941)

# The source has no bit rate, so it is measured and the directory renamed.
SEGOUT_CHECK_BITRATE = (for level in $$(sed -n "s/.* Bitrate=.\([0-9]*\).*/\1/p" $$filesdir/out/Manifest); do \
        test $$level -gt 0 && test -d "$$filesdir/out/QualityLevels($$level)" && echo renamed || exit; \
    done)
FATE_SMOOTH-$(CONFIG_MATROSKA_DEMUXER) += fate-smoothstreaming-bitrate
fate-smoothstreaming-bitrate: CMD = output_dir && \
    ffmpeg -i $(TARGET_SAMPLES)/mkv/1242-small.mkv $(SEGOUT_ISM) $(SEGOUT_DIR)/out && \
    $(SEGOUT_CHECK_BITRATE) && ! list_files | grep Tmp

# Two fragments stay on disk and one in the manifest.
FATE_SMOOTH-yes += fate-smoothstreaming-window
fate-smoothstreaming-window: CMD = output_dir && \
    ffmpeg $(SEGOUT_ISM_IN) $(SEGOUT_ISM) -window_size 1 -extra_window_size 1 -lookahead_count 0 $(SEGOUT_DIR)/out && \
    list_files && show_files out/Manifest

FATE_SMOOTH-yes += fate-smoothstreaming-remove
fate-smoothstreaming-remove: CMD = output_dir && \
    ffmpeg $(SEGOUT_ISM_IN) -remove_at_exit 1 $(SEGOUT_ISM) $(SEGOUT_DIR)/out && \
    echo "left:" && ls $$filesdir

FATE_SMOOTH-yes := $(if $(call FRAMECRC, MOV, , SMOOTHSTREAMING_MUXER ISMV_MUXER), $(FATE_SMOOTH-yes))
FATE_SEGOUT_SAMPLES += $(FATE_SMOOTH-yes)

# hds
FATE_HDS-$(call FRAMECRC, MOV, , HDS_MUXER) += fate-hds-remove
fate-hds-remove: CMD = output_dir && \
    $(foreach remove,0 1,ffmpeg $(SEGOUT_ISM_IN) -remove_at_exit $(remove) -map 0 -c copy -bitexact -f hds -min_frag_duration 500000 $(SEGOUT_DIR)/out$(remove) &&) \
    list_files && ls $$filesdir
FATE_SEGOUT_SAMPLES += $(FATE_HDS-yes)

# webm_chunk, where the header and all chunks give the packets of a plain WebM
# file. The looped sample has keyframes at 0, 0.333 and 0.666 s.
SEGOUT_VP9_IN = -stream_loop 2 -i $(TARGET_SAMPLES)/vp9-test-vectors/vp90-2-02-size-66x66.webm -map 0 -c copy -bitexact
FATE_WEBM_CHUNK-$(CONFIG_VP9_SUPERFRAME_BSF) += fate-webm-chunk-video
fate-webm-chunk-video: CMD = output_dir && \
    ffmpeg $(SEGOUT_VP9_IN) $(SEGOUT_DIR)/whole.webm && \
    ffmpeg $(SEGOUT_VP9_IN) -f webm_chunk -header $(SEGOUT_DIR)/header -chunk_start_index 5 $(SEGOUT_DIR)/%d.chk && \
    list_files && \
    same_packets "-i $(SEGOUT_DIR)/whole.webm" "-i concat:$(SEGOUT_DIR)/header|$(SEGOUT_DIR)/5.chk|$(SEGOUT_DIR)/6.chk|$(SEGOUT_DIR)/7.chk" && \
    framecrc -i "concat:$(SEGOUT_DIR)/header|$(SEGOUT_DIR)/6.chk" -copyts -c copy

SEGOUT_VORBIS_IN = -i $(TARGET_SAMPLES)/vp8/dash_audio1.webm -t 1 -map 0 -c copy -bitexact
FATE_WEBM_CHUNK-yes += fate-webm-chunk-audio
fate-webm-chunk-audio: CMD = output_dir && \
    ffmpeg $(SEGOUT_VORBIS_IN) $(SEGOUT_DIR)/whole.webm && \
    ffmpeg $(SEGOUT_VORBIS_IN) -f webm_chunk -header $(SEGOUT_DIR)/header -audio_chunk_duration 300 $(SEGOUT_DIR)/%d.chk && \
    list_files && \
    same_packets "-i $(SEGOUT_DIR)/whole.webm" "-i concat:$(SEGOUT_DIR)/header|$(SEGOUT_DIR)/0.chk|$(SEGOUT_DIR)/1.chk|$(SEGOUT_DIR)/2.chk|$(SEGOUT_DIR)/3.chk"

FATE_WEBM_CHUNK-$(CONFIG_VP9_SUPERFRAME_BSF) += fate-webm-chunk-refuse
fate-webm-chunk-refuse: CMD = output_dir && try_options "$(SEGOUT_VP9_IN) -f webm_chunk" "" \
    "-header $(SEGOUT_DIR)/header $(SEGOUT_DIR)/%d.chk" "$(SEGOUT_DIR)/%d.chk" \
    "-header $(SEGOUT_DIR)/missing/header $(SEGOUT_DIR)/%d.chk" "-header $(SEGOUT_DIR)/header $(SEGOUT_DIR)/missing/%d.chk"

FATE_WEBM_CHUNK-yes := $(if $(call FRAMECRC, MATROSKA, , WEBM_CHUNK_MUXER WEBM_MUXER CONCAT_PROTOCOL), $(FATE_WEBM_CHUNK-yes))
FATE_SEGOUT_SAMPLES += $(FATE_WEBM_CHUNK-yes)

# fifo
FATE_FIFO_OUT-$(CONFIG_SEGMENT_MUXER) += fate-fifo-muxer-format-opts
fate-fifo-muxer-format-opts: CMD = output_dir && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy -bitexact -f fifo -fifo_format segment -format_opts segment_format=framecrc:segment_times=2.2 $(SEGOUT_DIR)/part%d && \
    list_files && show_files part1

FATE_FIFO_OUT-yes += fate-fifo-muxer-errors
fate-fifo-muxer-errors: CMD = output_dir && \
    try_options "$(SEGOUT_IN) -map 0 -c copy -bitexact -f fifo -fifo_format framecrc" "" "-queue_size 2 $(SEGOUT_DIR)/good" \
        "$(SEGOUT_DIR)/missing/file" "-format_opts bogus=1 $(SEGOUT_DIR)/file" "-fifo_format bogus $(SEGOUT_DIR)/file" && \
    ffmpeg $(SEGOUT_IN) -map 0 -c copy -bitexact -f framecrc $(SEGOUT_DIR)/direct && cmp $$filesdir/direct $$filesdir/good

FATE_FIFO_OUT-yes := $(if $(call ALLYES, $(SEGOUT_DEPS) FIFO_MUXER), $(FATE_FIFO_OUT-yes))
$(FATE_FIFO_OUT-yes): $(SEGOUT_SRC) $(SEGOUT_SRC2)
FATE_SEGOUT_FFMPEG += $(FATE_FIFO_OUT-yes)
fate-fifo-muxer: $(FATE_FIFO_OUT-yes)

FATE_FFMPEG += $(FATE_SEGOUT_FFMPEG)
FATE_FFMPEG_FFPROBE += $(FATE_SEGOUT_FFMPEG_FFPROBE)
FATE_SAMPLES_FFMPEG += $(FATE_SEGOUT_SAMPLES)
fate-segmented-output: $(FATE_SEGOUT_FFMPEG) $(FATE_SEGOUT_FFMPEG_FFPROBE) $(if $(and $(SAMPLES),$(CONFIG_FFMPEG)),$(FATE_SEGOUT_SAMPLES))

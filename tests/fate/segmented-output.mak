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

FATE_FFMPEG += $(FATE_SEGOUT_FFMPEG)
FATE_FFMPEG_FFPROBE += $(FATE_SEGOUT_FFMPEG_FFPROBE)
FATE_SAMPLES_FFMPEG += $(FATE_SEGOUT_SAMPLES)
fate-segmented-output: $(FATE_SEGOUT_FFMPEG) $(FATE_SEGOUT_FFMPEG_FFPROBE) $(if $(and $(SAMPLES),$(CONFIG_FFMPEG)),$(FATE_SEGOUT_SAMPLES))

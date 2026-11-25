FATE_CAF_FFMPEG-$(call CRC, CAF) += fate-caf-demux
fate-caf-demux: CMD = crc -i $(TARGET_SAMPLES)/caf/caf-pcm16.caf -c copy

FATE_CAF_FFMPEG-$(call DEMMUX, CAF, FRAMECRC, PIPE_PROTOCOL) += fate-caf-ima4-demux
fate-caf-ima4-demux: CMD = framecrc -i $(TARGET_SAMPLES)/caf/ima4.caf -c copy

FATE_CAF_FFMPEG-$(call DEMMUX, CAF, FRAMECRC, PIPE_PROTOCOL) += fate-caf-ilbc-demux
fate-caf-ilbc-demux: CMD = framecrc -i $(TARGET_SAMPLES)/caf/ilbc.caf -c copy

FATE_CAF_FFMPEG-$(call DEMMUX, CAF, FRAMECRC, PIPE_PROTOCOL) += fate-caf-ima4-pipe
fate-caf-ima4-pipe: CMD = cat $(SAMPLES)/caf/ima4.caf | framecrc -i pipe: -c copy
fate-caf-ima4-pipe: REF = $(SRC_PATH)/tests/ref/fate/caf-ima4-demux

FATE_CAF_FFMPEG-$(call DEMMUX, CAF, FRAMECRC, PIPE_PROTOCOL) += fate-caf-ilbc-pipe
fate-caf-ilbc-pipe: CMD = cat $(SAMPLES)/caf/ilbc.caf | framecrc -i pipe: -c copy
fate-caf-ilbc-pipe: REF = $(SRC_PATH)/tests/ref/fate/caf-ilbc-demux

# Looped IMA4 stream copy writes a remainder exceeding one packet; the demuxer
# must ignore the invalid remainder and read through the last packet.
FATE_CAF_FFMPEG_FFPROBE-$(call REMUX, CAF) += fate-caf-ima4-loop-remux
fate-caf-ima4-loop-remux: CMD = stream_remux caf $(TARGET_SAMPLES)/caf/ima4.caf "-stream_loop 1" caf "" \
    "-ss 0.4" "-c copy" "-count_packets -show_entries stream=duration_ts,nb_read_packets -of compact"

FATE_CAF_FFMPEG_FFPROBE-$(call REMUX, CAF, MOV_DEMUXER) += fate-caf-alac-remux
fate-caf-alac-remux: CMD = transcode m4a $(TARGET_SAMPLES)/lossless-audio/inside.m4a caf "-map 0:a -c copy -metadata major_brand= " "-c copy -t 0.2" "-show_entries format_tags"

FATE_CAF_FFMPEG-$(call REMUX, CAF, AMR_DEMUXER AMR_PARSER) += fate-caf-amr_nb-remux
fate-caf-amr_nb-remux: CMD = transcode amr $(TARGET_SAMPLES)/amrnb/4.75k.amr caf "-c copy" "-c copy -t 0.2"

# Rounding each packet duration from a 999 Hz clock must not drop the last packet.
FATE_CAF_FFMPEG_FFPROBE-$(call REMUX, CAF, MOV_DEMUXER SETTS_BSF) += fate-caf-amr_wb-rounded-duration-remux
fate-caf-amr_wb-rounded-duration-remux: CMD = transcode mov $(TARGET_SAMPLES)/amrwb/seed-23k85.awb caf \
    "-c copy -bsf:a setts=time_base=1/999:prescale=1:duration=NEXT_PTS-PTS -frames:a 1000" \
    "-c copy -frames:a 2" "-count_packets -show_entries stream=duration_ts,nb_read_packets -of compact" \
    "" "" "-stream_loop 1"

# Two complete coded packets with 7 samples of priming and 11 of end discard.
FATE_CAF_FFMPEG_FFPROBE-$(call REMUX, CAF, MOV_DEMUXER TRIM_BSF) += fate-caf-amr_wb-skip-samples-remux
fate-caf-amr_wb-skip-samples-remux: CMD = transcode mov $(TARGET_SAMPLES)/amrwb/seed-23k85.awb caf \
    "-c copy -bsf:a trim=start=7:end=629" "-c copy" "-show_entries stream=initial_padding,duration_ts -of compact"

FATE_CAF_FFMPEG-$(call REMUX, CAF, MOV_DEMUXER) += fate-caf-qdm2-remux
fate-caf-qdm2-remux: CMD = transcode mov $(TARGET_SAMPLES)/qt-surge-suite/surge-2-16-B-QDM2.mov caf "-c copy" "-c copy -t 0.2"

FATE_CAF_FFMPEG-$(call REMUX, CAF, WAV_DEMUXER) += fate-caf-pcm_s24le-remux
fate-caf-pcm_s24le-remux: CMD = transcode wav $(TARGET_SAMPLES)/audio-reference/divertimenti_2ch_96kHz_s24.wav caf "-c copy" "-c copy -t 0.05"

FATE_CAF_FFMPEG-$(call REMUX, CAF, WAV_DEMUXER PCM_S24LE_DECODER \
                                   PCM_S24BE_ENCODER)            \
                              += fate-caf-pcm_s24-remux
fate-caf-pcm_s24-remux: CMD = transcode wav $(TARGET_SAMPLES)/audio-reference/divertimenti_2ch_96kHz_s24.wav caf "-c pcm_s24be" "-c copy -t 0.05"

FATE_CAF_FFMPEG-$(call REMUX, CAF, MOV_DEMUXER) += fate-caf-mace6-remux
fate-caf-mace6-remux: CMD = transcode mov $(TARGET_SAMPLES)/qtrle/Animation-16Greys.mov caf "-map 0:a -c copy" "-c copy -t 0.003"

# priming beyond the 16-bit OpusHead pre-skip
FATE_CAF_FFPROBE-$(call DEMDEC, CAF, OPUS) += fate-caf-opus-large-priming
fate-caf-opus-large-priming: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -show_data -show_entries stream=initial_padding,extradata $(TARGET_SAMPLES)/caf/opus-large-priming.caf

CAF_TEST_FILE = tests/data/fate/$(@:fate-%=%)
FATE_CAF_LOCAL-$(call ENCDEC, FLAC, CAF, WAV_DEMUXER PCM_S16LE_DECODER PCM_S16LE_ENCODER CRC_MUXER PIPE_PROTOCOL) += fate-caf-flac
fate-caf-flac: tests/data/asynth-48000-1.wav
fate-caf-flac: CLEANFILES = $(CAF_TEST_FILE).caf $(CAF_TEST_FILE)-copy.caf
fate-caf-flac: CMD = \
    ffmpeg -i $(TARGET_PATH)/tests/data/asynth-48000-1.wav -t 0.19 -c:a flac -frame_size 4608 -enc_time_base 1:1001 -y $(TARGET_PATH)/$(CAF_TEST_FILE).caf && \
    ffmpeg -nofind_stream_info -i $(TARGET_PATH)/$(CAF_TEST_FILE).caf -c copy -y $(TARGET_PATH)/$(CAF_TEST_FILE)-copy.caf && \
    cmp -s $(CAF_TEST_FILE).caf $(CAF_TEST_FILE)-copy.caf && \
    crc -xerror -i $(TARGET_PATH)/$(CAF_TEST_FILE)-copy.caf -c:a pcm_s16le && \
    probe -nofind_stream_info -show_entries stream=codec_name,codec_tag_string,duration_ts,nb_frames,bits_per_raw_sample,extradata_size -of compact $(TARGET_PATH)/$(CAF_TEST_FILE)-copy.caf

# The final ALAC packet codes 3584 samples and already omits the 512 unused slots.
FATE_CAF_LOCAL-$(call ENCDEC, ALAC, CAF, WAV_DEMUXER PCM_S16LE_DECODER ARESAMPLE_FILTER) += fate-caf-alac-short-block
fate-caf-alac-short-block: tests/data/asynth-48000-1.wav
fate-caf-alac-short-block: CLEANFILES = $(CAF_TEST_FILE).caf
fate-caf-alac-short-block: CMD = \
    ffmpeg -i $(TARGET_PATH)/tests/data/asynth-48000-1.wav -t 0.16 -auto_conversion_filters -c:a alac -y $(TARGET_PATH)/$(CAF_TEST_FILE).caf && \
    probe -show_entries stream=duration_ts,nb_frames:frame=nb_samples -of compact $(TARGET_PATH)/$(CAF_TEST_FILE).caf

# Shorten the last block from 4512 to 4501 samples, then give it a full
# 4608-sample slot in stts. Only 11 of the 107 remainder frames are coded.
FATE_CAF_LOCAL-$(call ENCDEC, FLAC, CAF, MOV_MUXER MOV_DEMUXER LAVFI_INDEV ANULLSRC_FILTER PCM_U8_DECODER ARESAMPLE_FILTER SETTS_BSF) += fate-caf-flac-edit
fate-caf-flac-edit: CLEANFILES = $(CAF_TEST_FILE)-short.mov $(CAF_TEST_FILE).mov $(CAF_TEST_FILE).caf
fate-caf-flac-edit: CMD = \
    ffmpeg -f lavfi -i anullsrc=r=48000:cl=7.1:d=0.19 -auto_conversion_filters -c:a flac -frame_size 4608 \
        -bsf:a "setts=duration=DURATION-11*eq(N\,1)" -movie_timescale 48000 -y $(TARGET_PATH)/$(CAF_TEST_FILE)-short.mov && \
    ffmpeg -i $(TARGET_PATH)/$(CAF_TEST_FILE)-short.mov -c copy -bsf:a setts=duration=4608 \
        -movie_timescale 48000 -y $(TARGET_PATH)/$(CAF_TEST_FILE).mov && \
    ffmpeg -i $(TARGET_PATH)/$(CAF_TEST_FILE).mov -c copy -y $(TARGET_PATH)/$(CAF_TEST_FILE).caf && \
    probe -nofind_stream_info -show_entries stream=channel_layout,duration_ts,nb_frames:packet=duration:packet_side_data=discard_padding \
        -of compact $(TARGET_PATH)/$(CAF_TEST_FILE).caf && \
    probe -show_entries frame=nb_samples -of compact $(TARGET_PATH)/$(CAF_TEST_FILE).caf

# The codec configuration supplies the depth when copying without probing.
# Check mFormatFlags in desc directly, as the decoder can infer the depth.
FATE_CAF_LOCAL-$(call ENCDEC, FLAC, CAF, MOV_MUXER MOV_DEMUXER WAV_DEMUXER PCM_S16LE_DECODER PCM_S24LE_ENCODER ARESAMPLE_FILTER VOLUME_FILTER CRC_MUXER PIPE_PROTOCOL) += fate-caf-flac-mov-depth
FATE_CAF_LOCAL-$(call ENCDEC, ALAC, CAF, MP4_MUXER MOV_DEMUXER WAV_DEMUXER PCM_S16LE_DECODER PCM_S24LE_ENCODER ARESAMPLE_FILTER VOLUME_FILTER CRC_MUXER PIPE_PROTOCOL) += fate-caf-alac-mp4-depth
CAF_DEPTH_TESTS = fate-caf-flac-mov-depth fate-caf-alac-mp4-depth
# Multiplication by 255/256 puts signal in the low byte of the 24-bit samples.
CAF_24BIT_OPTIONS = -auto_conversion_filters -af volume=255/256:precision=double -bits_per_raw_sample 24
fate-caf-flac-mov-depth: CAF_DEPTH_ENCODER = -c:a flac -sample_fmt s32 -frame_size 4608
fate-caf-alac-mp4-depth: CAF_DEPTH_ENCODER = -c:a alac -sample_fmt s32p
fate-caf-flac-mov-depth: CAF_DEPTH_FORMAT = mov
fate-caf-alac-mp4-depth: CAF_DEPTH_FORMAT = mp4
$(CAF_DEPTH_TESTS): tests/data/asynth-48000-1.wav
$(CAF_DEPTH_TESTS): CLEANFILES = $(CAF_TEST_FILE).$(CAF_DEPTH_FORMAT) $(CAF_TEST_FILE)-probe.caf $(CAF_TEST_FILE)-copy.caf
$(CAF_DEPTH_TESTS): CMD = \
    ffmpeg -i $(TARGET_PATH)/tests/data/asynth-48000-1.wav -t 0.192 $(CAF_DEPTH_ENCODER) $(CAF_24BIT_OPTIONS) -f $(CAF_DEPTH_FORMAT) -y $(TARGET_PATH)/$(CAF_TEST_FILE).$(CAF_DEPTH_FORMAT) && \
    ffmpeg -i $(TARGET_PATH)/$(CAF_TEST_FILE).$(CAF_DEPTH_FORMAT) -c copy -f caf -y $(TARGET_PATH)/$(CAF_TEST_FILE)-probe.caf && \
    ffmpeg -nofind_stream_info -i $(TARGET_PATH)/$(CAF_TEST_FILE).$(CAF_DEPTH_FORMAT) -c copy -f caf -y $(TARGET_PATH)/$(CAF_TEST_FILE)-copy.caf && \
    cmp -s $(CAF_TEST_FILE)-probe.caf $(CAF_TEST_FILE)-copy.caf && \
    od -An -tx1 -j 32 -N 4 $(CAF_TEST_FILE)-copy.caf | sed -n "1s/ //gp" && \
    crc -xerror -auto_conversion_filters -i $(TARGET_PATH)/$(CAF_TEST_FILE)-copy.caf -c:a pcm_s24le && \
    probe -nofind_stream_info -show_entries stream=codec_name,bits_per_raw_sample,extradata_size -of compact $(TARGET_PATH)/$(CAF_TEST_FILE)-copy.caf

# Header and WAVE cookie from an afconvert MS ADPCM packet copy, after an FC+LFE
# channel layout that the cookie must not clear.
FATE_CAF_LOCAL_FFPROBE-$(call ALLYES, CAF_DEMUXER PIPE_PROTOCOL) += fate-caf-cookie
fate-caf-cookie: CMD = \
    { printf "caff\000\001\000\000desc\000\000\000\000\000\000\000\040\100\347p" && \
      printf "\000\000\000\000\000ms\000\002\000\000\000\000\000\000\004\000\000\000\003\364\000\000" && \
      printf "\000\002\000\000\000\000chan\000\000\000\000\000\000\000\014" && \
      printf "\000\001\000\000\000\000\000\014\000\000\000\000kuki\000\000\000\000\000\000\000N\000\000\000\014f" && \
      printf "rmams\000\002\000\000\000\072ms\000\002\002\000\002\000\200\273\000\000" && \
      printf "\271\275\000\000\000\004\004\000\040\000\364\003\007\000\000\001\000\000\000\002\000\377\000" && \
      printf "\000\000\000\300\000\100\000\360\000\000\000\314\001\060\377\210\001\030\377\000\000\000\010" && \
      printf "\000\000\000\000data\000\000\000\000\000\000\000\004\000\000\000\000"; } | \
    probe -v error -nofind_stream_info -f caf -show_data \
          -show_entries stream=codec_name,channel_layout,extradata,extradata_size -of compact pipe:

FATE_FFMPEG_FFPROBE         += $(FATE_CAF_LOCAL-yes)
FATE_SAMPLES_FFMPEG         += $(FATE_CAF_FFMPEG-yes)
FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_CAF_FFMPEG_FFPROBE-yes)
FATE_SAMPLES_FFPROBE        += $(FATE_CAF_FFPROBE-yes)
FATE_FFPROBE                += $(FATE_CAF_LOCAL_FFPROBE-yes)
fate-caf: $(FATE_CAF_LOCAL_FFPROBE-yes) $(FATE_CAF_LOCAL-yes) $(FATE_CAF_FFMPEG-yes) $(FATE_CAF_FFMPEG_FFPROBE-yes) $(FATE_CAF_FFPROBE-yes)

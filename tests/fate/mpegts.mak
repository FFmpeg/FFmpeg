#
# Test probing MPEGTS format and codecs
#
PROBE_CODEC_NAME_COMMAND = \
    ffprobe$(PROGSSUF)$(EXESUF) -show_entries stream=codec_name \
    -print_format default -bitexact -v 0

FATE_MPEGTS_PROBE-$(call DEMDEC, MPEGTS, HEVC, LOAS_DEMUXER) += fate-mpegts-probe-latm
fate-mpegts-probe-latm: SRC = $(TARGET_SAMPLES)/mpegts/loewe.ts
fate-mpegts-probe-latm: CMD = run $(PROBE_CODEC_NAME_COMMAND) -i "$(SRC)"

FATE_MPEGTS_PROBE-$(call DEMDEC, MPEGTS, HEVC, LOAS_DEMUXER) += fate-mpegts-probe-show-program
fate-mpegts-probe-show-program: SRC = $(TARGET_SAMPLES)/mpegts/loewe.ts
fate-mpegts-probe-show-program: CMD = run $(PROBE_CODEC_NAME_COMMAND) -show_programs \
    -show_entries program=:program_tags=:program_stream_disposition=:program_stream_tags=:stream=codec_name -i "$(SRC)"

FATE_MPEGTS_PROBE-$(call DEMDEC, MPEGTS, HEVC, LOAS_DEMUXER) += fate-mpegts-probe-program-stream
fate-mpegts-probe-program-stream: SRC = $(TARGET_SAMPLES)/mpegts/loewe.ts
fate-mpegts-probe-program-stream: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -v 0 -bitexact \
    -select_streams p:769:v:0 -show_entries program_stream=codec_name -i "$(SRC)"


FATE_MPEGTS_PROBE-$(call DEMDEC, MPEGTS, HEVC, LOAS_DEMUXER) += fate-mpegts-probe-program
fate-mpegts-probe-program: SRC = $(TARGET_SAMPLES)/mpegts/loewe.ts
fate-mpegts-probe-program: CMD = run $(PROBE_CODEC_NAME_COMMAND) -select_streams p:769:v:0 -i "$(SRC)"


FATE_MPEGTS_PROBE-$(call DEMDEC, MPEGTS) += fate-mpegts-probe-pmt-merge
fate-mpegts-probe-pmt-merge: SRC = $(TARGET_SAMPLES)/mpegts/pmtchange.ts
fate-mpegts-probe-pmt-merge: CMD = run $(PROBE_CODEC_NAME_COMMAND) -merge_pmt_versions 1 -i "$(SRC)"

# Shanghai DTMB 522, program 301. The first PES starts inside a frame.
# A later frame spans two PES packets with the data alignment indicator clear.
FATE_MPEGTS_PROBE-$(call PARSERDEM, DRA, MPEGTS) += fate-mpegts-dra-demux
fate-mpegts-dra-demux: CMD = probe -v error -of compact -select_streams i:0x28a -show_data_hash sha256 \
    -show_entries packet=pts,dts,duration,size,data_hash:stream=codec_name,codec_tag_string,sample_rate,channels,id,time_base \
    $(TARGET_SAMPLES)/dra/shanghai-522-dra.ts

# Probe the radio excerpt on an unregistered private PID.
FATE_MPEGTS_FFMPEG_FFPROBE-$(call DEMMUX, DATA DRA MPEGTS, MPEGTS, PIPE_PROTOCOL) += fate-mpegts-dra-probe-private-frames
fate-mpegts-dra-probe-private-frames: CMD = ffmpeg -v error -f data -i $(TARGET_SAMPLES)/dra/cdr-02bf.dra \
    -map 0:d -c copy -f mpegts pipe:1 | \
    probe -v error -f mpegts -of compact -show_data_hash sha256 -show_entries stream=codec_name:packet=size,duration,data_hash pipe:

# Start and end on DRA+ frame boundaries. The second apparent header
# straddles a TS packet boundary. Only the middle PES is complete.
FATE_MPEGTS_FFMPEG_FFPROBE-$(call DEMMUX, DRA MPEGTS, MPEGTS, PIPE_PROTOCOL) += fate-mpegts-dra-recovery-probe
fate-mpegts-dra-recovery-probe: CMD = ffmpeg -v error -stream_loop 1 -f dra -i $(TARGET_SAMPLES)/dra/cdr-02bf.dra \
    -bitexact -c copy -pes_payload_size 320 -pat_period 0.001 -f mpegts pipe:1 | \
    dd bs=1 skip=590 count=1664 2>/dev/null | \
    probe -v error -of compact -show_data_hash sha256 -show_entries packet=size,data_hash:format=format_name pipe:

# The clip starts after the SBR configuration. The parser identifies the
# doubled rate. The PMT carries the mono core rate and channel count.
FATE_MPEGTS_FFMPEG_FFPROBE-$(call REMUX, MPEGTS, DRA_DEMUXER DRA_PARSER) += fate-mpegts-dra-plus-remux
fate-mpegts-dra-plus-remux: CMD = stream_remux dra $(TARGET_SAMPLES)/dra/cdr-02bf.dra "" mpegts \
    "" "" "-c:a copy" "-show_entries stream=codec_name,codec_tag_string -of compact"

# One-block frames are grouped into six blocks per packet, and PES packets that
# hold several access units are split again.
FATE_MPEGTS_FFMPEG_FFPROBE-$(call ALLYES, EAC3_DEMUXER AC3_PARSER MPEGTS_MUXER MPEGTS_DEMUXER FILE_PROTOCOL) += fate-mpegts-eac3-pes
fate-mpegts-eac3-pes: CLEANFILES = tests/data/mpegts-eac3-pes.ts tests/data/mpegts-eac3-pes2.ts
fate-mpegts-eac3-pes: CMD = ffmpeg -y -i $(TARGET_SAMPLES)/eac3/serenity_english_5.1_1536_small.eac3 -c copy -pes_payload_size 20000 $(TARGET_PATH)/tests/data/mpegts-eac3-pes.ts && \
    ffmpeg -y -fflags +noparse+nofillin -i $(TARGET_PATH)/tests/data/mpegts-eac3-pes.ts -c copy -copyinkf $(TARGET_PATH)/tests/data/mpegts-eac3-pes2.ts && \
    probe -v error -fflags +noparse+nofillin -show_entries packet=pts,size -of csv=p=0 $(TARGET_PATH)/tests/data/mpegts-eac3-pes2.ts

FATE_MPEGTS_FFMPEG_FFPROBE-$(call REMUX, MPEGTS, DRA_PARSER) += fate-mpegts-dra-remux
fate-mpegts-dra-remux: CMD = stream_remux mpegts $(TARGET_SAMPLES)/dra/shanghai-522-dra.ts "" mpegts \
    "-map 0:a:0" "" "-c:a copy" "-show_entries stream=codec_name,codec_tag_string -of compact"

FATE_MPEGTS_PROBE-$(call DEMDEC, MPEGTS, HEVC, LOAS_DEMUXER) += fate-mpegts-probe-program-compact
fate-mpegts-probe-program-compact: SRC = $(TARGET_SAMPLES)/mpegts/loewe.ts
fate-mpegts-probe-program-compact: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -v 0 -bitexact -of compact \
    -show_entries packet=stream_index,pts:packet_side_data_list:program=program_id,nb_streams:program_stream=index,codec_name \
    -read_intervals "%+\#2" -i "$(SRC)"

FATE_MPEGTS_FFMPEG_FFPROBE-$(call FRAMECRC, MOV, H264, H264_PARSER LCEVC_PARSER) += fate-mpegts-lcevc-h264-single-track
fate-mpegts-lcevc-h264-single-track: CMD = stream_demux mpegts $(TARGET_SAMPLES)/lcevc/L_H264_640x360p_8bit8bit_2D_dd.ts \
  "" "-c:v copy" \
  "-show_entries frame_side_data -export_side_data enhancements"

FATE_MPEGTS_FFMPEG_FFPROBE-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER LCEVC_PARSER) += fate-mpegts-lcevc-hevc-single-track
fate-mpegts-lcevc-hevc-single-track: CMD = stream_demux mpegts $(TARGET_SAMPLES)/lcevc/L_HEVC_640x360p_8bit8bit_2D_dd.ts \
  "" "-c:v copy" \
  "-show_entries frame_side_data -export_side_data enhancements"

FATE_MPEGTS_FFMPEG_FFPROBE-$(call FRAMECRC, MOV, VVC, VVC_PARSER LCEVC_PARSER) += fate-mpegts-lcevc-vvc-single-track
fate-mpegts-lcevc-vvc-single-track: CMD = stream_demux mpegts $(TARGET_SAMPLES)/lcevc/L_VVC_640x360p_8bit8bit_2D_dd.ts \
  "" "-c:v copy" \
  "-show_entries frame_side_data -export_side_data enhancements"

FATE_MPEGTS_FFMPEG_FFPROBE-$(call FRAMECRC, MOV, H264, H264_PARSER LCEVC_PARSER) += fate-mpegts-lcevc-h264-dual-track
fate-mpegts-lcevc-h264-dual-track: CMD = stream_demux mpegts $(TARGET_SAMPLES)/lcevc/L_H264_640x360p_8bit8bit_2D_dd_dualTrack.ts \
  "" "-c:v copy -map 0:1" \
  "-show_entries stream_group=index,id,nb_streams,type:stream=index,id,codec_name"

FATE_MPEGTS_FFMPEG_FFPROBE-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER LCEVC_PARSER) += fate-mpegts-lcevc-hevc-dual-track
fate-mpegts-lcevc-hevc-dual-track: CMD = stream_demux mpegts $(TARGET_SAMPLES)/lcevc/L_HEVC_640x360p_8bit8bit_2D_dd_dualTrack.ts \
  "" "-c:v copy -map 0:1" \
  "-show_entries stream_group=index,id,nb_streams,type:stream=index,id,codec_name"

FATE_MPEGTS_FFMPEG_FFPROBE-$(call FRAMECRC, MOV, VVC, VVC_PARSER LCEVC_PARSER) += fate-mpegts-lcevc-vvc-dual-track
fate-mpegts-lcevc-vvc-dual-track: CMD = stream_demux mpegts $(TARGET_SAMPLES)/lcevc/L_VVC_640x360p_8bit8bit_2D_dd_dualTrack.ts \
  "" "-c:v copy -map 0:1" \
  "-show_entries stream_group=index,id,nb_streams,type:stream=index,id,codec_name"

# The subtitling descriptor must keep the type of a stream for the hard of
# hearing (0x2x) when the encoder supplies the type itself, and must not
# touch the types of a record holding several subtitle services.
FATE_MPEGTS_FFMPEG_FFPROBE-$(call FRAMECRC, MPEGTS, DVBSUB, DVBSUB_ENCODER DVBSUB_PARSER MPEGTS_MUXER) += fate-mpegts-dvbsub-hearing-impaired
fate-mpegts-dvbsub-hearing-impaired: CMD = transcode mpegts $(TARGET_SAMPLES)/sub/dvbsubtest_filter.ts mpegts \
  "-map 0:s -c dvbsub -disposition:s:0 hearing_impaired" "-map 0:s -c copy" \
  "-show_entries stream_disposition=hearing_impaired -of default=nw=1:nk=1"

FATE_MPEGTS_FFMPEG_FFPROBE-$(call ALLYES, MPEGTS_MUXER MPEGTS_DEMUXER DVBSUB_DECODER DVBSUB_PARSER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mpegts-dvbsub-multi-service
fate-mpegts-dvbsub-multi-service: CMD = \
  ffmpeg -i $(TARGET_SAMPLES)/sub/dvbsubtest_filter.ts -map 0:s -c copy \
  -metadata:s:0 language=eng,deu -bitexact -f mpegts - | \
  ffmpeg -i pipe: -map 0:s -c copy -disposition:s:0 hearing_impaired -bitexact -f mpegts - | \
  probe -count_packets -show_entries stream_disposition=hearing_impaired -of default=nw=1:nk=1 pipe:

# 16x16 raw video, one frame of 384 bytes every 40 ms
MPEGTS_VIDEO = -f lavfi -i color=s=16x16:r=25:d=0.4,format=yuv420p -c:v rawvideo
MPEGTS_VIDEO_DEPS = LAVFI_INDEV COLOR_FILTER FORMAT_FILTER WRAPPED_AVFRAME_DECODER RAWVIDEO_ENCODER MPEGTS_MUXER FILE_PROTOCOL PIPE_PROTOCOL
MPEGTS_TMP = $(TARGET_PATH)/tests/data/$(@:fate-%=%).ts
# mpegtsraw gives every TS packet the time that follows from the PCRs around it
MPEGTS_PCRS = probe -v error -f mpegtsraw -compute_pcr 1 -show_entries stream=bit_rate:packet=pts,duration -of compact $(MPEGTS_TMP)
MPEGTS_BYTES = probe -v error -f rawvideo -pixel_format gray -show_data -show_entries packet=data -of default=nk=1:nw=1

# 188 * 8 * 27000000 / 500000 = 81216 ticks per packet
FATE_MPEGTS_PCR = fate-mpegts-raw-m2ts fate-mpegts-pcr-negative fate-mpegts-pcr-pid
FATE_MPEGTS_SYNTH-$(call ALLYES, $(MPEGTS_VIDEO_DEPS) MPEGTSRAW_DEMUXER) += $(FATE_MPEGTS_PCR)
$(FATE_MPEGTS_PCR): CLEANFILES = tests/data/$(@:fate-%=%).ts
fate-mpegts-raw-m2ts: CMD = ffmpeg $(MPEGTS_VIDEO) -frames:v 2 -muxdelay 0.5 -muxrate 500k -mpegts_m2ts_mode 1 -y $(MPEGTS_TMP) && $(MPEGTS_PCRS)
# the PCR starts below 0 and wraps at 2^33 * 300
fate-mpegts-pcr-negative: CMD = ffmpeg $(MPEGTS_VIDEO) -frames:v 3 -muxdelay 0.5 -muxrate 500k -mpegts_copyts 1 -avoid_negative_ts disabled \
    -output_ts_offset -0.3 -y $(MPEGTS_TMP) && $(MPEGTS_PCRS)
# every second frame has a PCR, 0.08 s or 2160000 ticks apart
fate-mpegts-pcr-pid: CMD = ffmpeg $(MPEGTS_VIDEO) -frames:v 6 -pcr_period 80 -mpegts_pcr_pid 0x90 -y $(MPEGTS_TMP) && $(MPEGTS_PCRS)

# the arrival time in the first 4 bytes is the low 30 bits of a PCR just above 2^30
FATE_MPEGTS_SYNTH-$(call ALLYES, $(MPEGTS_VIDEO_DEPS) RAWVIDEO_DEMUXER) += fate-mpegts-m2ts-arrival-wrap
fate-mpegts-m2ts-arrival-wrap: CLEANFILES = tests/data/mpegts-m2ts-arrival-wrap.ts
fate-mpegts-m2ts-arrival-wrap: CMD = ffmpeg $(MPEGTS_VIDEO) -frames:v 1 -muxdelay 0.5 -muxrate 5M -mpegts_m2ts_mode 1 -output_ts_offset 39.27 -y $(MPEGTS_TMP) && \
    $(MPEGTS_BYTES) -video_size 192x1 -read_intervals "%+\#1" $(MPEGTS_TMP)

# SDT, PAT, PMT and NIT
FATE_MPEGTS_FFMPEG_FFPROBE-$(call ALLYES, MP3_DEMUXER MPEGAUDIO_PARSER MPEGTS_MUXER RAWVIDEO_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mpegts-tables
fate-mpegts-tables: CLEANFILES = tests/data/mpegts-tables.ts
fate-mpegts-tables: CMD = ffmpeg -i $(TARGET_SAMPLES)/mp3-conformance/compl.bit -c copy -t 0.05 -mpegts_flags nit -mpegts_service_id 0x1234 \
    -mpegts_transport_stream_id 0x2345 -mpegts_original_network_id 0x3456 -mpegts_service_type advanced_codec_digital_hdtv \
    -metadata service_name=News -metadata service_provider=Provider -y $(MPEGTS_TMP) && \
    $(MPEGTS_BYTES) -video_size 188x1 -read_intervals "%+\#4" $(MPEGTS_TMP)

# the PCR of each program is on one of its own streams
FATE_MPEGTS_SYNTH-$(call ALLYES, $(MPEGTS_VIDEO_DEPS) MPEGTS_DEMUXER) += fate-mpegts-programs
fate-mpegts-programs: CMD = ffmpeg $(MPEGTS_VIDEO) -map 0 -map 0 -map 0 -program program_num=10:title=News:st=0:st=1 -program program_num=20:title=Music:st=2 -f mpegts - | \
    probe -v error -show_entries program=program_id,pmt_pid,pcr_pid:program_tags:program_stream=id -of compact pipe:

FATE_MPEGTS_FFMPEG_FFPROBE-$(call ALLYES, MP3_DEMUXER MPEGAUDIO_PARSER MPEGTS_MUXER MPEGTS_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mpegts-languages
fate-mpegts-languages: CMD = ffmpeg -i $(TARGET_SAMPLES)/mp3-conformance/compl.bit -map 0 -map 0 -map 0 -c copy -t 0.05 -metadata:s:0 language=deu,fra \
    -metadata:s:1 language=eng -disposition:1 hearing_impaired -metadata:s:2 language=eng -disposition:2 visual_impaired -f mpegts - | \
    probe -v error -show_entries stream=index:stream_tags=language:stream_disposition=hearing_impaired,visual_impaired -of compact pipe:

# codec_tag is the stream type, 82 for DTS and DTS-ES, 85 for DTS-HD HRA and 86 for DTS-HD MA
FATE_MPEGTS_FFMPEG_FFPROBE-$(call ALLYES, DTSHD_DEMUXER TRUEHD_DEMUXER SUP_DEMUXER DCA_PARSER MLP_PARSER DCA_DECODER \
                                          MPEGTS_MUXER MPEGTS_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mpegts-m2ts-types
fate-mpegts-m2ts-types: CMD = ffmpeg $(foreach F,dts/dcadec-suite/core_51_24_48_768_0.dtshd dts/dcadec-suite/xch_61_24_48_768.dtshd \
    dts/dcadec-suite/xbr_51_24_48_3840.dtshd dts/dcadec-suite/xll_51_24_48_768.dtshd truehd/atmos.thd sub/pgs_sub.sup,-i $(TARGET_SAMPLES)/$(F)) \
    -map 0 -map 1 -map 2 -map 3 -map 4 -map 5 -c copy -t 0.01 -mpegts_m2ts_mode 1 -f mpegts - | \
    probe -v error -show_entries stream=id,codec_name,codec_tag -of compact pipe:

# only the extradata has parameter sets, so nothing decodes if the muxer does not repeat them
define FATE_MPEGTS_PARAMETER_SETS
FATE_MPEGTS_FFMPEG-$$(call FRAMECRC, $(2) MPEGTS, $(2), $(2)_PARSER CBS_$(5) MPEGTS_MUXER EXTRACT_EXTRADATA_BSF FILTER_UNITS_BSF SETTS_BSF) += fate-mpegts-$(1)-parameter-sets
fate-mpegts-$(1)-parameter-sets: CMD = ffmpeg -i $$(TARGET_SAMPLES)/$(3) -c copy -frames:v 5 -bsf:v filter_units=remove_types=$(4),setts=N/25/TB -strict strict -f mpegts - | \
    framecrc -i pipe:
endef
$(eval $(call FATE_MPEGTS_PARAMETER_SETS,h264,H264,h264-conformance/AUD_MW_E.264,7-8,H264))
$(eval $(call FATE_MPEGTS_PARAMETER_SETS,hevc,HEVC,hevc-conformance/cip_B_NEC_3.bit,32-34,H265))
$(eval $(call FATE_MPEGTS_PARAMETER_SETS,vvc,VVC,vvc-conformance/CodingToolsSets_A_2.bit,14-16,H266))

# 120 samples to skip at the start and one at the end, after the 7ff0 and 7fe8 headers
FATE_MPEGTS_FFMPEG_FFPROBE-$(call ALLYES, MOV_DEMUXER OPUS_PARSER MPEGTS_MUXER MPEGTS_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mpegts-opus-trim
fate-mpegts-opus-trim: CMD = ffmpeg -i $(TARGET_SAMPLES)/mov/opus-timescale32000-trim.mp4 -c copy -f mpegts - | \
    probe -v error -fflags +noparse+nofillin -show_data -show_entries packet=pts,data -of compact pipe:

FATE_MPEGTS_FFMPEG_FFPROBE-$(call ALLYES, MPEGTS_MUXER MPEGTS_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mpegts-arib-caption
fate-mpegts-arib-caption: CMD = ffmpeg -i $(TARGET_SAMPLES)/sub/aribcaption_clear.ts -map 0:s -c copy -f mpegts - | \
    probe -v error -show_entries stream=codec_name,profile:packet=pts,size -of compact pipe:

FATE_FFMPEG_FFPROBE  += $(FATE_MPEGTS_SYNTH-yes)
FATE_SAMPLES_FFMPEG  += $(FATE_MPEGTS_FFMPEG-yes)
FATE_SAMPLES_FFPROBE += $(FATE_MPEGTS_PROBE-yes)
FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_MPEGTS_FFMPEG_FFPROBE-yes)

fate-mpegts: $(FATE_MPEGTS_PROBE-yes) $(FATE_MPEGTS_FFMPEG_FFPROBE-yes) $(FATE_MPEGTS_SYNTH-yes) $(FATE_MPEGTS_FFMPEG-yes)

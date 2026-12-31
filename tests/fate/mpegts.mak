#
# Test probing MPEGTS format and codecs
#
PROBE_CODEC_NAME_COMMAND = \
    probe -show_entries stream=codec_name \
    -print_format default -v 0

FATE_MPEGTS_PROBE-$(call DEMDEC, MPEGTS, HEVC, LOAS_DEMUXER) += fate-mpegts-probe-latm
fate-mpegts-probe-latm: SRC = $(TARGET_SAMPLES)/mpegts/loewe.ts
fate-mpegts-probe-latm: CMD = $(PROBE_CODEC_NAME_COMMAND) -i "$(SRC)"

FATE_MPEGTS_PROBE-$(call DEMDEC, MPEGTS, HEVC, LOAS_DEMUXER) += fate-mpegts-probe-show-program
fate-mpegts-probe-show-program: SRC = $(TARGET_SAMPLES)/mpegts/loewe.ts
fate-mpegts-probe-show-program: CMD = $(PROBE_CODEC_NAME_COMMAND) -show_programs \
    -show_entries program=:program_tags=:program_stream_disposition=:program_stream_tags=:stream=codec_name -i "$(SRC)"

FATE_MPEGTS_PROBE-$(call DEMDEC, MPEGTS, HEVC, LOAS_DEMUXER) += fate-mpegts-probe-program-stream
fate-mpegts-probe-program-stream: SRC = $(TARGET_SAMPLES)/mpegts/loewe.ts
fate-mpegts-probe-program-stream: CMD = probe -v 0 \
    -select_streams p:769:v:0 -show_entries program_stream=codec_name -i "$(SRC)"


FATE_MPEGTS_PROBE-$(call DEMDEC, MPEGTS, HEVC, LOAS_DEMUXER) += fate-mpegts-probe-program
fate-mpegts-probe-program: SRC = $(TARGET_SAMPLES)/mpegts/loewe.ts
fate-mpegts-probe-program: CMD = $(PROBE_CODEC_NAME_COMMAND) -select_streams p:769:v:0 -i "$(SRC)"


FATE_MPEGTS_PROBE-$(call DEMDEC, MPEGTS) += fate-mpegts-probe-pmt-merge
fate-mpegts-probe-pmt-merge: SRC = $(TARGET_SAMPLES)/mpegts/pmtchange.ts
fate-mpegts-probe-pmt-merge: CMD = $(PROBE_CODEC_NAME_COMMAND) -merge_pmt_versions 1 -i "$(SRC)"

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
fate-mpegts-probe-program-compact: CMD = probe -v 0 -of compact \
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

# the offset puts the PCR at -41 s, below -2^30 ticks, so it wraps
FATE_MPEGTS_FFMPEG_FFPROBE-$(call REMUX, MPEGTS MPEGTSRAW, DTSHD_DEMUXER) += fate-mpegts-m2ts-pcr
fate-mpegts-m2ts-pcr: CMD = stream_remux dtshd $(TARGET_SAMPLES)/dts/dcadec-suite/core_51_24_48_768_0.dtshd "" mpegts \
    "-frames:a 4 -mpegts_m2ts_mode 1 -muxrate 1M -mpegts_copyts 1 -avoid_negative_ts disabled -output_ts_offset -41" \
    "-copyts -f mpegtsraw -compute_pcr 1" "-map 0 -c copy" "-f mpegtsraw -show_entries stream=bit_rate -of compact"

FATE_MPEGTS_FFMPEG_FFPROBE-$(call REMUX, MPEGTS MPEGTSRAW, MPEGTS_DEMUXER H264_PARSER) += fate-mpegts-pcr-pid
fate-mpegts-pcr-pid: CMD = stream_remux mpegts $(TARGET_SAMPLES)/mpegts/h264small.ts "" mpegts \
    "-frames:v 15 -pcr_period 80 -mpegts_pcr_pid 0x90 -mpegts_service_id 0x1234 -metadata service_name=News -metadata service_provider=Provider" \
    "-copyts -f mpegtsraw -compute_pcr 1" "-map 0 -c copy -frames:d 20" \
    "-show_entries program=program_id,pcr_pid:program_tags:program_stream=id -of compact"

FATE_MPEGTS_PROBE-$(call ALLYES, MPEGTSRAW_DEMUXER PIPE_PROTOCOL) += fate-mpegts-raw-pipe
fate-mpegts-raw-pipe: CMD = cat $(SAMPLES)/mpegts/loewe.ts | probe -probesize 32 -f mpegtsraw -compute_pcr 1 -count_packets \
    -show_entries stream=nb_read_packets -of default=nw=1:nk=1 pipe:0

FATE_MPEGTS_PROBE-$(call ALLYES, MPEGTSRAW_DEMUXER PIPE_PROTOCOL) += fate-mpegts-raw-pipe-start
fate-mpegts-raw-pipe-start: CMD = cat $(SAMPLES)/cavs/avsplus-1080i-testcard.ts | probe -probesize 32 -f mpegtsraw -count_packets \
    -show_entries stream=start_pts,nb_read_packets -of compact pipe:0

FATE_MPEGTS_PROBE-$(call ALLYES, MPEGTSRAW_DEMUXER PIPE_PROTOCOL) += fate-mpegts-raw-pcr-pid-change
fate-mpegts-raw-pcr-pid-change: CMD = dd if=$(SAMPLES)/mpegts/pmtchange.ts bs=188 skip=800 2>/dev/null | probe -f mpegtsraw \
    -count_packets -show_entries stream=start_pts,bit_rate,nb_read_packets -of compact pipe:0

FATE_MPEGTS_FFMPEG_FFPROBE-$(call ALLYES, MP3_DEMUXER MPEGTS_MUXER MPEGTSRAW_DEMUXER PIPE_PROTOCOL) += fate-mpegts-raw-pcr-discontinuity
fate-mpegts-raw-pcr-discontinuity: MUX = ffmpeg -f mp3 -i $(TARGET_SAMPLES)/mp3-conformance/compl.bit -c copy -frames:a 1 -muxrate 1M -muxdelay 0.5
fate-mpegts-raw-pcr-discontinuity: CMD = { $(MUX) -f mpegts - && $(MUX) -mpegts_flags initial_discontinuity -output_ts_offset 60 -f mpegts -; } | \
    probe -f mpegtsraw -count_packets -show_entries stream=start_pts,bit_rate,nb_read_packets -of compact pipe:0

FATE_MPEGTS_FFMPEG_FFPROBE-$(call REMUX, MPEGTS, MP3_DEMUXER) += fate-mpegts-tables
fate-mpegts-tables: CMD = stream_remux mp3 $(TARGET_SAMPLES)/mp3-conformance/compl.bit "" mpegts \
    "-map 0 -map 0 -map 0 -frames:a 1 -program st=0:st=1:program_num=10:title=News -program st=2:program_num=20:title=Music \
     -metadata:s:0 language=deu,fra -metadata:s:1 language=eng -disposition:1 hearing_impaired \
     -metadata:s:2 language=eng -disposition:2 visual_impaired -metadata service_provider=Provider -mpegts_flags nit \
     -mpegts_transport_stream_id 0x2345 -mpegts_original_network_id 0x3456 -mpegts_service_type advanced_codec_digital_hdtv" "" "-c copy" \
    "-of compact -show_entries program=program_id,pmt_pid,pcr_pid:program_tags:program_stream=id:program_stream_tags=language:program_stream_disposition=hearing_impaired,visual_impaired"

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
fate-mpegts-$(1)-parameter-sets: CMD = ffmpeg -i $$(TARGET_SAMPLES)/$(3) -c copy -frames:v 5 -bsf:v filter_units=remove_types=$(4),setts=N/25/TB -f mpegts - | \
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

FATE_SAMPLES_FFMPEG  += $(FATE_MPEGTS_FFMPEG-yes)
FATE_SAMPLES_FFPROBE += $(FATE_MPEGTS_PROBE-yes)
FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_MPEGTS_FFMPEG_FFPROBE-yes)

fate-mpegts: $(FATE_MPEGTS_PROBE-yes) $(FATE_MPEGTS_FFMPEG_FFPROBE-yes) $(FATE_MPEGTS_FFMPEG-yes)

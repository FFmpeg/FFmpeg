# Stream copies the audio of $(1), read with input options $(2), to $(3).ogg
# with output options $(4).
# Lists the first packets and the start of the copy, then the decoded sizes
# of the copy and of $(1) decoded with the same options, which match when the
# copy keeps the start and end trims.
OGG_COPY_TRIM = \
    ffmpeg $(2) -i $(1) -map 0:a -c copy -fflags +bitexact $(4) -f ogg -y $(TARGET_PATH)/$(3).ogg && \
    framecrc -i $(TARGET_PATH)/$(3).ogg -c copy -frames:a 6 && \
    probe -show_entries stream=start_time,initial_padding -of flat $(TARGET_PATH)/$(3).ogg && \
    ffmpeg -auto_conversion_filters -i $(TARGET_PATH)/$(3).ogg -f s16le -y $(TARGET_PATH)/$(3).copy.pcm && \
    ffmpeg -auto_conversion_filters $(2) -i $(1) -map 0:a -f s16le -y $(TARGET_PATH)/$(3).pcm && \
    echo "decoded copy: $$(($$(wc -c < $(3).copy.pcm))) bytes, decoded source: $$(($$(wc -c < $(3).pcm))) bytes"

# Muxes the audio of sample $(1) next to video whose only keyframe is at 0,
# to $(2).mkv: a cut then starts the copied audio at the beginning of the file.
OGG_COPY_TRIM_AV = \
    ffmpeg -i $(TARGET_SAMPLES)/mov/spherical.mov -i $(TARGET_SAMPLES)/$(1) \
           -map 0:v -map 1:a -c copy -t 2 -fflags +bitexact -f matroska -y $(TARGET_PATH)/$(2).mkv

# Cuts sample $(1) muxed with video at $(2) seconds, into $(3), with output
# options $(4).
OGG_COPY_TRIM_CUT = \
    $(call OGG_COPY_TRIM_AV,$(1),$(3)) && \
    $(call OGG_COPY_TRIM,$(TARGET_PATH)/$(3).mkv,-ss $(2),$(3),$(4))

# Whether the decoded copy $(1) is the start of the decoded source, for copies
# shorter than their source.
OGG_COPY_TRIM_PREFIX = \
    dd if=$(1).pcm of=$(1).prefix.pcm bs=1 count=$$(($$(wc -c < $(1).copy.pcm))) 2>/dev/null && \
    $(call OGG_CHAIN_COPY_COMPARE,$(1).prefix.pcm,$(1).copy.pcm,start of the decoded source)

# Whether $(1) read with input options $(2) decodes to the end of the decoded
# copy $(3).ogg, for copies playing samples before their start. Compared as
# floats: the rounding to 16 bits depends on the position in the output.
OGG_COPY_TRIM_SUFFIX = \
    ffmpeg -auto_conversion_filters -i $(TARGET_PATH)/$(3).ogg -f f32le -y $(TARGET_PATH)/$(3).copy.f32 && \
    ffmpeg -auto_conversion_filters $(2) -i $(1) -map 0:a -f f32le -y $(TARGET_PATH)/$(3).f32 && \
    tail -c $$(($$(wc -c < $(3).f32))) $(3).copy.f32 > $(3).suffix.f32 && \
    $(call OGG_CHAIN_COPY_COMPARE,$(3).f32,$(3).suffix.f32,end of the decoded copy)

# Number of packets of $(1) not starting at the end of the previous one.
OGG_COPY_TRIM_GAPS = \
    ogg_packets=$$(probe -show_entries packet=pts,duration -of csv=p=0 $(1)) && \
    printf "%s\n" "$$ogg_packets" | \
        awk -F, "NR > 1 && \$$1 != end { n++ } { end = \$$1 + \$$2 } END { print \"timestamp gaps: \" (n + 0) }"

OGG_COPY_TRIM_FILES = .ogg .copy.pcm .pcm
OGG_COPY_TRIM_DEPS = OGG_MUXER OGG_DEMUXER FRAMECRC_MUXER ARESAMPLE_FILTER \
                     PCM_S16LE_ENCODER PCM_S16LE_MUXER FILE_PROTOCOL PIPE_PROTOCOL
OGG_COPY_TRIM_AV_DEPS = MOV_DEMUXER MATROSKA_MUXER MATROSKA_DEMUXER H264_PARSER $(OGG_COPY_TRIM_DEPS)

# Opus cut 1.5 s after the start of the copy, more than the pre-skip field can hold.
OGG_COPY_TRIM_OPUS_CUT = tests/data/fate/ogg-copy-trim-opus-cut
FATE_OGG_COPY_TRIM-$(call ALLYES, OPUS_DECODER $(OGG_COPY_TRIM_AV_DEPS)) += fate-ogg-copy-trim-opus-cut
fate-ogg-copy-trim-opus-cut: CMD = $(call OGG_COPY_TRIM_CUT,audiomatch/tones_opus_48000_stereo.opus,1.5,$(OGG_COPY_TRIM_OPUS_CUT))
fate-ogg-copy-trim-opus-cut: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_CUT),.mkv $(OGG_COPY_TRIM_FILES))

# Opus cut 1 s after the start of the copy, which the pre-skip field can hold:
# only the pre-roll the decoder needs is kept either way.
OGG_COPY_TRIM_OPUS_PRESKIP = tests/data/fate/ogg-copy-trim-opus-cut-preskip
FATE_OGG_COPY_TRIM-$(call ALLYES, OPUS_DECODER $(OGG_COPY_TRIM_AV_DEPS)) += fate-ogg-copy-trim-opus-cut-preskip
fate-ogg-copy-trim-opus-cut-preskip: CMD = $(call OGG_COPY_TRIM_CUT,audiomatch/tones_opus_48000_stereo.opus,1.0,$(OGG_COPY_TRIM_OPUS_PRESKIP))
fate-ogg-copy-trim-opus-cut-preskip: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_PRESKIP),.mkv $(OGG_COPY_TRIM_FILES))

# The same cut keeping the 80 ms pre-roll of RFC 7845.
OGG_COPY_TRIM_OPUS_PREROLL = tests/data/fate/ogg-copy-trim-opus-cut-preroll
FATE_OGG_COPY_TRIM-$(call ALLYES, OPUS_DECODER $(OGG_COPY_TRIM_AV_DEPS)) += fate-ogg-copy-trim-opus-cut-preroll
fate-ogg-copy-trim-opus-cut-preroll: CMD = $(call OGG_COPY_TRIM_CUT,audiomatch/tones_opus_48000_stereo.opus,1.0,$(OGG_COPY_TRIM_OPUS_PREROLL),-start_preroll 0.08)
fate-ogg-copy-trim-opus-cut-preroll: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_PREROLL),.mkv $(OGG_COPY_TRIM_FILES))

# Opus copied whole: only the encoder priming is trimmed.
OGG_COPY_TRIM_OPUS_UNCUT = tests/data/fate/ogg-copy-trim-opus-uncut
FATE_OGG_COPY_TRIM-$(call ALLYES, OPUS_DECODER $(OGG_COPY_TRIM_AV_DEPS)) += fate-ogg-copy-trim-opus-uncut
fate-ogg-copy-trim-opus-uncut: CMD = $(call OGG_COPY_TRIM_AV,audiomatch/tones_opus_48000_stereo.opus,$(OGG_COPY_TRIM_OPUS_UNCUT)) && \
                                     $(call OGG_COPY_TRIM,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_UNCUT).mkv,,$(OGG_COPY_TRIM_OPUS_UNCUT))
fate-ogg-copy-trim-opus-uncut: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_UNCUT),.mkv $(OGG_COPY_TRIM_FILES))

OGG_COPY_TRIM_FLAC_CUT = tests/data/fate/ogg-copy-trim-flac-cut
FATE_OGG_COPY_TRIM-$(call ALLYES, FLAC_DEMUXER FLAC_DECODER $(OGG_COPY_TRIM_AV_DEPS)) += fate-ogg-copy-trim-flac-cut
fate-ogg-copy-trim-flac-cut: CMD = $(call OGG_COPY_TRIM_CUT,filter/hdcd.flac,1.3,$(OGG_COPY_TRIM_FLAC_CUT))
fate-ogg-copy-trim-flac-cut: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_FLAC_CUT),.mkv $(OGG_COPY_TRIM_FILES))

# FLAC cut within its first packet, which straddles the start.
OGG_COPY_TRIM_FLAC_STRADDLE = tests/data/fate/ogg-copy-trim-flac-straddle
FATE_OGG_COPY_TRIM-$(call ALLYES, FLAC_DEMUXER FLAC_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-flac-straddle
fate-ogg-copy-trim-flac-straddle: CMD = $(call OGG_COPY_TRIM,$(TARGET_SAMPLES)/filter/hdcd.flac,-ss 1.3,$(OGG_COPY_TRIM_FLAC_STRADDLE))
fate-ogg-copy-trim-flac-straddle: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_FLAC_STRADDLE),$(OGG_COPY_TRIM_FILES))

# Later links start at the timestamps of the end of the previous ones.
OGG_COPY_TRIM_OPUS_CHAINED = tests/data/fate/ogg-copy-trim-opus-chained
FATE_OGG_COPY_TRIM-$(call ALLYES, OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-chained
fate-ogg-copy-trim-opus-chained: CMD = $(call OGG_COPY_TRIM,$(TARGET_SAMPLES)/ogg-opus/chained-meta.ogg,,$(OGG_COPY_TRIM_OPUS_CHAINED))
fate-ogg-copy-trim-opus-chained: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_CHAINED),$(OGG_COPY_TRIM_FILES))

OGG_COPY_TRIM_VORBIS_CHAINED = tests/data/fate/ogg-copy-trim-vorbis-chained
FATE_OGG_COPY_TRIM-$(call ALLYES, VORBIS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-vorbis-chained
fate-ogg-copy-trim-vorbis-chained: CMD = $(call OGG_COPY_TRIM,$(TARGET_SAMPLES)/ogg-vorbis/chained-meta.ogg,,$(OGG_COPY_TRIM_VORBIS_CHAINED))
fate-ogg-copy-trim-vorbis-chained: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_VORBIS_CHAINED),$(OGG_COPY_TRIM_FILES))

OGG_COPY_TRIM_VORBIS_CUT = tests/data/fate/ogg-copy-trim-vorbis-cut
FATE_OGG_COPY_TRIM-$(call ALLYES, VORBIS_DECODER $(OGG_COPY_TRIM_AV_DEPS)) += fate-ogg-copy-trim-vorbis-cut
fate-ogg-copy-trim-vorbis-cut: CMD = $(call OGG_COPY_TRIM_CUT,ogg-vorbis/tos.ogg,1.3,$(OGG_COPY_TRIM_VORBIS_CUT)) && \
                                     $(call OGG_CHAIN_COPY_COMPARE,$(OGG_COPY_TRIM_VORBIS_CUT).pcm,$(OGG_COPY_TRIM_VORBIS_CUT).copy.pcm,decoded copy)
fate-ogg-copy-trim-vorbis-cut: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_VORBIS_CUT),.mkv $(OGG_COPY_TRIM_FILES))

# The same cut copying only the primer and the first packet, whose page then
# ends the link.
OGG_COPY_TRIM_VORBIS_SHORT = tests/data/fate/ogg-copy-trim-vorbis-cut-short
FATE_OGG_COPY_TRIM-$(call ALLYES, VORBIS_DECODER $(OGG_COPY_TRIM_AV_DEPS)) += fate-ogg-copy-trim-vorbis-cut-short
fate-ogg-copy-trim-vorbis-cut-short: CMD = $(call OGG_COPY_TRIM_CUT,ogg-vorbis/tos.ogg,1.3,$(OGG_COPY_TRIM_VORBIS_SHORT),-t 0.015) && \
                                           $(call OGG_COPY_TRIM_PREFIX,$(OGG_COPY_TRIM_VORBIS_SHORT))
fate-ogg-copy-trim-vorbis-cut-short: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_VORBIS_SHORT),.mkv .prefix.pcm $(OGG_COPY_TRIM_FILES))

# The primer and first packet of the cut recopied 3 ms later, with 200
# samples of end padding: part of the start skip is before the first sample.
OGG_COPY_TRIM_VORBIS_SHIFTED = tests/data/fate/ogg-copy-trim-vorbis-shifted
FATE_OGG_COPY_TRIM-$(call ALLYES, SETTS_BSF VORBIS_DECODER $(OGG_COPY_TRIM_AV_DEPS)) += fate-ogg-copy-trim-vorbis-shifted
fate-ogg-copy-trim-vorbis-shifted: CMD = \
    $(call OGG_COPY_TRIM_AV,ogg-vorbis/tos.ogg,$(OGG_COPY_TRIM_VORBIS_SHIFTED)) && \
    ffmpeg -ss 1.3 -i $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_SHIFTED).mkv -map 0:a -c copy \
           -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_SHIFTED).cut.ogg && \
    ffmpeg -copyts -i $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_SHIFTED).cut.ogg -map 0:a -c copy -frames:a 2 \
           -output_ts_offset 0.003 -bsf:a "setts=duration=if(eq(N\,1)\,DURATION-200\,DURATION)" \
           -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_SHIFTED).ogg && \
    probe -show_frames -show_entries frame=pts,nb_samples:frame_tags= \
          -of compact $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_SHIFTED).ogg
fate-ogg-copy-trim-vorbis-shifted: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_VORBIS_SHIFTED),.mkv .cut.ogg .ogg)

# Vorbis cut within its last packet, which carries an end trim.
OGG_COPY_TRIM_VORBIS_LAST = tests/data/fate/ogg-copy-trim-vorbis-cut-last
FATE_OGG_COPY_TRIM-$(call ALLYES, VORBIS_DECODER PCM_F32LE_ENCODER PCM_F32LE_MUXER $(OGG_COPY_TRIM_AV_DEPS)) += fate-ogg-copy-trim-vorbis-cut-last
fate-ogg-copy-trim-vorbis-cut-last: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/mov/spherical.mov -i $(TARGET_SAMPLES)/vorbis/6.ogg \
           -map 0:v -map 1:a -c copy -fflags +bitexact -f matroska -y $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_LAST).mkv && \
    $(call OGG_COPY_TRIM,$(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_LAST).mkv,-ss 5.836,$(OGG_COPY_TRIM_VORBIS_LAST)) && \
    $(call OGG_COPY_TRIM_SUFFIX,$(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_LAST).mkv,-ss 5.836,$(OGG_COPY_TRIM_VORBIS_LAST))
fate-ogg-copy-trim-vorbis-cut-last: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_VORBIS_LAST),.mkv .f32 .copy.f32 .suffix.f32 $(OGG_COPY_TRIM_FILES))

# The first Vorbis link through Matroska: the primer has PTS zero, and
# the first presented packet starts later.
OGG_COPY_TRIM_VORBIS_OFFSET = tests/data/fate/ogg-copy-trim-vorbis-offset
FATE_OGG_COPY_TRIM-$(call ALLYES, MATROSKA_MUXER MATROSKA_DEMUXER VORBIS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-vorbis-offset
fate-ogg-copy-trim-vorbis-offset: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/ogg-vorbis/chained-meta.ogg -c copy -frames:a 3 -fflags +bitexact -f matroska -y $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_OFFSET).mkv && \
    $(call OGG_COPY_TRIM,$(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_OFFSET).mkv,,$(OGG_COPY_TRIM_VORBIS_OFFSET)) && \
    $(call OGG_CHAIN_COPY_COMPARE,$(OGG_COPY_TRIM_VORBIS_OFFSET).pcm,$(OGG_COPY_TRIM_VORBIS_OFFSET).copy.pcm,decoded copy) && \
    probe -read_intervals "%+\#3,0%+\#3" -show_frames -show_entries frame=pts,nb_samples:frame_tags= \
          -of compact $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_OFFSET).ogg
fate-ogg-copy-trim-vorbis-offset: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_VORBIS_OFFSET),.mkv $(OGG_COPY_TRIM_FILES))

# A positive Vorbis start and an end trim in a link with two packets.
OGG_COPY_TRIM_VORBIS_OFFSET_END = tests/data/fate/ogg-copy-trim-vorbis-offset-end
FATE_OGG_COPY_TRIM-$(call ALLYES, SETTS_BSF VORBIS_DECODER OGG_MUXER OGG_DEMUXER FILE_PROTOCOL) += fate-ogg-copy-trim-vorbis-offset-end
fate-ogg-copy-trim-vorbis-offset-end: CMD = \
    ffmpeg -copyts -itsoffset 1 -i $(TARGET_SAMPLES)/ogg-vorbis/tos.ogg -map 0:a -c copy -frames:a 2 \
           -bsf:a "setts=duration=if(eq(N\,1)\,132\,DURATION)" -fflags +bitexact \
           -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_OFFSET_END).ogg && \
    probe -show_frames -show_entries frame=pts,nb_samples:frame_tags= \
          -of compact $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_OFFSET_END).ogg
fate-ogg-copy-trim-vorbis-offset-end: CLEANFILES = $(OGG_COPY_TRIM_VORBIS_OFFSET_END).ogg

# A duration hint on the first presented packet of a longer positive-start
# link must leave the primer available when seeking to the beginning.
OGG_COPY_TRIM_VORBIS_OFFSET_INTERIOR = tests/data/fate/ogg-copy-trim-vorbis-offset-interior
FATE_OGG_COPY_TRIM-$(call ALLYES, SETTS_BSF VORBIS_DECODER OGG_MUXER OGG_DEMUXER FILE_PROTOCOL) += fate-ogg-copy-trim-vorbis-offset-interior
fate-ogg-copy-trim-vorbis-offset-interior: CMD = \
    ffmpeg -copyts -itsoffset 1 -i $(TARGET_SAMPLES)/ogg-vorbis/tos.ogg -map 0:a -c copy -frames:a 10 \
           -bsf:a "setts=duration=if(eq(N\,1)\,132\,DURATION)" -fflags +bitexact \
           -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_OFFSET_INTERIOR).ogg && \
    probe -read_intervals "%+\#3,0%+\#3" -show_frames -show_entries frame=nb_samples:frame_tags= \
          -of compact $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_OFFSET_INTERIOR).ogg
fate-ogg-copy-trim-vorbis-offset-interior: CLEANFILES = $(OGG_COPY_TRIM_VORBIS_OFFSET_INTERIOR).ogg

# The primer and the first presented packet both at PTS zero.
OGG_COPY_TRIM_VORBIS_CLAMPED = tests/data/fate/ogg-copy-trim-vorbis-clamped
FATE_OGG_COPY_TRIM-$(call ALLYES, SETTS_BSF VORBIS_DECODER OGG_MUXER OGG_DEMUXER FILE_PROTOCOL) += fate-ogg-copy-trim-vorbis-clamped
fate-ogg-copy-trim-vorbis-clamped: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/ogg-vorbis/tos.ogg -map 0:a -c copy -frames:a 10 \
           -bsf:a "setts=ts=max(PTS\,0)" \
           -avoid_negative_ts disabled -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_CLAMPED).ogg && \
    probe -read_intervals "%+\#3" -show_frames -show_entries frame=pts,nb_samples:frame_tags= \
          -of compact $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_CLAMPED).ogg
fate-ogg-copy-trim-vorbis-clamped: CLEANFILES = $(OGG_COPY_TRIM_VORBIS_CLAMPED).ogg

# Vorbis link of its first packet alone, which presents nothing.
OGG_COPY_TRIM_VORBIS_PRIMER = tests/data/fate/ogg-copy-trim-vorbis-primer
FATE_OGG_COPY_TRIM-$(call ALLYES, VORBIS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-vorbis-primer
fate-ogg-copy-trim-vorbis-primer: CMD = $(call OGG_COPY_TRIM,$(TARGET_SAMPLES)/ogg-vorbis/tos.ogg,,$(OGG_COPY_TRIM_VORBIS_PRIMER),-frames:a 1)
fate-ogg-copy-trim-vorbis-primer: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_VORBIS_PRIMER),$(OGG_COPY_TRIM_FILES))

# The same link through a segment muxer without trailer: its explicit flush
# writes the primer.
OGG_COPY_TRIM_PRIMER_FLUSH = tests/data/fate/ogg-copy-trim-vorbis-primer-flush
FATE_OGG_COPY_TRIM-$(call ALLYES, SEGMENT_MUXER OGG_MUXER OGG_DEMUXER FILE_PROTOCOL) += fate-ogg-copy-trim-vorbis-primer-flush
fate-ogg-copy-trim-vorbis-primer-flush: libavformat/tests/ogg_pages$(EXESUF)
fate-ogg-copy-trim-vorbis-primer-flush: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/ogg-vorbis/tos.ogg -map 0:a -c copy -fflags +bitexact -frames:a 1 -avoid_negative_ts disabled \
           -f segment -segment_format ogg -segment_format_options serial_offset=1 \
           -write_header_trailer 0 -y $(TARGET_PATH)/$(OGG_COPY_TRIM_PRIMER_FLUSH)-%d.ogg && \
    run libavformat/tests/ogg_pages$(EXESUF) $(TARGET_PATH)/$(OGG_COPY_TRIM_PRIMER_FLUSH)-0.ogg
fate-ogg-copy-trim-vorbis-primer-flush: CLEANFILES = $(OGG_COPY_TRIM_PRIMER_FLUSH)-0.ogg

# Timestamps repeated across the start: the copy matches the one of the same
# packets with advancing timestamps.
OGG_COPY_TRIM_VORBIS_REPEATED = tests/data/fate/ogg-copy-trim-vorbis-repeated
FATE_OGG_COPY_TRIM-$(call ALLYES, SETTS_BSF $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-vorbis-repeated
fate-ogg-copy-trim-vorbis-repeated: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/vorbis/6.ogg -map 0:a -c copy \
           -bsf:a "setts=ts=if(lt(N\,20)\,-3128\,PTS-3000)" \
           -avoid_negative_ts disabled -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_REPEATED).ogg && \
    ffmpeg -i $(TARGET_SAMPLES)/vorbis/6.ogg -map 0:a -c copy \
           -bsf:a "setts=ts=PTS-3000" \
           -avoid_negative_ts disabled -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_VORBIS_REPEATED).control.ogg && \
    $(call OGG_CHAIN_COPY_COMPARE,$(OGG_COPY_TRIM_VORBIS_REPEATED).control.ogg,$(OGG_COPY_TRIM_VORBIS_REPEATED).ogg,copy)
fate-ogg-copy-trim-vorbis-repeated: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_VORBIS_REPEATED),.control.ogg .ogg)

# Vorbis whose MP4 edit list starts after the first second of samples.
OGG_COPY_TRIM_VORBIS_EDIT = tests/data/fate/ogg-copy-trim-vorbis-edit-list
FATE_OGG_COPY_TRIM-$(call ALLYES, MOV_DEMUXER VORBIS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-vorbis-edit-list
fate-ogg-copy-trim-vorbis-edit-list: CMD = $(call OGG_COPY_TRIM,$(TARGET_SAMPLES)/mov/mov_neg_first_pts_discard_vorbis.mp4,,$(OGG_COPY_TRIM_VORBIS_EDIT)) && \
                                           $(call OGG_CHAIN_COPY_COMPARE,$(OGG_COPY_TRIM_VORBIS_EDIT).pcm,$(OGG_COPY_TRIM_VORBIS_EDIT).copy.pcm,decoded copy)
fate-ogg-copy-trim-vorbis-edit-list: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_VORBIS_EDIT),$(OGG_COPY_TRIM_FILES))

# Opus from Matroska whose last packet carries an end trim.
OGG_COPY_TRIM_OPUS_END = tests/data/fate/ogg-copy-trim-opus-end
FATE_OGG_COPY_TRIM-$(call ALLYES, MATROSKA_DEMUXER OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-end
fate-ogg-copy-trim-opus-end: CMD = $(call OGG_COPY_TRIM,$(TARGET_SAMPLES)/mkv/codec_delay_opus.mkv,,$(OGG_COPY_TRIM_OPUS_END))
fate-ogg-copy-trim-opus-end: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_END),$(OGG_COPY_TRIM_FILES))

# Opus from MP4, whose last packet is shortened by the edit list.
OGG_COPY_TRIM_OPUS_MP4 = tests/data/fate/ogg-copy-trim-opus-mp4
FATE_OGG_COPY_TRIM-$(call ALLYES, MP4_MUXER MOV_DEMUXER OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-mp4
fate-ogg-copy-trim-opus-mp4: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -c copy -fflags +bitexact -f mp4 -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_MP4).mp4 && \
    $(call OGG_COPY_TRIM,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_MP4).mp4,,$(OGG_COPY_TRIM_OPUS_MP4))
fate-ogg-copy-trim-opus-mp4: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_MP4),.mp4 $(OGG_COPY_TRIM_FILES))

# A single Opus packet from MP4 carries both start skip and end discard.
OGG_COPY_TRIM_OPUS_MP4_ONE = tests/data/fate/ogg-copy-trim-opus-mp4-one
FATE_OGG_COPY_TRIM-$(call ALLYES, MP4_MUXER MOV_DEMUXER SETTS_BSF OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-mp4-one
fate-ogg-copy-trim-opus-mp4-one: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -c copy -fflags +bitexact \
           -frames:a 1 -bsf:a setts=duration=792 -f mp4 -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_MP4_ONE).mp4 && \
    $(call OGG_COPY_TRIM,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_MP4_ONE).mp4,,$(OGG_COPY_TRIM_OPUS_MP4_ONE))
fate-ogg-copy-trim-opus-mp4-one: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_MP4_ONE),.mp4 $(OGG_COPY_TRIM_FILES))

# A shifted single-packet link retains the end trim rather than the offset.
OGG_COPY_TRIM_OPUS_MP4_ONE_OFFSET = tests/data/fate/ogg-copy-trim-opus-mp4-one-offset
FATE_OGG_COPY_TRIM-$(call ALLYES, MP4_MUXER MOV_DEMUXER SETTS_BSF OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-mp4-one-offset
fate-ogg-copy-trim-opus-mp4-one-offset: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -c copy -fflags +bitexact \
           -frames:a 1 -bsf:a setts=duration=792 -f mp4 -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_MP4_ONE_OFFSET).mp4 && \
    $(call OGG_COPY_TRIM,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_MP4_ONE_OFFSET).mp4,,$(OGG_COPY_TRIM_OPUS_MP4_ONE_OFFSET),-output_ts_offset 0.5)
fate-ogg-copy-trim-opus-mp4-one-offset: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_MP4_ONE_OFFSET),.mp4 $(OGG_COPY_TRIM_FILES))

# Opus through the segment muxer: the child trailer writes the trimmed
# granule and marks the last page EOS. Compare the decoded samples as well.
OGG_COPY_TRIM_OPUS_SEGMENT = tests/data/fate/ogg-copy-trim-opus-segment
FATE_OGG_COPY_TRIM-$(call ALLYES, SEGMENT_MUXER OGG_MUXER OGG_DEMUXER FILE_PROTOCOL \
                               ARESAMPLE_FILTER PCM_S16LE_ENCODER PCM_S16LE_MUXER OPUS_DECODER) += fate-ogg-copy-trim-opus-segment
fate-ogg-copy-trim-opus-segment: libavformat/tests/ogg_pages$(EXESUF)
fate-ogg-copy-trim-opus-segment: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -c copy -fflags +bitexact \
           -avoid_negative_ts disabled -f segment -segment_time 100 -segment_format ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_SEGMENT)-%d.ogg && \
    run libavformat/tests/ogg_pages$(EXESUF) $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_SEGMENT)-0.ogg > $(OGG_COPY_TRIM_OPUS_SEGMENT).pages && \
    grep -o "granule=[0-9]* flags=..." $(OGG_COPY_TRIM_OPUS_SEGMENT).pages | tail -n 1 && \
    $(call OGG_CHAIN_COPY_DECODE,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_SEGMENT)-0.ogg,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_SEGMENT).copy.pcm) && \
    $(call OGG_CHAIN_COPY_DECODE,$(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_SEGMENT).pcm) && \
    $(call OGG_CHAIN_COPY_COMPARE,$(OGG_COPY_TRIM_OPUS_SEGMENT).pcm,$(OGG_COPY_TRIM_OPUS_SEGMENT).copy.pcm,decoded copy)
fate-ogg-copy-trim-opus-segment: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_SEGMENT),-0.ogg .pages .pcm .copy.pcm)

# Opus from CAF whose encoder priming is more than the pre-skip field can hold.
OGG_COPY_TRIM_OPUS_PRIMING = tests/data/fate/ogg-copy-trim-opus-large-priming
FATE_OGG_COPY_TRIM-$(call ALLYES, CAF_DEMUXER OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-large-priming
fate-ogg-copy-trim-opus-large-priming: CMD = $(call OGG_COPY_TRIM,$(TARGET_SAMPLES)/caf/opus-large-priming.caf,,$(OGG_COPY_TRIM_OPUS_PRIMING))
fate-ogg-copy-trim-opus-large-priming: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_PRIMING),$(OGG_COPY_TRIM_FILES))

# Opus whose start the output offset moves past its encoder priming.
OGG_COPY_TRIM_OPUS_OFFSET = tests/data/fate/ogg-copy-trim-opus-offset
FATE_OGG_COPY_TRIM-$(call ALLYES, OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-offset
fate-ogg-copy-trim-opus-offset: CMD = $(call OGG_COPY_TRIM,$(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus,,$(OGG_COPY_TRIM_OPUS_OFFSET),-output_ts_offset 0.004)
fate-ogg-copy-trim-opus-offset: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_OFFSET),$(OGG_COPY_TRIM_FILES))

# The same when the default packet layout would put everything on one page.
OGG_COPY_TRIM_OPUS_OFFSET_PRIMING = tests/data/fate/ogg-copy-trim-opus-offset-priming
FATE_OGG_COPY_TRIM-$(call ALLYES, OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-offset-priming
fate-ogg-copy-trim-opus-offset-priming: CMD = $(call OGG_COPY_TRIM,$(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus,,$(OGG_COPY_TRIM_OPUS_OFFSET_PRIMING),-output_ts_offset 0.004 -page_duration 5000000)
fate-ogg-copy-trim-opus-offset-priming: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_OFFSET_PRIMING),$(OGG_COPY_TRIM_FILES))

# A larger offset that shifts the first coded PTS past zero.
OGG_COPY_TRIM_OPUS_OFFSET_PAGE = tests/data/fate/ogg-copy-trim-opus-offset-page
FATE_OGG_COPY_TRIM-$(call ALLYES, OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-offset-page
fate-ogg-copy-trim-opus-offset-page: CMD = $(call OGG_COPY_TRIM,$(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus,,$(OGG_COPY_TRIM_OPUS_OFFSET_PAGE),-output_ts_offset 0.5 -page_duration 5000000)
fate-ogg-copy-trim-opus-offset-page: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_OFFSET_PAGE),$(OGG_COPY_TRIM_FILES))

# Opus through NUT, which starts it at zero without skip side data.
OGG_COPY_TRIM_OPUS_NUT = tests/data/fate/ogg-copy-trim-opus-nut
FATE_OGG_COPY_TRIM-$(call ALLYES, NUT_MUXER NUT_DEMUXER OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-nut
fate-ogg-copy-trim-opus-nut: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -c copy -fflags +bitexact -f nut -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_NUT).nut && \
    $(call OGG_COPY_TRIM,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_NUT).nut,,$(OGG_COPY_TRIM_OPUS_NUT))
fate-ogg-copy-trim-opus-nut: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_NUT),.nut $(OGG_COPY_TRIM_FILES))

# Opus from two Matroska files joined by the concat demuxer: the end trim of the
# first one falls inside the link. Use file: URLs so relative sample paths
# are interpreted by the target rather than relative to the concat list.
OGG_COPY_TRIM_OPUS_CONCAT = tests/data/fate/ogg-copy-trim-opus-concat
FATE_OGG_COPY_TRIM-$(call ALLYES, CONCAT_DEMUXER MATROSKA_DEMUXER OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-concat
fate-ogg-copy-trim-opus-concat: CMD = \
    echo file file:$(TARGET_SAMPLES)/mkv/codec_delay_opus.mkv > $(OGG_COPY_TRIM_OPUS_CONCAT).txt && \
    echo file file:$(TARGET_SAMPLES)/mkv/codec_delay_opus.mkv >> $(OGG_COPY_TRIM_OPUS_CONCAT).txt && \
    $(call OGG_COPY_TRIM,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_CONCAT).txt,-f concat -safe 0,$(OGG_COPY_TRIM_OPUS_CONCAT)) && \
    $(call OGG_COPY_TRIM_GAPS,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_CONCAT).ogg)
fate-ogg-copy-trim-opus-concat: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_CONCAT),.txt $(OGG_COPY_TRIM_FILES))

# Shift the first coded PTS to zero on a one-packet native encode. The
# encoder must preserve both its pre-skip and the packet's end padding.
OGG_COPY_TRIM_OPUS_END_ONLY = tests/data/fate/ogg-copy-trim-opus-end-only
FATE_OGG_COPY_TRIM-$(call ALLYES, OPUS_ENCODER OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-end-only
fate-ogg-copy-trim-opus-end-only: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -t 0.0125 -strict -2 -c:a opus \
           -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_END_ONLY).control.ogg && \
    ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -t 0.0125 -strict -2 -c:a opus \
           -avoid_negative_ts make_zero -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_END_ONLY).ogg && \
    $(call OGG_CHAIN_COPY_DECODE,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_END_ONLY).control.ogg,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_END_ONLY).pcm) && \
    $(call OGG_CHAIN_COPY_DECODE,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_END_ONLY).ogg,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_END_ONLY).copy.pcm) && \
    $(call OGG_CHAIN_COPY_COMPARE,$(OGG_COPY_TRIM_OPUS_END_ONLY).pcm,$(OGG_COPY_TRIM_OPUS_END_ONLY).copy.pcm,decoded copy)
fate-ogg-copy-trim-opus-end-only: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_END_ONLY),.control.ogg $(OGG_COPY_TRIM_FILES))

# Shorten a packet's duration without adding end discard side data. The
# original packet already carries start skip.
OGG_COPY_TRIM_OPUS_DURATION_ONLY = tests/data/fate/ogg-copy-trim-opus-duration-only
FATE_OGG_COPY_TRIM-$(call ALLYES, SETTS_BSF OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-duration-only
fate-ogg-copy-trim-opus-duration-only: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -c copy \
           -frames:a 1 -bsf:a setts=duration=792 -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_DURATION_ONLY).ogg && \
    ffmpeg -auto_conversion_filters -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -t 0.010 \
           -f s16le -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_DURATION_ONLY).pcm && \
    $(call OGG_CHAIN_COPY_DECODE,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_DURATION_ONLY).ogg,$(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_DURATION_ONLY).copy.pcm) && \
    $(call OGG_CHAIN_COPY_COMPARE,$(OGG_COPY_TRIM_OPUS_DURATION_ONLY).pcm,$(OGG_COPY_TRIM_OPUS_DURATION_ONLY).copy.pcm,decoded copy)
fate-ogg-copy-trim-opus-duration-only: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_DURATION_ONLY),$(OGG_COPY_TRIM_FILES))

# The first retained Opus packet starts after a timestamp gap, with the
# packet containing the original priming dropped.
OGG_COPY_TRIM_OPUS_GAP = tests/data/fate/ogg-copy-trim-opus-gap
FATE_OGG_COPY_TRIM-$(call ALLYES, SETTS_BSF OPUS_DECODER OGG_MUXER OGG_DEMUXER FILE_PROTOCOL) += fate-ogg-copy-trim-opus-gap
fate-ogg-copy-trim-opus-gap: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -map 0:a -c copy -frames:a 3 \
           -bsf:a "setts=ts=if(eq(N\,0)\,-1440\,PTS)" \
           -avoid_negative_ts disabled -start_preroll 0 -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_GAP).ogg && \
    probe -show_frames -show_entries frame=pts,nb_samples:frame_tags=:stream=initial_padding,start_time \
          -of compact $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_GAP).ogg
fate-ogg-copy-trim-opus-gap: CLEANFILES = $(OGG_COPY_TRIM_OPUS_GAP).ogg

# Drop the packet carrying the start skip while retaining some of the
# samples that skip covers. The second packet starts after a timestamp gap.
OGG_COPY_TRIM_OPUS_GAP_PARTIAL = tests/data/fate/ogg-copy-trim-opus-gap-partial
FATE_OGG_COPY_TRIM-$(call ALLYES, SETTS_BSF OPUS_DECODER $(OGG_COPY_TRIM_AV_DEPS)) += fate-ogg-copy-trim-opus-gap-partial
fate-ogg-copy-trim-opus-gap-partial: CMD = \
    $(call OGG_COPY_TRIM_AV,audiomatch/tones_opus_48000_stereo.opus,$(OGG_COPY_TRIM_OPUS_GAP_PARTIAL)) && \
    ffmpeg -ss 1 -i $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_GAP_PARTIAL).mkv -map 0:a -c copy \
           -start_preroll 0.08 -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_GAP_PARTIAL).cut.ogg && \
    ffmpeg -i $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_GAP_PARTIAL).cut.ogg -map 0:a -c copy -frames:a 12 \
           -bsf:a "setts=ts=if(eq(N\,0)\,-6600\,648+(N-1)*960)" \
           -avoid_negative_ts disabled -start_preroll 0 -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_GAP_PARTIAL).ogg && \
    probe -show_frames -show_entries frame=pts,nb_samples:frame_tags=:stream=initial_padding,start_time \
          -of compact $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_GAP_PARTIAL).ogg
fate-ogg-copy-trim-opus-gap-partial: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_GAP_PARTIAL),.mkv .cut.ogg .ogg)

# A concat cut between two inputs: the first packet kept carries its own
# start skip, which replaces the skip left from the dropped packets.
OGG_COPY_TRIM_OPUS_CONCAT_SKIP = tests/data/fate/ogg-copy-trim-opus-concat-skip
FATE_OGG_COPY_TRIM-$(call ALLYES, CONCAT_DEMUXER OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-concat-skip
fate-ogg-copy-trim-opus-concat-skip: CMD = \
    echo file file:$(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus > $(OGG_COPY_TRIM_OPUS_CONCAT_SKIP).txt && \
    echo duration 3 >> $(OGG_COPY_TRIM_OPUS_CONCAT_SKIP).txt && \
    echo file file:$(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus >> $(OGG_COPY_TRIM_OPUS_CONCAT_SKIP).txt && \
    ffmpeg -f concat -safe 0 -copyts -itsoffset -2.1 -i $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_CONCAT_SKIP).txt -map 0:a -c copy \
           -avoid_negative_ts disabled -start_preroll 0 -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_CONCAT_SKIP).ogg && \
    probe -read_intervals "%+\#2" -show_frames -show_entries frame=pts,nb_samples:frame_tags=:stream=initial_padding,start_time \
          -of compact $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_CONCAT_SKIP).ogg
fate-ogg-copy-trim-opus-concat-skip: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_CONCAT_SKIP),.txt .ogg)

# Pre-roll timestamps repeated before advancing: the copy matches the one
# of the same packets with advancing timestamps.
OGG_COPY_TRIM_OPUS_REPEATED = tests/data/fate/ogg-copy-trim-opus-repeated
FATE_OGG_COPY_TRIM-$(call ALLYES, SETTS_BSF OPUS_DECODER $(OGG_COPY_TRIM_DEPS)) += fate-ogg-copy-trim-opus-repeated
fate-ogg-copy-trim-opus-repeated: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -map 0:a -c copy \
           -bsf:a "setts=ts=if(lt(N\,75)\,-72000\,PTS-71688)" \
           -avoid_negative_ts disabled -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_REPEATED).ogg && \
    ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -map 0:a -c copy \
           -bsf:a "setts=ts=PTS-71688" \
           -avoid_negative_ts disabled -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_REPEATED).control.ogg && \
    probe -show_entries stream=initial_padding -of flat $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_REPEATED).ogg && \
    $(call OGG_CHAIN_COPY_COMPARE,$(OGG_COPY_TRIM_OPUS_REPEATED).control.ogg,$(OGG_COPY_TRIM_OPUS_REPEATED).ogg,copy)
fate-ogg-copy-trim-opus-repeated: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_REPEATED),.control.ogg .ogg)

# A cut 49 samples past a packet boundary, next to FLAC: the headers written
# with the input pre-skip play those 49 samples rather than skip later ones.
OGG_COPY_TRIM_OPUS_WRITTEN = tests/data/fate/ogg-copy-trim-opus-written-headers
FATE_OGG_COPY_TRIM-$(call ALLYES, FLAC_DEMUXER OPUS_DECODER $(OGG_COPY_TRIM_AV_DEPS)) += fate-ogg-copy-trim-opus-written-headers
fate-ogg-copy-trim-opus-written-headers: CMD = \
    $(call OGG_COPY_TRIM_AV,audiomatch/tones_opus_48000_stereo.opus,$(OGG_COPY_TRIM_OPUS_WRITTEN)) && \
    ffmpeg -ss 1 -i $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_WRITTEN).mkv -map 0:a -c copy \
           -start_preroll 0.08 -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_WRITTEN).cut.ogg && \
    ffmpeg -copyts -itsoffset -0.001021 -i $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_WRITTEN).cut.ogg \
           -i $(TARGET_SAMPLES)/filter/hdcd.flac -map 0:a -map 1:a -c copy -t 1 \
           -avoid_negative_ts disabled -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_WRITTEN).ogg && \
    probe -select_streams a:0 -read_intervals "%+\#1" -show_frames \
          -show_entries frame=pts,nb_samples:frame_tags=:stream=initial_padding,start_time \
          -of compact $(TARGET_PATH)/$(OGG_COPY_TRIM_OPUS_WRITTEN).ogg
fate-ogg-copy-trim-opus-written-headers: CLEANFILES = $(addprefix $(OGG_COPY_TRIM_OPUS_WRITTEN),.mkv .cut.ogg .ogg)

# FLAC shifted by less than 1 ms keeps its exact first granule.
OGG_COPY_TRIM_FLAC_OFFSET = tests/data/fate/ogg-copy-trim-flac-offset.ogg
FATE_OGG_COPY_TRIM-$(call ALLYES, FLAC_DEMUXER OGG_MUXER FILE_PROTOCOL) += fate-ogg-copy-trim-flac-offset
fate-ogg-copy-trim-flac-offset: libavformat/tests/ogg_pages$(EXESUF)
fate-ogg-copy-trim-flac-offset: CMD = \
    ffmpeg -i $(TARGET_SAMPLES)/filter/hdcd.flac -map 0:a -c copy -output_ts_offset 0.0005 -page_duration 1 \
           -frames:a 3 -fflags +bitexact -f ogg -y $(TARGET_PATH)/$(OGG_COPY_TRIM_FLAC_OFFSET) && \
    run libavformat/tests/ogg_pages$(EXESUF) $(TARGET_PATH)/$(OGG_COPY_TRIM_FLAC_OFFSET)
fate-ogg-copy-trim-flac-offset: CLEANFILES = $(OGG_COPY_TRIM_FLAC_OFFSET)

FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_OGG_COPY_TRIM-yes)

fate-ogg-copy-trim: $(FATE_OGG_COPY_TRIM-yes)

# Tests that reading and writing with codec libaom-av1 preserves HDR10+ metadata.
FATE_AV1_FFMPEG_FFPROBE-$(call ENCDEC, LIBAOM_AV1 VP9, IVF MATROSKA) += fate-libaom-hdr10-plus
fate-libaom-hdr10-plus: CMD = enc_external $(TARGET_SAMPLES)/mkv/hdr10_plus_vp9_sample.webm ivf "-map 0 -c:v libaom-av1 -cpu-used 8" "-show_frames -show_entries frame=side_data_list -codec:v libaom-av1"

# The chroma siting changes from vertical to unknown at the second sequence.
FATE_AV1_FFMPEG_FFPROBE-$(call ALLYES, IVF_DEMUXER OBU_MUXER OBU_DEMUXER AV1_PARSER AV1_DECODER \
                                       AV1_METADATA_BSF CONCAT_PROTOCOL FILE_PROTOCOL) += fate-av1-chroma-loc
fate-av1-chroma-loc: CMD = cleanfiles="$$cleanfiles $$outfile.1.obu $$outfile.2.obu"; out=$${target_exec:+$$target_path/}$$outfile; \
    ffmpeg -v error -i $(TARGET_SAMPLES)/av1/film_grain.ivf \
    -c copy -bsf:v av1_metadata=chroma_sample_position=vertical -y $$out.1.obu -c copy -y $$out.2.obu && \
    run ffprobe$(PROGSSUF)$(EXESUF) -v 0 -show_entries stream=chroma_location "concat:$$out.1.obu|$$out.2.obu"

# sRGB implies full range
FATE_AV1_FFPROBE-$(call ALLYES, OBU_DEMUXER AV1_PARSER EXTRACT_EXTRADATA_BSF FILE_PROTOCOL) += fate-av1-codec-string-rgb
fate-av1-codec-string-rgb: CMD = run ffprobe$(PROGSSUF)$(EXESUF) -v 0 -show_entries stream=mime_codec_string $(TARGET_SAMPLES)/av1/still_picture_rgb.obu

FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_AV1_FFMPEG_FFPROBE-yes)
FATE_SAMPLES_FFPROBE        += $(FATE_AV1_FFPROBE-yes)

fate-av1: $(FATE_AV1_FFMPEG_FFPROBE-yes) $(FATE_AV1_FFPROBE-yes)

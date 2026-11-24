GENERIC_TAGS_INPUT = tests/data/generic-tags.mp3

tests/data/generic-tags.ffmeta: TAG = COPY
tests/data/generic-tags.ffmeta: $(SRC_PATH)/tests/generic-tags.ffmeta | tests/data
	$(M)cp $< $@

$(GENERIC_TAGS_INPUT): TAG = GEN
$(GENERIC_TAGS_INPUT): ffmpeg$(PROGSSUF)$(EXESUF) tests/data/generic-tags.ffmeta | tests/data
	$(M)$(TARGET_EXEC) "$(TARGET_PATH)/$<" -nostdin -v error \
	    -i "$(TARGET_SAMPLES)/audiomatch/square3.mp3" \
	    -f ffmetadata -i "$(TARGET_PATH)/tests/data/generic-tags.ffmeta" \
	    -c:a copy -map_metadata 1 "$(TARGET_PATH)/$@" -y

ID3V2_TESTBIN = libavformat/tests/id3v2$(EXESUF)
GENERIC_TAGS_FIXTURE = MP3_MUXER MP3_DEMUXER FFMETADATA_DEMUXER FILE_PROTOCOL
GENERIC_TAGS_TRANSCODE = $(GENERIC_TAGS_FIXTURE) PIPE_PROTOCOL FRAMECRC_MUXER
GENERIC_TAGS_MP3_DECODER = $(if $(CONFIG_MP3FLOAT_DECODER),MP3FLOAT_DECODER,MP3_DECODER)

FATE_GENERIC_TAGS_MP3-$(call ALLYES, $(GENERIC_TAGS_FIXTURE)) += fate-generic-tags-remux-mp3
fate-generic-tags-remux-mp3: $(GENERIC_TAGS_INPUT) $(ID3V2_TESTBIN)
fate-generic-tags-remux-mp3: CMD = run_with_temp "$(FFMPEG) -nostdin -hide_banner -loglevel error -i $(TARGET_PATH)/$(GENERIC_TAGS_INPUT) -c copy -fflags +bitexact -f mp3 -y" "$(ID3V2_TESTBIN)" mp3

FATE_GENERIC_TAGS-$(call ALLYES, $(GENERIC_TAGS_TRANSCODE) FLAC_MUXER FLAC_DEMUXER FLAC_ENCODER FLAC_DECODER ARESAMPLE_FILTER $(GENERIC_TAGS_MP3_DECODER)) += fate-generic-tags-remux-vorbiscomment
fate-generic-tags-remux-vorbiscomment: $(GENERIC_TAGS_INPUT)
fate-generic-tags-remux-vorbiscomment: CMD = generic_tags mp3 $(GENERIC_TAGS_INPUT) flac flac "-t 0 -af aresample -sample_fmt s32 -strict experimental"

FATE_GENERIC_TAGS-$(call ALLYES, $(GENERIC_TAGS_TRANSCODE) ASF_MUXER ASF_DEMUXER WMAV1_ENCODER MP3FLOAT_DECODER) += fate-generic-tags-remux-asf
fate-generic-tags-remux-asf: $(GENERIC_TAGS_INPUT)
fate-generic-tags-remux-asf: CMD = generic_tags mp3 $(GENERIC_TAGS_INPUT) asf wmav1

FATE_GENERIC_TAGS-$(call ALLYES, $(GENERIC_TAGS_TRANSCODE) WAV_MUXER WAV_DEMUXER PCM_S16LE_ENCODER ARESAMPLE_FILTER $(GENERIC_TAGS_MP3_DECODER)) += fate-generic-tags-remux-riff
fate-generic-tags-remux-riff: $(GENERIC_TAGS_INPUT)
fate-generic-tags-remux-riff: CMD = generic_tags mp3 $(GENERIC_TAGS_INPUT) wav pcm_s16le "-t 0 -af aresample"

# The MP4 stream-copy reference needs an MP3 decoder to retain Skip Samples side data.
FATE_GENERIC_TAGS-$(call ALLYES, $(GENERIC_TAGS_TRANSCODE) MP4_MUXER MOV_DEMUXER MPEGAUDIO_PARSER $(GENERIC_TAGS_MP3_DECODER)) += fate-generic-tags-remux-mov
fate-generic-tags-remux-mov: $(GENERIC_TAGS_INPUT)
fate-generic-tags-remux-mov: CMD = generic_tags mp3 $(GENERIC_TAGS_INPUT) mp4 copy

FATE_SAMPLES_FFMPEG += $(FATE_GENERIC_TAGS_MP3-yes)
FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_GENERIC_TAGS-yes)
fate-generic-tags: $(if $(CONFIG_FFMPEG),$(FATE_GENERIC_TAGS_MP3-yes) $(if $(CONFIG_FFPROBE),$(FATE_GENERIC_TAGS-yes)))

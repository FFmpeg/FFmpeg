FATE_ALAC += fate-alac-16-level-0                                       \
             fate-alac-16-level-1                                       \
             fate-alac-16-level-2                                       \
             fate-alac-16-lpc-orders                                    \
             fate-alac-24-level-0                                       \
             fate-alac-24-level-1                                       \
             fate-alac-24-level-2                                       \
             fate-alac-24-lpc-orders                                    \

fate-alac-16-level-%:    OPTS = -compression_level $(@:fate-alac-16-level-%=%)
fate-alac-24-level-%:    OPTS = -compression_level $(@:fate-alac-24-level-%=%)
fate-alac-%-lpc-orders:  OPTS = -min_prediction_order 1 -max_prediction_order 30

fate-alac-16-%: REF = $(SAMPLES)/audio-reference/luckynight_2ch_44kHz_s16.wav
fate-alac-16-%: CMD = enc_dec_pcm mov wav s16le $(subst $(SAMPLES),$(TARGET_SAMPLES),$(REF)) -c alac $(OPTS)

fate-alac-24-%: REF = $(SAMPLES)/audio-reference/divertimenti_2ch_96kHz_s24.wav
fate-alac-24-%: CMD = enc_dec_pcm mov wav s24le $(subst $(SAMPLES),$(TARGET_SAMPLES),$(REF)) -c alac $(OPTS)

fate-alac-%: CMP = oneoff
fate-alac-%: FUZZ = 0

FATE_ALAC-$(call ENCDEC, ALAC, MOV, ARESAMPLE_FILTER PIPE_PROTOCOL) += $(FATE_ALAC)

FATE_SAMPLES_FFMPEG += $(FATE_ALAC-yes)
fate-alac: $(FATE_ALAC-yes)

# The step produces a coded residual of 0xffff after a zero run. Check the
# encoded bitstream as well as the decoded PCM: a round trip alone also passes
# when the encoder and decoder both clamp the Rice history incorrectly.
ALAC_RICE_DEPS = LAVFI_INDEV AEVALSRC_FILTER ATRIM_FILTER AFORMAT_FILTER \
                 ARESAMPLE_FILTER FRAMECRC_MUXER PIPE_PROTOCOL
ALAC_RICE_ENDIAN = $(if $(HAVE_BIGENDIAN),BE,LE)
FATE_ALAC_RICE-$(call ENCDEC, ALAC, MOV, $(ALAC_RICE_DEPS) PCM_S16$(ALAC_RICE_ENDIAN)_DECODER \
                                        PCM_S16LE_ENCODER) += fate-alac-rice-history-16
FATE_ALAC_RICE-$(call ENCDEC, ALAC, MOV, $(ALAC_RICE_DEPS) PCM_S32$(ALAC_RICE_ENDIAN)_DECODER \
                                        PCM_S24LE_ENCODER) += fate-alac-rice-history-24
fate-alac-rice-history-16: SAMPLE_FMT = s16p
fate-alac-rice-history-24: SAMPLE_FMT = s32p
fate-alac-rice-history-16: PCM_CODEC = pcm_s16le
fate-alac-rice-history-24: PCM_CODEC = pcm_s24le
$(FATE_ALAC_RICE-yes): CMD = transcode lavfi \
    "aevalsrc=if(lt(n\,6080)\,-0.5\,0.5)|0:s=44100,atrim=end_sample=12288,aformat=sample_fmts=$(SAMPLE_FMT)" \
    mov "-af aresample -c:a alac" "-af aresample -c:a $(PCM_CODEC)"
$(FATE_ALAC_RICE-yes): CMP = diff
FATE_FFMPEG += $(FATE_ALAC_RICE-yes)
fate-alac: $(FATE_ALAC_RICE-yes)

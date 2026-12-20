FATE_WMAPRO-$(call PCM, ASF, WMAPRO, ARESAMPLE_FILTER) += fate-wmapro-2ch
fate-wmapro-2ch: CMD = pcm -i $(TARGET_SAMPLES)/wmapro/Beethovens_9th-1_small.wma -frames 43
fate-wmapro-2ch: REF = $(SAMPLES)/wmapro/Beethovens_9th-1_small.pcm
fate-wmapro-2ch: SIZE_TOLERANCE = 8192

FATE_WMAPRO-$(call PCM, ASF, WMAPRO, ARESAMPLE_FILTER) += fate-wmapro-5.1
fate-wmapro-5.1: CMD = pcm -i $(TARGET_SAMPLES)/wmapro/latin_192_mulitchannel_cut.wma -frames 101
fate-wmapro-5.1: REF = $(SAMPLES)/wmapro/latin_192_mulitchannel_cut.pcm
fate-wmapro-5.1: SIZE_TOLERANCE = 24576

FATE_WMAPRO-$(call PCM, MOV, WMAPRO, ARESAMPLE_FILTER) += fate-wmapro-ism
fate-wmapro-ism: CMD = pcm -i $(TARGET_SAMPLES)/isom/vc1-wmapro.ism -vn
fate-wmapro-ism: REF = $(SAMPLES)/isom/vc1-wmapro.pcm
fate-wmapro-ism: SIZE_TOLERANCE = 4784

FATE_WMAPRO-$(call PCM, ASF, WMAPRO, ARESAMPLE_FILTER) += fate-wmapro-8ch
fate-wmapro-8ch: CMD = pcm -i $(TARGET_SAMPLES)/wmapro/8ch_nolfe.wma -frames 10
fate-wmapro-8ch: REF = $(SAMPLES)/wmapro/8ch_nolfe.pcm

FATE_WMAPRO-$(call PCM, ASF, WMAPRO, ARESAMPLE_FILTER) += fate-wmapro-postproc
fate-wmapro-postproc: CMD = pcm -i $(TARGET_SAMPLES)/wmapro/Classical_96_24_6_Q75_2_13_cut.wma -frames 10
fate-wmapro-postproc: REF = $(SAMPLES)/wmapro/Classical_96_24_6_Q75_2_13_cut.pcm

FATE_WMAPRO-$(call PCM, ASF, WMAPRO, ARESAMPLE_FILTER) += fate-wmapro-phantom-center
fate-wmapro-phantom-center: CMD = pcm -i $(TARGET_SAMPLES)/wmapro/phantom_center.wma -frames 10
fate-wmapro-phantom-center: REF = $(SAMPLES)/wmapro/phantom_center.pcm

$(FATE_WMAPRO-yes): CMP = oneoff

FATE_WMAPRO_FFPROBE-$(call DEMDEC, ASF, WMAPRO) += fate-wmapro-pts
fate-wmapro-pts: CMD = probeframes -of compact -show_entries frame=key_frame,pts,nb_samples $(TARGET_SAMPLES)/wmapro/Classical_96_24_6_Q75_2_13_cut.wma

# Volume of a decoded sample range.
wma-volume = ffmpeg -auto_conversion_filters $(3) -i $(1) \
    -map 0:a:0 -af atrim=start_sample=$(2),volumedetect -c:a pcm_s16le -f null - 2>&1 | \
    sed -n -e "s/.*] \(n_samples: [1-9].*\)/\1/p" -e "s/.*] \(mean_volume: .*\)/\1/p" -e "s/.*] \(max_volume: .*\)/\1/p"
WMA_VOLUME_DEPS = ATRIM_FILTER VOLUMEDETECT_FILTER ARESAMPLE_FILTER NULL_MUXER PCM_S16LE_ENCODER

FATE_WMAPRO_EOF-$(call DEMDEC, ASF, WMAPRO, $(WMA_VOLUME_DEPS)) += fate-wmapro-last-frame
fate-wmapro-last-frame: CMD = $(call wma-volume,$(TARGET_SAMPLES)/wmapro/last_frame.wma,69632)

FATE_WMAPRO_EOF-$(call DEMDEC, MATROSKA, WMAPRO, $(WMA_VOLUME_DEPS)) += fate-wmapro-end-discard
fate-wmapro-end-discard: CMD = $(call wma-volume,$(TARGET_SAMPLES)/wmapro/end_discard.mkv,49152)

FATE_SAMPLES_AVCONV += $(FATE_WMAPRO-yes) $(FATE_WMAPRO_EOF-yes)
FATE_SAMPLES_FFPROBE += $(FATE_WMAPRO_FFPROBE-yes)
fate-wmapro: $(if $(CONFIG_FFMPEG),$(FATE_WMAPRO-yes) $(FATE_WMAPRO_EOF-yes)) $(if $(CONFIG_FFPROBE),$(FATE_WMAPRO_FFPROBE-yes))

FATE_WMAVOICE-$(call PCM, ASF, WMAVOICE, ARESAMPLE_FILTER) += fate-wmavoice-7k
fate-wmavoice-7k: CMD = pcm -i $(TARGET_SAMPLES)/wmavoice/streaming_CBR-7K.wma
fate-wmavoice-7k: REF = $(SAMPLES)/wmavoice/streaming_CBR-7K_ref.pcm
fate-wmavoice-7k: CMP_TARGET = 1368.61
fate-wmavoice-7k: FUZZ = 3

FATE_WMAVOICE-$(call PCM, ASF, WMAVOICE, ARESAMPLE_FILTER) += fate-wmavoice-11k
fate-wmavoice-11k: CMD = pcm -i $(TARGET_SAMPLES)/wmavoice/streaming_CBR-11K.wma
fate-wmavoice-11k: REF = $(SAMPLES)/wmavoice/streaming_CBR-11K_ref.pcm
fate-wmavoice-11k: CMP_TARGET = 965.24
fate-wmavoice-11k: FUZZ = 3

FATE_WMAVOICE-$(call PCM, ASF, WMAVOICE, ARESAMPLE_FILTER) += fate-wmavoice-19k
fate-wmavoice-19k: CMD = pcm -i $(TARGET_SAMPLES)/wmavoice/streaming_CBR-19K.wma
fate-wmavoice-19k: REF = $(SAMPLES)/wmavoice/streaming_CBR-19K_ref.pcm
fate-wmavoice-19k: CMP_TARGET = 689.33
fate-wmavoice-19k: FUZZ = 3

$(FATE_WMAVOICE-yes): CMP = stddev

FATE_SAMPLES_AVCONV += $(FATE_WMAVOICE-yes)
fate-wmavoice: $(FATE_WMAVOICE-yes)

# Two identical 64-byte WMAv1 blocks, 8 kHz mono. The only nonzero
# coefficient is bin 13 (run 10 after three uncoded bins), where the
# exponent increases from 10 to 11. Pad each block after the end code.
FATE_FFMPEG-$(call ALLYES, PIPE_PROTOCOL WAV_DEMUXER WMAV1_DECODER $(WMA_VOLUME_DEPS)) += fate-wmav1-exponents
fate-wmav1-exponents: CMD = { printf "RIFF\252\000\000\000WAVEfmt \026\000\000\000\140\001\001\000\100\037\000\000" && \
    printf "\350\003\000\000\100\000\020\000\004\000\000\002\001\000data\200\000\000\000" && \
    printf "\337\005\000\000\163\170%058d" 0 0; } | $(call wma-volume,pipe:,0)

FATE_WMAV2-$(call PCM, ASF, WMAV2, ARESAMPLE_FILTER) += fate-wmav2-lsp
fate-wmav2-lsp: CMD = pcm -i $(TARGET_SAMPLES)/wmav2/wma2-8000-mono.wma
fate-wmav2-lsp: CMP = oneoff
fate-wmav2-lsp: REF = $(SAMPLES)/wmav2/wma2-8000-mono.pcm

FATE_SAMPLES_AVCONV += $(FATE_WMAV2-yes)
fate-wmav2: $(if $(CONFIG_FFMPEG),$(FATE_WMAV2-yes))

FATE_WMA_ENCODE-$(call ENCDEC, WMAV1, ASF, ARESAMPLE_FILTER PIPE_PROTOCOL) += fate-wmav1-encode
fate-wmav1-encode: CMD = enc_dec_pcm asf wav s16le $(subst $(SAMPLES),$(TARGET_SAMPLES),$(REF)) -c:a wmav1 -b:a 128k
fate-wmav1-encode: CMP_TARGET = 290.90
fate-wmav1-encode: SIZE_TOLERANCE = 11752

FATE_WMA_ENCODE-$(call ENCDEC, WMAV2, ASF, ARESAMPLE_FILTER PIPE_PROTOCOL) += fate-wmav2-encode
fate-wmav2-encode: CMD = enc_dec_pcm asf wav s16le $(subst $(SAMPLES),$(TARGET_SAMPLES),$(REF)) -c:a wmav2 -b:a 128k
fate-wmav2-encode: CMP_TARGET = 257.94
fate-wmav2-encode: SIZE_TOLERANCE = 11752

$(FATE_WMA_ENCODE-yes): CMP = stddev
$(FATE_WMA_ENCODE-yes): REF = $(SAMPLES)/audio-reference/luckynight_2ch_44kHz_s16.wav

FATE_SAMPLES_AVCONV += $(FATE_WMA_ENCODE-yes)
fate-wma-encode: $(FATE_WMA_ENCODE-yes)

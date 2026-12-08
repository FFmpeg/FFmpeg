FATE_TRUEHD-$(call DEMDEC, TRUEHD, TRUEHD) += fate-truehd-5.1
fate-truehd-5.1: CMD = md5pipe -f truehd -i $(TARGET_SAMPLES)/lossless-audio/truehd_5.1.raw -f s32le
fate-truehd-5.1: CMP = oneline
fate-truehd-5.1: REF = 95d8aac39dd9f0d7fb83dc7b6f88df35

FATE_TRUEHD-$(call DEMDEC, TRUEHD, TRUEHD) += fate-truehd-5.1-downmix-2.0
fate-truehd-5.1-downmix-2.0: CMD = md5pipe -f truehd -downmix FL+FR -i $(TARGET_SAMPLES)/lossless-audio/truehd_5.1.raw -f s32le
fate-truehd-5.1-downmix-2.0: CMP = oneline
fate-truehd-5.1-downmix-2.0: REF = a269aee0051d4400c9117136f08c9767

FATE_TRUEHD-$(call ALLYES, TRUEHD_DEMUXER TRUEHD_MUXER TRUEHD_CORE_BSF) += fate-truehd-core-bsf
fate-truehd-core-bsf: CMD = md5pipe -i $(TARGET_SAMPLES)/truehd/atmos.thd -c:a copy -bsf:a truehd_core -fflags +bitexact -f truehd
fate-truehd-core-bsf: CMP = oneline
fate-truehd-core-bsf: REF = 3aa5d0c7825051f3657b71fd6135183b

FATE_TRUEHD-$(call DEMDEC, TRUEHD, TRUEHD) += fate-truehd-mono1726
fate-truehd-mono1726: CMD = md5pipe -f truehd -i $(TARGET_SAMPLES)/truehd/ticket-1726-monocut.thd -f s32le
fate-truehd-mono1726: CMP = oneline
fate-truehd-mono1726: REF = 9be9551fac418440bb02101bfdb11df9

FATE_TRUEHD_FFMPEG-$(call TRANSCODE, TRUEHD, MATROSKA, LAVFI_INDEV SINE_FILTER ATRIM_FILTER ARESAMPLE_FILTER PCM_S16$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER) += fate-truehd-matroska-tail
fate-truehd-matroska-tail: CMD = transcode lavfi "sine=r=48000,atrim=end_sample=833" matroska "-af aresample -c:a truehd -strict experimental" "-af aresample -c:a pcm_s16le"

FATE_SAMPLES_FFMPEG += $(FATE_TRUEHD-yes)

FATE_TRUEHD_ENCODE-$(call ENCMUX, TRUEHD, TRUEHD, LAVFI_INDEV AEVALSRC_FILTER ATRIM_FILTER ARESAMPLE_FILTER \
                                   PCM_F64$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER FILE_PROTOCOL) += \
    fate-truehd-encode-zero-coeff fate-truehd-encode-low-precision

# Zero prediction coefficients must still use a valid coefficient shift.
fate-truehd-encode-zero-coeff: CMD = md5 -f lavfi -i "aevalsrc=if(eq(mod(n\,997)\,0)\,1000/32768\,0):c=stereo:s=48000" -af "atrim=end_sample=1280,aresample=out_sample_fmt=s16p" -c:a truehd -strict -2 -flags +bitexact -f truehd

# Preserve a nonzero tap whose analysis shift is 0 at two-bit precision.
fate-truehd-encode-low-precision: CMD = md5 \
    -f lavfi -i "aevalsrc=if(lt(mod(n\,128)\,64)\,1000/32768\,-1000/32768):c=mono:s=48000" \
    -af "atrim=end_sample=1280,aresample=out_sample_fmt=s16p" \
    -c:a truehd -strict -2 -flags +bitexact -lpc_coeff_precision 2 -f truehd

FATE_FFMPEG += $(FATE_TRUEHD_FFMPEG-yes) $(FATE_TRUEHD_ENCODE-yes)
fate-audio fate-truehd: $(FATE_TRUEHD-yes) $(FATE_TRUEHD_FFMPEG-yes) $(FATE_TRUEHD_ENCODE-yes)

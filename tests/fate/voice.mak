FATE_G722-$(call FRAMECRC, G722, ADPCM_G722) += fate-g722dec-1
fate-g722dec-1: CMD = framecrc -i $(TARGET_SAMPLES)/g722/conf-adminmenu-162.g722

FATE_G722-$(call FRAMEMD5, WAV, ADPCM_G722, WAV_MUXER ADPCM_G722_ENCODER PCM_S16LE_DECODER) += fate-g722-encode
fate-g722-encode: tests/data/asynth-16000-1.wav
fate-g722-encode: SRC = tests/data/asynth-16000-1.wav
fate-g722-encode: CMD = enc_dec_pcm wav framemd5 s16le $(SRC) -c:a g722

FATE_VOICE-$(call ENCDEC, COMFORTNOISE, NUT, WAV_DEMUXER PCM_S16LE_DECODER WAV_MUXER PCM_S16LE_ENCODER PIPE_PROTOCOL) += fate-cng-encode
fate-cng-encode: tests/data/asynth-8000-1.wav
fate-cng-encode: SRC = tests/data/asynth-8000-1.wav
fate-cng-encode: CMD = enc_dec_pcm nut wav s16le $(SRC) -c:a comfortnoise
fate-cng-encode: REF = $(SRC)
fate-cng-encode: CMP = stddev
fate-cng-encode: CMP_TARGET = 8919.49
fate-cng-encode: FUZZ = 0.1

FATE_VOICE-$(call ENCMUX, COMFORTNOISE, NUT, WAV_DEMUXER PCM_S16LE_DECODER FILE_PROTOCOL) += fate-cng-enc-md5
fate-cng-enc-md5: tests/data/asynth-8000-1.wav
fate-cng-enc-md5: CMD = md5 -i $(TARGET_PATH)/tests/data/asynth-8000-1.wav -c:a comfortnoise -fflags +bitexact -flags +bitexact -f nut
fate-cng-enc-md5: REF = $(SRC_PATH)/tests/ref/fate/cng-enc-md5

FATE_VOICE-yes += $(FATE_G722-yes)
fate-g722: $(FATE_G722-yes)

FATE_G723_1 += fate-g723_1-dec-1
fate-g723_1-dec-1: CMD = framecrc -postfilter 0 -i $(TARGET_SAMPLES)/g723_1/ineqd53.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-2
fate-g723_1-dec-2: CMD = framecrc -postfilter 0 -i $(TARGET_SAMPLES)/g723_1/overd53.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-3
fate-g723_1-dec-3: CMD = framecrc -postfilter 1 -i $(TARGET_SAMPLES)/g723_1/overd63p.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-4
fate-g723_1-dec-4: CMD = framecrc -postfilter 0 -i $(TARGET_SAMPLES)/g723_1/pathd53.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-5
fate-g723_1-dec-5: CMD = framecrc -postfilter 1 -i $(TARGET_SAMPLES)/g723_1/pathd63p.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-6
fate-g723_1-dec-6: CMD = framecrc -postfilter 1 -i $(TARGET_SAMPLES)/g723_1/tamed63p.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-7
fate-g723_1-dec-7: CMD = framecrc -postfilter 1 -i $(TARGET_SAMPLES)/g723_1/dtx63b.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-8
fate-g723_1-dec-8: CMD = framecrc -postfilter 1 -i $(TARGET_SAMPLES)/g723_1/dtx63e.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-9
fate-g723_1-dec-9: CMD = framecrc -postfilter 1 -i $(TARGET_SAMPLES)/g723_1/cng-erasures.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-10
fate-g723_1-dec-10: CMD = framecrc -postfilter 0 -i $(TARGET_SAMPLES)/g723_1/cng-erasures.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-11
fate-g723_1-dec-11: CMD = framecrc -postfilter 1 -i $(TARGET_SAMPLES)/g723_1/saturation.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-12
fate-g723_1-dec-12: CMD = framecrc -postfilter 0 -i $(TARGET_SAMPLES)/g723_1/saturation.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-13
fate-g723_1-dec-13: CMD = framecrc -postfilter 1 -i $(TARGET_SAMPLES)/g723_1/lost-start.tco -af aresample

FATE_G723_1 += fate-g723_1-dec-14
fate-g723_1-dec-14: CMD = framecrc -postfilter 0 -i $(TARGET_SAMPLES)/g723_1/lost-start.tco -af aresample

FATE_VOICE-$(call FRAMECRC, G723_1, G723_1, ARESAMPLE_FILTER) += $(FATE_G723_1)

# Ten frames of alternating full-scale S16 samples, checked against the
# ITU-T fixed-point encoder at 6.3 kbit/s.
FATE_G723_1_ENC-$(call ENCMUX, G723_1, G723_1, AEVALSRC_FILTER ARESAMPLE_FILTER FILE_PROTOCOL) += \
    fate-g723_1-enc-loud fate-g723_1-enc-nohighpass
fate-g723_1-enc-nohighpass: ENCOPTS = -highpass 0
fate-g723_1-enc-loud fate-g723_1-enc-nohighpass: CMD = md5 -filter_complex "aevalsrc=(-1)^n:s=8000:n=240:d=0.3,aresample=osf=s16" -c:a g723_1 $(ENCOPTS) -f g723_1

FATE_FFMPEG += $(FATE_G723_1_ENC-yes)
fate-g723_1: $(FATE_G723_1) $(FATE_G723_1_ENC-yes)

FATE_G726 += fate-g726-encode-2bit
fate-g726-encode-2bit: CMD = enc_dec_pcm wav framemd5 s16le $(SRC) -c:a g726 -b:a 16k

FATE_G726 += fate-g726-encode-3bit
fate-g726-encode-3bit: CMD = enc_dec_pcm wav framemd5 s16le $(SRC) -c:a g726 -b:a 24k

FATE_G726 += fate-g726-encode-4bit
fate-g726-encode-4bit: CMD = enc_dec_pcm wav framemd5 s16le $(SRC) -c:a g726 -b:a 32k

FATE_G726 += fate-g726-encode-5bit
fate-g726-encode-5bit: CMD = enc_dec_pcm wav framemd5 s16le $(SRC) -c:a g726 -b:a 40k

$(FATE_G726): tests/data/asynth-8000-1.wav
$(FATE_G726): SRC = tests/data/asynth-8000-1.wav

FATE_VOICE-$(call FRAMEMD5, WAV, ADPCM_G726, WAV_MUXER ADPCM_G726_ENCODER PCM_S16LE_DECODER) += $(FATE_G726)
fate-g726: $(FATE_G726)

FATE_G726_LOOP-$(call ENCDEC, ADPCM_G726, WAV, PCM_S16LE_DECODER PCM_S16LE_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-g726-loop
fate-g726-loop: tests/data/asynth-8000-1.wav
fate-g726-loop: CMD = transcode wav tests/data/asynth-8000-1.wav wav "-c:a g726 -b:a 32k -t 0.2" "-c:a pcm_s16le" "" "" "-stream_loop 1"

FATE_FFMPEG += $(FATE_G726_LOOP-yes)
fate-g726 fate-voice: $(FATE_G726_LOOP-yes)

FATE_G726LE += fate-g726le-encode
fate-g726le-encode: tests/data/asynth-8000-1.wav
fate-g726le-encode: CMD = transcode wav $(TARGET_PATH)/tests/data/asynth-8000-1.wav g726le "-c:a g726le -b:a 32k" "-c:a pcm_s16le" "" "" "-f g726le -code_size 4"

FATE_VOICE-$(call TRANSCODE, ADPCM_G726LE, G726LE, WAV_DEMUXER PCM_S16LE_DECODER) += $(FATE_G726LE)
fate-g726le: $(FATE_G726LE)

FATE_GSM-$(call FRAMECRC, WAV, GSM) += fate-gsm-ms
fate-gsm-ms: CMD = framecrc -i $(TARGET_SAMPLES)/gsm/ciao.wav

FATE_GSM-$(call FRAMECRC, WAV, GSM_MS) += fate-gsm-ms-msn
fate-gsm-ms-msn: CMD = framecrc -i $(TARGET_SAMPLES)/gsm/msn-8200.wav

FATE_GSM-$(call FRAMECRC, MOV, GSM) += fate-gsm-toast
fate-gsm-toast: CMD = framecrc -i $(TARGET_SAMPLES)/gsm/sample-gsm-8000.mov -t 10

FATE_VOICE-yes += $(FATE_GSM-yes)
fate-gsm: $(FATE_GSM-yes)

FATE_VOICE-$(call PCM, QCP, QCELP, ARESAMPLE_FILTER) += fate-qcelp
fate-qcelp: CMD = pcm -i $(TARGET_SAMPLES)/qcp/0036580847.QCP
fate-qcelp: CMP = oneoff
fate-qcelp: REF = $(SAMPLES)/qcp/0036580847-is733.pcm
fate-qcelp: FUZZ = 2

FATE_VOICE-$(call DEMDEC, WAV, TRUESPEECH, PCM_S16LE_ENCODER PCM_S16LE_MUXER) += fate-truespeech
fate-truespeech: CMD = md5 -i $(TARGET_SAMPLES)/truespeech/a6.wav -bitexact -f s16le

# This test reproduces a float-cast-overflow in the comfortnoise decoder
# (cngdec.c) when fed with a 24-byte all-zero G.723.1 frame.
# The bug causes positive float values to overflow to negative integer values
# during clipping, resulting in massive negative bias (RMS near 0dB).
# The fixed version clips correctly, resulting in quieter output (RMS < -3dB).
FATE_VOICE-$(call FILTERDEMDECENCMUX, ASTATS NULLSRC FORMAT GEQ, G723_1, \
                                      COMFORTNOISE WRAPPED_AVFRAME, PCM_S16LE RAWVIDEO, \
                                      NULL RAWVIDEO, LAVFI_INDEV PIPE_PROTOCOL) += fate-comfortnoise
fate-comfortnoise: CMP = grep
fate-comfortnoise: REF = RMS level dB: \(-[3-9]\|-[1-9][0-9]\)
fate-comfortnoise: CMD = ffmpeg -lavfi nullsrc=s=4x4,format=yuv420p,geq=lum=0:cb=0:cr=0 -vframes 1 -f rawvideo - | \
    ffmpeg -f g723_1 -codec:a comfortnoise -i pipe: -af astats -c:a pcm_s16le -f null -

FATE_SAMPLES_FFMPEG += $(FATE_VOICE-yes)
fate-voice: $(FATE_VOICE-yes)

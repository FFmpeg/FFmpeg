APE_VERSIONS = 380 388 389b1 391b1 392b2 394b1

define FATE_APE_SUITE
FATE_APE += fate-lossless-monkeysaudio-$(1)-normal
fate-lossless-monkeysaudio-$(1)-normal: CMD = crc -auto_conversion_filters -i $(TARGET_SAMPLES)/lossless-audio/luckynight-mac$(1)-c2000.ape -af atrim=end_sample=73728
fate-lossless-monkeysaudio-$(1)-normal: REF = CRC=0x5d08c17e
fate-lossless-monkeysaudio-$(1)-normal: CMP = oneline
FATE_APE += fate-lossless-monkeysaudio-$(1)-extrahigh
fate-lossless-monkeysaudio-$(1)-extrahigh: CMD = crc -auto_conversion_filters -i $(TARGET_SAMPLES)/lossless-audio/luckynight-mac$(1)-c4000.ape -af atrim=end_sample=73728
fate-lossless-monkeysaudio-$(1)-extrahigh: REF = CRC=0x5d08c17e
fate-lossless-monkeysaudio-$(1)-extrahigh: CMP = oneline
endef

$(foreach N,$(APE_VERSIONS),$(eval $(call FATE_APE_SUITE,$(N))))

FATE_APE += fate-lossless-monkeysaudio-399
fate-lossless-monkeysaudio-399: CMD = md5 -i $(TARGET_SAMPLES)/lossless-audio/luckynight-partial.ape -f s16le -af aresample

FATE_APE += fate-lossless-monkeysaudio-legacy
fate-lossless-monkeysaudio-legacy: CMD = md5 -i $(TARGET_SAMPLES)/lossless-audio/NoLegacy-cut.ape -f s32le -af aresample

fate-lossless-monkeysaudio-399-max-samples: CMD = md5 -max_samples 1000 -i $(TARGET_SAMPLES)/lossless-audio/luckynight-partial.ape -f s16le -af atrim=end_sample=73728,aresample

fate-lossless-monkeysaudio-legacy-max-samples: CMD = md5 -max_samples 2 -i $(TARGET_SAMPLES)/lossless-audio/NoLegacy-cut.ape -f s32le -af atrim=end_sample=13824,aresample

fate-lossless-monkeysaudio-24bit: CMD = md5 -i $(TARGET_SAMPLES)/lossless-audio/sine-24bit-mac1326-c5000.ape -f s32le -af aresample

fate-lossless-monkeysaudio-24bit-max-samples: CMD = md5 -max_samples all -i $(TARGET_SAMPLES)/lossless-audio/sine-24bit-mac1326-c5000.ape -f s32le -af aresample
fate-lossless-monkeysaudio-24bit-max-samples: REF = $(SRC_PATH)/tests/ref/fate/lossless-monkeysaudio-24bit

fate-lossless-monkeysaudio-24bit-mono: CMD = md5 -i $(TARGET_SAMPLES)/lossless-audio/sine-24bit-mono-mac1326-c5000.ape -f s32le -af aresample

fate-lossless-monkeysaudio-24bit-interim-mono: CMD = md5 -xerror -err_detect crccheck+explode -max_samples 7 -i $(TARGET_SAMPLES)/lossless-audio/24bit-interim-mono-fast.ape -f s32le -af aresample

fate-lossless-monkeysaudio-24bit-interim-mono-continuation: CMD = md5 -xerror -err_detect crccheck+explode -i $(TARGET_SAMPLES)/lossless-audio/24bit-interim-mono-continuation.ape -f s32le -af aresample

fate-lossless-monkeysaudio-24bit-interim: CMD = md5 -i $(TARGET_SAMPLES)/lossless-audio/24bit-interim-stereo.ape -f s32le -af aresample

fate-lossless-monkeysaudio-24bit-interim-max-samples-7: CMD = md5 -xerror -err_detect crccheck+explode -max_samples 7 -i $(TARGET_SAMPLES)/lossless-audio/24bit-interim-stereo.ape -f s32le -af aresample
fate-lossless-monkeysaudio-24bit-interim-max-samples-7: REF = $(SRC_PATH)/tests/ref/fate/lossless-monkeysaudio-24bit-interim

fate-lossless-monkeysaudio-24bit-interim-max-samples-1000: CMD = md5 -xerror -err_detect crccheck+explode -max_samples 1000 -i $(TARGET_SAMPLES)/lossless-audio/24bit-interim-stereo.ape -f s32le -af aresample
fate-lossless-monkeysaudio-24bit-interim-max-samples-1000: REF = $(SRC_PATH)/tests/ref/fate/lossless-monkeysaudio-24bit-interim

fate-lossless-monkeysaudio-24bit-damaged: CMD = md5 -bsf:a noise=amount=165838 -i $(TARGET_SAMPLES)/lossless-audio/sine-24bit-mac1326-c5000.ape -f s32le -af aresample

fate-lossless-monkeysaudio-24bit-interim-damaged-crc: CMD = md5 -stream_loop 1 -bsf:a "noise=amount=764815*n" -i $(TARGET_SAMPLES)/lossless-audio/24bit-interim-stereo.ape -f s32le -af aresample

fate-lossless-monkeysaudio-24bit-interim-concat: CMD = printf "ffconcat version 1.0\nfile \047file:%s\047\nfile \047file:%s\047\n" "$(TARGET_SAMPLES)/lossless-audio/24bit-interim-stereo.ape" "$(TARGET_SAMPLES)/lossless-audio/sine-24bit-mac1326-c5000.ape" | md5pipe -protocol_whitelist file,pipe -f concat -safe 0 -i pipe: -f s32le -af aresample

fate-lossless-monkeysaudio-24bit-damaged-after-interim: CMD = printf "ffconcat version 1.0\nfile \047file:%s\047\nfile \047file:%s\047\n" "$(TARGET_SAMPLES)/lossless-audio/24bit-interim-stereo.ape" "$(TARGET_SAMPLES)/lossless-audio/24bit-interim-stereo.ape" | md5pipe -bsf:a "noise=amount=764815*n" -protocol_whitelist file,pipe -f concat -safe 0 -i pipe: -f s32le -af aresample
fate-lossless-monkeysaudio-24bit-damaged-after-interim: REF = $(SRC_PATH)/tests/ref/fate/lossless-monkeysaudio-24bit-interim-damaged-crc

fate-lossless-monkeysaudio-24bit-damaged-mode-switch: CMD = printf "ffconcat version 1.0\nfile \047file:%s\047\nfile \047file:%s\047\n" "$(TARGET_SAMPLES)/lossless-audio/24bit-interim-stereo.ape" "$(TARGET_SAMPLES)/lossless-audio/sine-24bit-mac1326-c5000.ape" | md5pipe -bsf:a "noise=amount=765174*n" -protocol_whitelist file,pipe -f concat -safe 0 -i pipe: -f s32le -af aresample
fate-lossless-monkeysaudio-24bit-damaged-mode-switch: REF = $(SRC_PATH)/tests/ref/fate/lossless-monkeysaudio-24bit-interim-concat

fate-lossless-monkeysaudio-24bit-interim-mono-twice-max-samples-7: CMD = printf "ffconcat version 1.0\nfile \047file:%s\047\nfile \047file:%s\047\n" "$(TARGET_SAMPLES)/lossless-audio/24bit-interim-mono-fast.ape" "$(TARGET_SAMPLES)/lossless-audio/24bit-interim-mono-fast.ape" | md5pipe -xerror -err_detect crccheck+explode -max_samples 7 -protocol_whitelist file,pipe -f concat -safe 0 -i pipe: -f s32le -af aresample
fate-lossless-monkeysaudio-24bit-interim-stereo-twice-max-samples-1024: CMD = printf "ffconcat version 1.0\nfile \047file:%s\047\nfile \047file:%s\047\n" "$(TARGET_SAMPLES)/lossless-audio/24bit-interim-stereo.ape" "$(TARGET_SAMPLES)/lossless-audio/24bit-interim-stereo.ape" | md5pipe -xerror -err_detect crccheck+explode -max_samples 1024 -protocol_whitelist file,pipe -f concat -safe 0 -i pipe: -f s32le -af aresample

fate-lossless-monkeysaudio-24bit-mono-damaged-crc-after-interim: CMD = printf "ffconcat version 1.0\nfile \047file:%s\047\nfile \047file:%s\047\n" "$(TARGET_SAMPLES)/lossless-audio/24bit-interim-mono-fast.ape" "$(TARGET_SAMPLES)/lossless-audio/24bit-interim-mono-fast.ape" | md5pipe -bsf:a "noise=amount=26556*n" -protocol_whitelist file,pipe -f concat -safe 0 -i pipe: -f s32le -af aresample

fate-lossless-monkeysaudio-24bit-damaged-out-of-range-after-match: CMD = printf "ffconcat version 1.0\nfile \047file:%s\047\nfile \047file:%s\047\n" "$(TARGET_SAMPLES)/lossless-audio/24bit-interim-stereo.ape" "$(TARGET_SAMPLES)/lossless-audio/sine-24bit-mac1326-c5000.ape" | md5pipe -bsf:a "noise=amount=1397978*n" -protocol_whitelist file,pipe -f concat -safe 0 -i pipe: -f s32le -af aresample

FATE_APE := $(if $(call CRC, APE, APE, ARESAMPLE_FILTER), $(FATE_APE))
FATE_APE += $(if $(call FILTERDEMDECENCMUX, ARESAMPLE ATRIM, APE, APE, PCM_S16LE, PCM_S16LE), fate-lossless-monkeysaudio-399-max-samples)
FATE_APE += $(if $(call FILTERDEMDECENCMUX, ARESAMPLE ATRIM, APE, APE, PCM_S32LE, PCM_S32LE), fate-lossless-monkeysaudio-legacy-max-samples)
FATE_APE += $(if $(call FILTERDEMDECENCMUX, ARESAMPLE, APE, APE, PCM_S32LE, PCM_S32LE), fate-lossless-monkeysaudio-24bit \
                                                                                   fate-lossless-monkeysaudio-24bit-max-samples \
                                                                                   fate-lossless-monkeysaudio-24bit-mono \
                                                                                   fate-lossless-monkeysaudio-24bit-interim-mono \
                                                                                   fate-lossless-monkeysaudio-24bit-interim-mono-continuation \
                                                                                   fate-lossless-monkeysaudio-24bit-interim \
                                                                                   fate-lossless-monkeysaudio-24bit-interim-max-samples-7 \
                                                                                   fate-lossless-monkeysaudio-24bit-interim-max-samples-1000)
FATE_APE += $(if $(call FILTERDEMDECENCMUX, ARESAMPLE, APE, APE, PCM_S32LE, PCM_S32LE, NOISE_BSF), fate-lossless-monkeysaudio-24bit-damaged fate-lossless-monkeysaudio-24bit-interim-damaged-crc)
FATE_APE += $(if $(call FILTERDEMDECENCMUX, ARESAMPLE, APE CONCAT, APE, PCM_S32LE, PCM_S32LE, MD5_PROTOCOL PIPE_PROTOCOL), fate-lossless-monkeysaudio-24bit-interim-concat fate-lossless-monkeysaudio-24bit-interim-mono-twice-max-samples-7 fate-lossless-monkeysaudio-24bit-interim-stereo-twice-max-samples-1024)
FATE_APE += $(if $(call FILTERDEMDECENCMUX, ARESAMPLE, APE CONCAT, APE, PCM_S32LE, PCM_S32LE, MD5_PROTOCOL PIPE_PROTOCOL NOISE_BSF), fate-lossless-monkeysaudio-24bit-damaged-after-interim fate-lossless-monkeysaudio-24bit-damaged-mode-switch fate-lossless-monkeysaudio-24bit-mono-damaged-crc-after-interim fate-lossless-monkeysaudio-24bit-damaged-out-of-range-after-match)
FATE_SAMPLES_FFMPEG += $(FATE_APE)
fate-lossless-monkeysaudio: $(FATE_APE)

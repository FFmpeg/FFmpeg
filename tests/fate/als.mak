ALS_SUITE = 00 01 02 03 04 05

define FATE_ALS_SUITE
FATE_ALS += fate-mpeg4-als-conformance-$(1)
fate-mpeg4-als-conformance-$(1): CMD = crc -i $(TARGET_SAMPLES)/lossless-audio/als_$(1)_2ch48k16b.mp4
endef

$(foreach N,$(ALS_SUITE),$(eval $(call FATE_ALS_SUITE,$(N))))

FATE_ALS += fate-mpeg4-als-conformance-09

fate-mpeg4-als-conformance-09: CMD = crc -i $(TARGET_SAMPLES)/lossless-audio/als_09_512ch2k16b.mp4

FATE_ALS := $(if $(call CRC, MOV, ALS), $(FATE_ALS))

FATE_ALS += $(if $(call CRC, MOV, ALS, PCM_F32LE_ENCODER), fate-mpeg4-als-conformance-07)
fate-mpeg4-als-conformance-07: CMD = crc -xerror -err_detect crccheck+explode -i $(TARGET_SAMPLES)/lossless-audio/als_07_2ch192k32bF.mp4 -c:a pcm_f32le

FATE_SAMPLES_AVCONV-yes += $(FATE_ALS)
fate-als: $(FATE_ALS)

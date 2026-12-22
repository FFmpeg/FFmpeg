# One frame per case. Equal checksums are the same picture made in different ways,
# the first one is drawn without v360 where possible.
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT CONCAT SETPTS V360, FILE_PROTOCOL) += $(addprefix fate-filter-v360-, output input layout pad-in pad-out rotate)
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT CROP CONCAT SETPTS V360, FILE_PROTOCOL) += $(addprefix fate-filter-v360-, dfov same same-middle edge pad-barrelsplit interp)
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ CROP CONCAT SETPTS V360, FILE_PROTOCOL) += fate-filter-v360-offset
FATE_V360-$(call FILTERFRAMECRC, COLOR FORMAT SPLIT PAD CONCAT SETPTS V360, FILE_PROTOCOL) += fate-filter-v360-size
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT SENDCMD V360, FILE_PROTOCOL) += fate-filter-v360-commands
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT CROP HFLIP VFLIP CONCAT SETPTS V360, FILE_PROTOCOL) += fate-filter-v360-flip
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT TRANSPOSE CONCAT SETPTS V360, FILE_PROTOCOL) += $(addprefix fate-filter-v360-, transpose transpose-sar)
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT LUT HSTACK VSTACK CONCAT SETPTS V360, FILE_PROTOCOL) += fate-filter-v360-stereo-sbs-tb
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT HSTACK VSTACK CONCAT SETPTS SCALE V360, FILE_PROTOCOL) += fate-filter-v360-stereo-tb-sbs-10bit
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ COLOR ALPHAEXTRACT CONCAT SETPTS SCALE V360, FILE_PROTOCOL) += fate-filter-v360-alpha-mask
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT CROP CONCAT SETPTS SCALE V360, FILE_PROTOCOL) += fate-filter-v360-interp-gray16le
FATE_V360-$(call FILTERFRAMECRC, COLOR FORMAT HSTACK V360, FILE_PROTOCOL) += $(addprefix fate-filter-v360-, in-trans-tb out-trans-sbs)
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ CROP CONCAT SETPTS SCALE V360, FILE_PROTOCOL) += fate-filter-v360-clip
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT CROP TRANSPOSE CONCAT SETPTS V360, FILE_PROTOCOL) += $(addprefix fate-filter-v360-, in-trans out-trans-fov)

$(FATE_V360-yes): fate-filter-%: tests/data/filtergraphs/%
$(FATE_V360-yes): CMD = framecrc -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/$(@:fate-filter-%=%)

FATE_FILTER-yes += $(FATE_V360-yes)

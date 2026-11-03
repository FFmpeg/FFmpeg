FATE_LIBSWSCALE += fate-sws-pixdesc-query
fate-sws-pixdesc-query: libswscale/tests/pixdesc_query$(EXESUF)
fate-sws-pixdesc-query: CMD = run libswscale/tests/pixdesc_query$(EXESUF)

FATE_LIBSWSCALE += fate-sws-floatimg-cmp
fate-sws-floatimg-cmp: libswscale/tests/floatimg_cmp$(EXESUF)
fate-sws-floatimg-cmp: CMD = run libswscale/tests/floatimg_cmp$(EXESUF)

# Odd width tails of the unscaled yuv2rgb C converters. These output formats
# have no SIMD version, so the output is the same on all architectures.
FATE_SWS_YUV2RGB_ODD = fate-sws-yuv2rgb-odd-yuv420p-rgb4    \
                       fate-sws-yuv2rgb-odd-yuv420p-bgr48le
FATE_LIBSWSCALE-$(call ALLYES, TESTSRC2_FILTER CROP_FILTER SCALE_FILTER FORMAT_FILTER RAWVIDEO_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL FFMPEG) += $(FATE_SWS_YUV2RGB_ODD)
$(FATE_SWS_YUV2RGB_ODD): ffmpeg$(PROGSSUF)$(EXESUF)
$(FATE_SWS_YUV2RGB_ODD): SRC_FMT = $(word 5,$(subst -, ,$(@)))
$(FATE_SWS_YUV2RGB_ODD): DST_FMT = $(word 6,$(subst -, ,$(@)))
$(FATE_SWS_YUV2RGB_ODD): CMD = framecrc -lavfi testsrc2=s=40x8:r=1,format=$(SRC_FMT),crop=39:8:0:0:exact=1,scale,format=$(DST_FMT) -frames:v 1
fate-sws-yuv2rgb-odd: $(FATE_SWS_YUV2RGB_ODD)

FATE_LIBSWSCALE += $(FATE_LIBSWSCALE-yes)
FATE-$(CONFIG_SWSCALE) += $(FATE_LIBSWSCALE)
fate-libswscale: $(FATE_LIBSWSCALE)

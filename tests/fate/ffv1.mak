FATE_FFV1_FLOAT32-$(call TRANSCODE, FFV1, NUT, LAVFI_INDEV WRAPPED_AVFRAME_DECODER COLOR_FILTER FORMAT_FILTER GEQ_FILTER SCALE_FILTER) += \
    fate-ffv1-golomb-float32-26bit fate-ffv1-golomb-float32-1bit
FATE_FFV1_FLOAT32-$(call TRANSCODE, FFV1, NUT, LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC_FILTER FORMAT_FILTER SCALE_FILTER) += \
    fate-ffv1-float32-slices

fate-ffv1-golomb-float32-26bit: CMD = transcode lavfi "color=black:s=352x288:r=1:d=8,format=gbrpf32,geq=r=X+Y*W:g=X+Y*W:b=X+W*if(lt(Y\,2*(25+N+floor(N/2)+2*floor(N/7))-4)\,if(mod(Y\,2)\,290-(25+N+floor(N/2)+2*floor(N/7))+(Y-1)/2\,290-2*(25+N+floor(N/2)+2*floor(N/7))+Y/2)\,if(eq(Y\,2*(25+N+floor(N/2)+2*floor(N/7))-4)\,19\,if(lt(Y\,2*(25+N+floor(N/2)+2*floor(N/7))+16)\,Y-2*(25+N+floor(N/2)+2*floor(N/7))+3\,if(lt(Y\,286)\,Y-2*(25+N+floor(N/2)+2*floor(N/7))+4\,Y-(25+N+floor(N/2)+2*floor(N/7))+2))))" nut \
    "-c:v ffv1 -strict experimental -coder 0 -remap_mode 1 -slices 1 -g 1" "-pix_fmt gbrpf32le -vf scale"

# Planes with 2 distinct values are coded with 1 bit residuals while the
# Golomb-Rice parameter k starts at 2.
fate-ffv1-golomb-float32-1bit: CMD = transcode lavfi "color=black:s=64x48:r=1:d=1,format=gbrpf32,geq=r=1+mod(floor(X*Y/7)\,2):g=1+mod(floor(X*Y/7)\,2):b=1+mod(floor(X*Y/7)\,2)" nut \
    "-c:v ffv1 -strict experimental -coder 0 -remap_mode 1" "-pix_fmt gbrpf32le -vf scale"

# Default slice layout of a 32bit float frame larger than 360x288
fate-ffv1-float32-slices: CMD = transcode lavfi "testsrc=size=704x576:r=1:d=1,format=gbrpf32" nut \
    "-c:v ffv1 -strict experimental" "-pix_fmt gbrpf32le -vf scale"


# Version 4 round trips, in three parts: what the software and the Vulkan
# coders support, what the software coders only support, what the Vulkan
# encoder only supports. A test fails when the decoded Frames differ from the
# source Frames (enc_dec_lossless); there is no reference file.
# fate-ffv1-v4-<pixel format>[-<encoder options>]: software encoder, software
# decoder. fate-ffv1-vulkan-v4-<pixel format>[-<encoder options>]: software
# encoder then Vulkan decoder, then Vulkan encoder then software decoder;
# these need a Vulkan device: they are run by fate-hw, or directly with
# make fate-ffv1-vulkan.
# Source: 2 Frames of 128x96 of testsrc2 in 4 Slices, the second one an inter
# Frame of the software encoder (and of the Vulkan encoder with -g 2), with an
# alpha of 128 so that an alpha forced to opaque is detected; for the half
# floats, which testsrc2 cannot produce, two EXR samples of fate-suite: a color
# picture, and the one with every 16-bit pattern (NaN, infinities and denormals
# included).
# The pixel formats are named without their endianness (yuv420p10): the
# encoders take the native formats only.
FFV1_V4_SRC = testsrc2=s=128x96:r=1:d=2:alpha=128
FFV1_V4_EXR = image2 $(TARGET_SAMPLES)/exr/rgb_scanline_half_piz_color.exr
FFV1_V4_EXR_ALLVALUES = image2 $(TARGET_SAMPLES)/exr/rgb_scanline_zip_half_float_0x0_to_0xFFFF.exr
FFV1_V4_ENC = -c:v ffv1 -level 4 -strict experimental -slices 4
FFV1_VULKAN_V4_ENC = -init_hw_device vulkan=vk -filter_hw_device vk -vf hwupload -c:v ffv1_vulkan -level 4 -strict experimental -slices 4
# The lavfi source gives wrapped_avframe video; framemd5 writes to pipe:
FFV1_V4_DEPS = LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER FORMAT_FILTER FRAMEMD5_MUXER RAWVIDEO_ENCODER PIPE_PROTOCOL
FFV1_V4_SAMPLES_DEPS = EXR_DECODER IMAGE2_DEMUXER FRAMEMD5_MUXER RAWVIDEO_ENCODER PIPE_PROTOCOL
# The conversions need scale: of the source to the floats and to rgba64, which
# testsrc2 does not produce (the alpha of rgba64 would be opaque), of the packed
# RGB Frames compared as planar or as bgr24, and of the downloaded Vulkan Frames
# of 10-bit RGB and 16-bit RGBA, which are packed
FFV1_V4_DEPS_gbrpf32 = SCALE_FILTER
FFV1_V4_DEPS_bgr0 = SCALE_FILTER
FFV1_V4_DEPS_rgb48 = SCALE_FILTER
FFV1_V4_DEPS_rgba64 = SCALE_FILTER
FFV1_V4_VKDL_DEPS_gbrp10 = SCALE_FILTER
FFV1_V4_VKDL_DEPS_gbrap16 = SCALE_FILTER
# Each direction of the Vulkan tests needs its coders and its transfer filter:
# software encoder then Vulkan decoder (VKDEC), Vulkan encoder then software
# decoder (VKENC)
FFV1_VULKAN_V4_VKDEC_DEPS = FFMPEG FFV1_ENCODER FFV1_VULKAN_HWACCEL HWDOWNLOAD_FILTER
FFV1_VULKAN_V4_VKENC_DEPS = FFMPEG FFV1_VULKAN_ENCODER HWUPLOAD_FILTER
# The tests of the half floats are in the samples lists: they need fate-suite
FFV1_V4_LIST_gbrpf16 = _SAMPLES
# testsrc2 draws no big endian format: on big endian, the integer formats of
# more than 8 bits are drawn in little endian then converted to the native one
# by scale, which their tests depend on (they would be drawn as yuv420p and
# converted, with an opaque alpha; the half floats come from EXR)
FFV1_V4_BE_FROM_LE = $(if $(HAVE_BIGENDIAN),$(filter %9 %10 %12 %14 %16 rgb48,$(filter-out gbrpf16,$(1))))
FFV1_V4_PIX_DEPS = $(FFV1_V4_DEPS_$(1)) $(if $(call FFV1_V4_BE_FROM_LE,$(1)),SCALE_FILTER)
FFV1_V4_SRC_FROM_LE = format=$(PIX)le,scale,format=$(PIX)

# A test is made of its pixel format PIX, its software encoder SWENC, its
# Vulkan encoder VKENC and, by default from PIX, its source SRC, the output of
# the software decoder DECOUT and the download of the Vulkan Frames VKDL. The
# Vulkan Frames stay on the device, so that a fallback to the software decoder
# fails, then are downloaded.
fate-ffv1-v4-% fate-ffv1-vulkan-v4-%: SRC = lavfi $(FFV1_V4_SRC),$(if $(call FFV1_V4_BE_FROM_LE,$(PIX)),$(FFV1_V4_SRC_FROM_LE),format=$(PIX))
fate-ffv1-v4-% fate-ffv1-vulkan-v4-%: DECOUT = -pix_fmt $(PIX)
fate-ffv1-vulkan-v4-%: VKDL = -vf hwdownload,format=$(PIX)
fate-ffv1-v4-%:        CMD = enc_dec_lossless $(SRC) "$(SWENC)" "$(DECOUT)"
fate-ffv1-vulkan-v4-%: CMD = enc_dec_lossless $(SRC) "$(SWENC)" "$(DECOUT)" "$(VKENC)" "-hwaccel_output_format vulkan" "$(VKDL)"
fate-ffv1-v4-% fate-ffv1-vulkan-v4-%: CMP = null
fate-ffv1-vulkan-v4-%: HWACCEL = vulkan

# $(1): pixel format, $(2): test name suffix, with its leading -, $(3): encoder
# options, $(4): the list of the tests, from FFV1_V4_LIST_<pixel format>. The
# dependencies are the ones of the list, of the pixel format and, for the
# Vulkan decoder, of the download of the pixel format
define FATE_FFV1_V4_SW
FATE_FFV1_V4$(4)-$(call ENCDEC, FFV1, NUT, $(FFV1_V4$(4)_DEPS) $(call FFV1_V4_PIX_DEPS,$(1))) += fate-ffv1-v4-$(1)$(2)
fate-ffv1-v4-$(1)$(2): PIX = $(1)
fate-ffv1-v4-$(1)$(2): SWENC = $(FFV1_V4_ENC) $(3)
endef
# Both directions
define FATE_FFV1_V4_HW
FATE_FFV1_V4$(4)_VULKAN-$(call ENCDEC, FFV1 FFV1, NUT, $(FFV1_V4$(4)_DEPS) $(call FFV1_V4_PIX_DEPS,$(1)) $(FFV1_V4_VKDL_DEPS_$(1)) $(FFV1_VULKAN_V4_VKDEC_DEPS) $(FFV1_VULKAN_V4_VKENC_DEPS)) += fate-ffv1-vulkan-v4-$(1)$(2)
fate-ffv1-vulkan-v4-$(1)$(2): PIX = $(1)
fate-ffv1-vulkan-v4-$(1)$(2): SWENC = $(FFV1_V4_ENC) $(3)
fate-ffv1-vulkan-v4-$(1)$(2): VKENC = $(FFV1_VULKAN_V4_ENC) $(3)
endef
# Vulkan decoder only: no Vulkan encoding
define FATE_FFV1_V4_HW_DEC
FATE_FFV1_V4$(4)_VULKAN-$(call ENCDEC, FFV1 FFV1, NUT, $(FFV1_V4$(4)_DEPS) $(call FFV1_V4_PIX_DEPS,$(1)) $(FFV1_V4_VKDL_DEPS_$(1)) $(FFV1_VULKAN_V4_VKDEC_DEPS)) += fate-ffv1-vulkan-v4-$(1)$(2)
fate-ffv1-vulkan-v4-$(1)$(2): PIX = $(1)
fate-ffv1-vulkan-v4-$(1)$(2): SWENC = $(FFV1_V4_ENC) $(3)
fate-ffv1-vulkan-v4-$(1)$(2): VKENC =
endef
# Vulkan encoder only: no software encoding
define FATE_FFV1_V4_HW_ENC
FATE_FFV1_V4$(4)_VULKAN-$(call ENCDEC, FFV1_VULKAN FFV1, NUT, $(FFV1_V4$(4)_DEPS) $(call FFV1_V4_PIX_DEPS,$(1)) $(FFV1_VULKAN_V4_VKENC_DEPS)) += fate-ffv1-vulkan-v4-$(1)$(2)
fate-ffv1-vulkan-v4-$(1)$(2): PIX = $(1)
fate-ffv1-vulkan-v4-$(1)$(2): SWENC =
fate-ffv1-vulkan-v4-$(1)$(2): VKENC = $(FFV1_VULKAN_V4_ENC) $(3)
endef
# $(1): pixel formats, $(2): test name suffix, $(3): encoder options
FFV1_V4_SW     = $(foreach F,$(1),$(eval $(call FATE_FFV1_V4_SW,$(F),$(2),$(3),$(FFV1_V4_LIST_$(F)))))
FFV1_V4_SW_HW  = $(foreach F,$(1),$(eval $(call FATE_FFV1_V4_SW,$(F),$(2),$(3),$(FFV1_V4_LIST_$(F))))$(eval $(call FATE_FFV1_V4_HW,$(F),$(2),$(3),$(FFV1_V4_LIST_$(F)))))
FFV1_V4_SW_HW_DEC = $(foreach F,$(1),$(eval $(call FATE_FFV1_V4_SW,$(F),$(2),$(3),$(FFV1_V4_LIST_$(F))))$(eval $(call FATE_FFV1_V4_HW_DEC,$(F),$(2),$(3),$(FFV1_V4_LIST_$(F)))))
FFV1_V4_HW_ENC = $(foreach F,$(1),$(eval $(call FATE_FFV1_V4_HW_ENC,$(F),$(2),$(3),$(FFV1_V4_LIST_$(F)))))

# 1. The software and Vulkan coders
# bgra is argb on big endian, and bgr0 is 0rgb: Vulkan has no upload of them,
# their Vulkan tests are on little endian only
FFV1_V4_LE_VULKAN_PIX_FMTS = $(if $(HAVE_BIGENDIAN),,bgr0 bgra)
FFV1_V4_SW_HW_PIX_FMTS = yuv420p yuva420p yuva422p yuv444p yuva444p yuv422p $(FFV1_V4_LE_VULKAN_PIX_FMTS) \
    yuv420p16 yuv422p16 yuv444p16 yuv420p10 yuv422p10 yuv444p10 \
    yuv420p12 yuv422p12 yuv444p12 yuva444p16 yuva422p16 yuva420p16 \
    yuva444p12 yuva422p12 yuva444p10 yuva422p10 yuva420p10 gray16 gray8 \
    gbrp10 gbrp12 gbrp14 gbrap14 gbrap10 gbrap12 gray10 gray12 gray14 \
    gbrp16 gbrap16 rgba64 gbrpf32 gbrpf16
FFV1_V4_OPT_PIX_FMTS = gray10 gbrp12 gbrap16 gbrpf32 gbrpf16
$(call FFV1_V4_SW_HW,$(FFV1_V4_SW_HW_PIX_FMTS),,)
$(call FFV1_V4_SW,$(if $(HAVE_BIGENDIAN),bgr0 bgra),,)
$(call FFV1_V4_SW_HW,$(FFV1_V4_OPT_PIX_FMTS),-range-def,-coder range_def)
$(call FFV1_V4_SW_HW,$(FFV1_V4_OPT_PIX_FMTS),-context1,-coder range_tab -context 1)
$(call FFV1_V4_SW_HW,gbrpf32 gbrpf16,-remap-dualrle,-remap_mode dualrle)
# testsrc2 does not produce rgba64: converted from the planar one, drawn in
# little endian, else the alpha is the opaque one of the yuv420p chosen in its
# place
fate-ffv1-v4-rgba64 fate-ffv1-vulkan-v4-rgba64: SRC = lavfi $(FFV1_V4_SRC),format=gbrap16le,scale,format=rgba64
# Packed 16-bit RGB is decoded as planar: the Frames are compared as planar
fate-ffv1-v4-rgb48  fate-ffv1-vulkan-v4-rgb48:  DECOUT = -vf scale,format=gbrp16
fate-ffv1-v4-rgba64 fate-ffv1-vulkan-v4-rgba64: DECOUT = -vf scale,format=gbrap16
fate-ffv1-vulkan-v4-rgb48:  VKDL = -vf hwdownload,format=gbrp16
fate-ffv1-vulkan-v4-rgba64: VKDL = -vf hwdownload,format=rgba64,scale,format=gbrap16
# The Vulkan format of rgb48 is optional, and no device tested supports it: no
# upload of rgb48, Vulkan decoding of the software encoding only
$(call FFV1_V4_SW_HW_DEC,rgb48,,)
# bgra is argb on big endian: rgb32 is the name of the native one
fate-ffv1-v4-bgra fate-ffv1-vulkan-v4-bgra: PIX = rgb32
# bgr0 is 0rgb on big endian, and the native one has no name
fate-ffv1-v4-bgr0 fate-ffv1-vulkan-v4-bgr0: PIX = $(if $(HAVE_BIGENDIAN),0rgb,bgr0)
# The padding byte of bgr0 is undefined: the Frames are compared as bgr24
fate-ffv1-v4-bgr0 fate-ffv1-vulkan-v4-bgr0: DECOUT = -vf scale,format=bgr24
fate-ffv1-vulkan-v4-bgr0: VKDL = -vf hwdownload,format=rgb0,scale,format=bgr24
# The Vulkan Frames of 10-bit RGB and of 16-bit RGBA are packed: converted back after the download
fate-ffv1-vulkan-v4-gbrp10: VKDL = -vf hwdownload,format=x2bgr10,scale,format=gbrp10
fate-ffv1-vulkan-v4-gbrap16 fate-ffv1-vulkan-v4-gbrap16-%: VKDL = -vf hwdownload,format=rgba64,scale,format=gbrap16
# The half floats come from the EXR sample
fate-ffv1-v4-gbrpf16 fate-ffv1-vulkan-v4-gbrpf16 fate-ffv1-v4-gbrpf16-% fate-ffv1-vulkan-v4-gbrpf16-%: SRC = $(FFV1_V4_EXR)

# 2. The software coders only
FFV1_V4_SW_PIX_FMTS = yuv440p yuv440p10 yuv440p12 yuv411p yuv410p yuv444p9 yuv422p9 yuv420p9 \
    yuva444p9 yuva422p9 yuva420p9 gbrp9 ya8 gray9 \
    yuv420p14 yuv422p14 yuv444p14
$(call FFV1_V4_SW,$(FFV1_V4_SW_PIX_FMTS),,)
$(call FFV1_V4_SW,gbrpf32,-remap-optimizer0,-remap_optimizer 0)
# The picture with every 16-bit float pattern
$(call FFV1_V4_SW,gbrpf16,-allvalues,)
fate-ffv1-v4-gbrpf16-allvalues: SRC = $(FFV1_V4_EXR_ALLVALUES)

# 3. The Vulkan encoder only
$(call FFV1_V4_HW_ENC,gray10 gbrp12 gbrap16 gbrpf16,-golomb,-coder rice)
$(call FFV1_V4_HW_ENC,gray10 gbrp12 gbrap16,-pcm,-force_pcm 1)
$(call FFV1_V4_HW_ENC,gbrp12 gbrap16,-rct-search0,-rct_search 0)
# Inter Frames of the Vulkan encoder (it defaults to intra only)
$(call FFV1_V4_HW_ENC,yuv420p $(filter bgra,$(FFV1_V4_LE_VULKAN_PIX_FMTS)) gbrp10 gbrap16,-g2,-g 2)

FATE_FFMPEG += $(FATE_FFV1_V4-yes)
FATE_SAMPLES_FFMPEG += $(FATE_FFV1_V4_SAMPLES-yes)
# The tests of the samples lists run only with SAMPLES (fate-suite)
fate-ffv1-v4: $(FATE_FFV1_V4-yes)
ifdef SAMPLES
fate-ffv1-v4: $(FATE_FFV1_V4_SAMPLES-yes)
FATE_FFV1_V4_VULKAN-yes += $(FATE_FFV1_V4_SAMPLES_VULKAN-yes)
endif
FATE_FFV1_VULKAN-yes += $(FATE_FFV1_V4_VULKAN-yes)
FATE_HW-yes += $(FATE_FFV1_VULKAN-yes)
$(FATE_FFV1_VULKAN-yes): $(FFMPEG)
fate-ffv1-vulkan: $(FATE_FFV1_VULKAN-yes)
fate-ffv1-vulkan-v4: $(FATE_FFV1_V4_VULKAN-yes)

FATE_FFMPEG += $(FATE_FFV1_FLOAT32-yes)
fate-ffv1: $(FATE_FFV1_FLOAT32-yes) fate-ffv1-v4

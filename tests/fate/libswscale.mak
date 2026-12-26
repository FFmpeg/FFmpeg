FATE_LIBSWSCALE += fate-sws-range-convert
fate-sws-range-convert: libswscale/tests/range_convert$(EXESUF)
fate-sws-range-convert: CMD = run libswscale/tests/range_convert$(EXESUF)

FATE_LIBSWSCALE += fate-sws-unscaled-threaded
fate-sws-unscaled-threaded: libswscale/tests/unscaled_threaded$(EXESUF)
fate-sws-unscaled-threaded: CMD = run libswscale/tests/unscaled_threaded$(EXESUF)

FATE_LIBSWSCALE += fate-sws-pixdesc-query
fate-sws-pixdesc-query: libswscale/tests/pixdesc_query$(EXESUF)
fate-sws-pixdesc-query: CMD = run libswscale/tests/pixdesc_query$(EXESUF)

FATE_LIBSWSCALE += fate-sws-floatimg-cmp
fate-sws-floatimg-cmp: libswscale/tests/floatimg_cmp$(EXESUF)
fate-sws-floatimg-cmp: CMD = run libswscale/tests/floatimg_cmp$(EXESUF)

FATE_LIBSWSCALE += fate-sws-rgb2rgb-bounds
fate-sws-rgb2rgb-bounds: libswscale/tests/colorspace$(EXESUF)
fate-sws-rgb2rgb-bounds: CMD = run libswscale/tests/colorspace$(EXESUF)
fate-sws-rgb2rgb-bounds: CMP = null

SWS_SLICE_TEST-$(call DEMDEC, MATROSKA, VP9) += fate-sws-slice-yuv422-12bit-rgb48
fate-sws-slice-yuv422-12bit-rgb48: CMD = run tools/scale_slice_test$(EXESUF) $(TARGET_SAMPLES)/vp9-test-vectors/vp93-2-20-12bit-yuv422.webm 150 100 rgb48

SWS_SLICE_TEST-$(call DEMDEC, IMAGE_BMP_PIPE, BMP) += fate-sws-slice-bgr0-nv12
fate-sws-slice-bgr0-nv12: CMD = run tools/scale_slice_test$(EXESUF) $(TARGET_SAMPLES)/bmp/test32bf.bmp 32 64 nv12

fate-sws-slice: $(SWS_SLICE_TEST-yes)
$(SWS_SLICE_TEST-yes): tools/scale_slice_test$(EXESUF)
$(SWS_SLICE_TEST-yes): REF = /dev/null
FATE_LIBSWSCALE_SAMPLES += $(SWS_SLICE_TEST-yes)

FATE_LIBSWSCALE_FFMPEG-$(call FRAMECRC, RAWVIDEO, RAWVIDEO, SCALE_FILTER) += fate-sws-yuv-colorspace \
                                                                             fate-sws-yuv-range
fate-sws-yuv-colorspace: tests/data/vsynth1.yuv
fate-sws-yuv-colorspace: CMD = framecrc \
  -f rawvideo -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth1.yuv \
  -frames 1 \
  -vf scale=in_color_matrix=bt709:in_range=limited:out_color_matrix=bt601:out_range=full:flags=+accurate_rnd+bitexact

fate-sws-yuv-range: tests/data/vsynth1.yuv
fate-sws-yuv-range: CMD = framecrc \
  -f rawvideo -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth1.yuv \
  -frames 1 \
  -vf scale=in_color_matrix=bt601:in_range=limited:out_color_matrix=bt601:out_range=full:flags=+accurate_rnd+bitexact

# Partial bytes in the one-tap and bilinear two-tap monochrome ED paths.
FATE_LIBSWSCALE_FFMPEG-$(call FILTERFRAMECRC, COLOR SCALE FORMAT) += fate-sws-monob-ed-tail \
                                                                 fate-sws-monow-ed-tail \
                                                                 fate-sws-monob-ed-tail-bilinear \
                                                                 fate-sws-monow-ed-tail-bilinear
fate-sws-monob-ed-tail: CMD = framecrc -lavfi color=white:s=100x8:r=1,scale=flags=bilinear+bitexact:sws_dither=ed,format=monob -frames:v 1
fate-sws-monow-ed-tail: CMD = framecrc -lavfi color=black:s=100x8:r=1,scale=flags=bilinear+bitexact:sws_dither=ed,format=monow -frames:v 1
fate-sws-monob-ed-tail-bilinear: CMD = framecrc -lavfi color=white:s=102x8:r=1,scale=102:16:flags=bilinear+bitexact:sws_dither=ed,format=monob -frames:v 1
fate-sws-monow-ed-tail-bilinear: CMD = framecrc -lavfi color=black:s=102x8:r=1,scale=102:16:flags=bilinear+bitexact:sws_dither=ed,format=monow -frames:v 1

# Odd width tails of the unscaled yuv2rgb C converters. These output formats
# have no SIMD version, so the output is the same on all architectures.
FATE_SWS_YUV2RGB_ODD = fate-sws-yuv2rgb-odd-yuv420p-rgb4    \
                       fate-sws-yuv2rgb-odd-yuv422p-rgb4    \
                       fate-sws-yuv2rgb-odd-yuv420p-bgr48le \
                       fate-sws-yuv2rgb-odd-yuv422p-rgb48le
FATE_LIBSWSCALE_FFMPEG-$(call FILTERFRAMECRC, TESTSRC2 CROP SCALE FORMAT) += $(FATE_SWS_YUV2RGB_ODD)
$(FATE_SWS_YUV2RGB_ODD): SRC_FMT = $(word 5,$(subst -, ,$(@)))
$(FATE_SWS_YUV2RGB_ODD): DST_FMT = $(word 6,$(subst -, ,$(@)))
$(FATE_SWS_YUV2RGB_ODD): CMD = framecrc -lavfi testsrc2=s=40x8:r=1,format=$(SRC_FMT),crop=39:8:0:0:exact=1,scale,format=$(DST_FMT) -frames:v 1
fate-sws-yuv2rgb-odd: $(FATE_SWS_YUV2RGB_ODD)

# Alternate 32-bit RGB (ABGR/ARGB) to 15/16-bit RGB unscaled conversions.
FATE_SWS_ALT32_TO_RGB16 = fate-sws-alt32-abgr-rgb565le \
                          fate-sws-alt32-abgr-bgr565le \
                          fate-sws-alt32-abgr-rgb555le \
                          fate-sws-alt32-abgr-bgr555le \
                          fate-sws-alt32-argb-rgb565le \
                          fate-sws-alt32-argb-bgr565le \
                          fate-sws-alt32-argb-rgb555le \
                          fate-sws-alt32-argb-bgr555le
FATE_LIBSWSCALE_FFMPEG-$(call FILTERFRAMECRC, RGBTESTSRC SCALE FORMAT) += $(FATE_SWS_ALT32_TO_RGB16)
$(FATE_SWS_ALT32_TO_RGB16): SRC_FMT = $(word 4,$(subst -, ,$(@)))
$(FATE_SWS_ALT32_TO_RGB16): DST_FMT = $(word 5,$(subst -, ,$(@)))
$(FATE_SWS_ALT32_TO_RGB16): CMD = framecrc -lavfi rgbtestsrc=s=16x4:r=1,format=$(SRC_FMT),scale=flags=neighbor+bitexact,format=$(DST_FMT) -frames:v 1
fate-sws-alt32-to-rgb16: $(FATE_SWS_ALT32_TO_RGB16)

SWS_UNSTABLE_BACKENDS-yes                            += c memcpy
ifeq ($(ARCH_X86_64),yes)
SWS_UNSTABLE_BACKENDS-$(HAVE_X86ASM)                 += x86
endif
ifeq ($(ARCH_AARCH64),yes)
SWS_UNSTABLE_BACKENDS-$(HAVE_NEON)                   += aarch64
endif
SWS_UNSTABLE_BACKENDS-$(CONFIG_SWSCALE_VULKAN)       += spirv

# Set -hw default for Vulkan tests.
fate-sws-unscaled-spirv fate-sws-unstable-spirv: SWS_HW = -hw default

# Legacy swscale fails this self-check; test each available ops backend.
FATE_SWS_UNSCALED := $(SWS_UNSTABLE_BACKENDS-yes:%=fate-sws-unscaled-%)
$(FATE_SWS_UNSCALED): libswscale/tests/swscale$(EXESUF)
$(FATE_SWS_UNSCALED): CMD = run libswscale/tests/swscale$(EXESUF) -v 16 $(SWS_HW) -scaler none -backends $(@:fate-sws-unscaled-%=%)
$(FATE_SWS_UNSCALED): REF = /dev/null
fate-sws-unscaled: $(FATE_SWS_UNSCALED)

# Run only 2% of swscale tests to keep the run time short, and only check for failure
FATE_SWS_UNSTABLE := $(SWS_UNSTABLE_BACKENDS-yes:%=fate-sws-unstable-%)
$(FATE_SWS_UNSTABLE): libswscale/tests/swscale$(EXESUF)
$(FATE_SWS_UNSTABLE): CMD = run libswscale/tests/swscale$(EXESUF) -v 16 $(SWS_HW) -backends $(@:fate-sws-unstable-%=%) -p 0.02
$(FATE_SWS_UNSTABLE): REF = /dev/null
fate-sws-unstable: $(FATE_SWS_UNSTABLE)

# Also test unpadded and vertically flipped (negative stride) buffers
SWS_CPU_BACKENDS := $(filter-out spirv,$(SWS_UNSTABLE_BACKENDS-yes))
FATE_SWS_UNPADDED := $(SWS_CPU_BACKENDS:%=fate-sws-unpadded-%)
$(FATE_SWS_UNPADDED): libswscale/tests/swscale$(EXESUF)
$(FATE_SWS_UNPADDED): CMD = run libswscale/tests/swscale$(EXESUF) -v 16 -backends $(@:fate-sws-unpadded-%=%) -align_src 1 -align_dst 1 $(SWS_PROB) $(SWS_SCALER)
$(FATE_SWS_UNPADDED): REF = /dev/null
fate-sws-unpadded: $(FATE_SWS_UNPADDED)

FATE_SWS_FLIPPED := $(SWS_CPU_BACKENDS:%=fate-sws-flipped-%)
$(FATE_SWS_FLIPPED): libswscale/tests/swscale$(EXESUF)
$(FATE_SWS_FLIPPED): CMD = run libswscale/tests/swscale$(EXESUF) -v 16 -backends $(@:fate-sws-flipped-%=%) -align_src -1 -align_dst -1 $(SWS_PROB) $(SWS_SCALER)
$(FATE_SWS_FLIPPED): REF = /dev/null
fate-sws-flipped: $(FATE_SWS_FLIPPED)

# Run only 1% of the tests
$(FATE_SWS_UNPADDED) $(FATE_SWS_FLIPPED): SWS_PROB = -p 0.01

# The memcpy backend only supports unscaled conversions, so test all of
# those instead
fate-sws-unpadded-memcpy fate-sws-flipped-memcpy: SWS_PROB =
fate-sws-unpadded-memcpy fate-sws-flipped-memcpy: SWS_SCALER = -scaler none

# Count the unscaled conversions supported by each SIMD instruction set,
# without running them.
SWS_CPUFLAGS_SSE4      := sse4.1
SWS_CPUFLAGS_AVX2      := $(SWS_CPUFLAGS_SSE4)+avx2+fma3
SWS_CPUFLAGS_AVX512    := $(SWS_CPUFLAGS_AVX2)+avx512
SWS_CPUFLAGS_AVX512ICL := $(SWS_CPUFLAGS_AVX512)+avx512icl
SWS_CPUFLAGS_NEON      := neon

FATE_SWS_COVERAGE-yes                        += fate-sws-coverage-memcpy
ifeq ($(ARCH_X86_64),yes)
FATE_SWS_COVERAGE-$(HAVE_SSE4_EXTERNAL)      += fate-sws-coverage-x86-sse4
ifeq ($(HAVE_FMA3_EXTERNAL),yes)
FATE_SWS_COVERAGE-$(HAVE_AVX2_EXTERNAL)      += fate-sws-coverage-x86-avx2
FATE_SWS_COVERAGE-$(HAVE_AVX512_EXTERNAL)    += fate-sws-coverage-x86-avx512
FATE_SWS_COVERAGE-$(HAVE_AVX512ICL_EXTERNAL) += fate-sws-coverage-x86-avx512icl
endif
endif
ifeq ($(ARCH_AARCH64),yes)
FATE_SWS_COVERAGE-$(HAVE_NEON)               += fate-sws-coverage-aarch64-neon
endif

fate-sws-coverage-x86-sse4:      SWS_COVERAGE = -backends +x86     -cpuflags $(SWS_CPUFLAGS_SSE4)
fate-sws-coverage-x86-avx2:      SWS_COVERAGE = -backends +x86     -cpuflags $(SWS_CPUFLAGS_AVX2)
fate-sws-coverage-x86-avx512:    SWS_COVERAGE = -backends +x86     -cpuflags $(SWS_CPUFLAGS_AVX512)
fate-sws-coverage-x86-avx512icl: SWS_COVERAGE = -backends +x86     -cpuflags $(SWS_CPUFLAGS_AVX512ICL)
fate-sws-coverage-aarch64-neon:  SWS_COVERAGE = -backends +aarch64 -cpuflags $(SWS_CPUFLAGS_NEON)

$(FATE_SWS_COVERAGE-yes): libswscale/tests/swscale$(EXESUF)
$(FATE_SWS_COVERAGE-yes): CMD = run libswscale/tests/swscale$(EXESUF) -v 16 -coverage 1 -scaler none -backends memcpy $(SWS_COVERAGE)
fate-sws-coverage: $(FATE_SWS_COVERAGE-yes)

FATE_LIBSWSCALE += $(FATE_SWS_UNSCALED) $(FATE_SWS_UNSTABLE) $(FATE_SWS_UNPADDED) $(FATE_SWS_FLIPPED) $(FATE_SWS_COVERAGE-yes)

ifneq ($(HAVE_BIGENDIAN),yes)

# Disable on big endian because big endian platforms generate different op
# lists for le vs be formats; this breaks the checksum otherwise
FATE_LIBSWSCALE += fate-sws-ops-list
fate-sws-ops-list: libswscale/tests/sws_ops$(EXESUF)
fate-sws-ops-list: CMD = run libswscale/tests/sws_ops$(EXESUF) | do_md5sum | cut -d" " -f1

FATE_SWS_UOPS_MACROS = fate-sws-uops-macros-c                          \
                       fate-sws-uops-macros-x86                        \
                       fate-sws-uops-macros-x86-nasm                   \

ifeq ($(HAVE_INT128),yes)
# Disable by default without int128 because it is too slow (several minutes)
FATE_LIBSWSCALE += $(FATE_SWS_UOPS_MACROS)
endif

# Set EXHAUSTIVE=1 to enumerate every combination of options (very slow)
SWS_UOPS_MACROS_FLAGS = $(if $(filter-out 0,$(EXHAUSTIVE)),-exhaustive)

# Disable on bigendian because it would result in a different iteration order
# (and thus output) due to sorting by memcmp() on the parameters struct.
fate-sws-uops-macros-c: libswscale/uops_macros_gen$(EXESUF)
fate-sws-uops-macros-c: REF = $(SRC_PATH)/libswscale/uops_macros.h
fate-sws-uops-macros-c: CMD = run libswscale/uops_macros_gen$(EXESUF) $(SWS_UOPS_MACROS_FLAGS)

fate-sws-uops-macros-x86: libswscale/uops_macros_gen$(EXESUF)
fate-sws-uops-macros-x86: REF = $(SRC_PATH)/libswscale/x86/uops_macros.h
fate-sws-uops-macros-x86: CMD = run libswscale/uops_macros_gen$(EXESUF) -backend x86 $(SWS_UOPS_MACROS_FLAGS) \
                                -nasm $(TARGET_PATH)/tests/data/fate/sws-uops-macros-x86.asm

# Generated together with fate-sws-uops-macros-x86, since enumeration is slow
fate-sws-uops-macros-x86-nasm: fate-sws-uops-macros-x86
fate-sws-uops-macros-x86-nasm: REF = $(SRC_PATH)/libswscale/x86/uops_macros.asm
fate-sws-uops-macros-x86-nasm: CMD = cat tests/data/fate/sws-uops-macros-x86.asm

fate-sws-uops-macros: $(FATE_SWS_UOPS_MACROS)

endif

FATE_LIBSWSCALE += fate-sws-rational64
fate-sws-rational64: libswscale/tests/rational64$(EXESUF)
fate-sws-rational64: CMD = run libswscale/tests/rational64$(EXESUF)
fate-sws-rational64: CMP = null

# Disable by default without int128 because it is too slow (several minutes)
FATE_LIBSWSCALE-$(HAVE_INT128) += fate-sws-uops-entries-aarch64
fate-sws-uops-entries-aarch64: libswscale/tests/sws_uops_aarch64$(EXESUF)
fate-sws-uops-entries-aarch64: REF = $(SRC_PATH)/libswscale/aarch64/uops_entries.c
fate-sws-uops-entries-aarch64: CMD = run libswscale/tests/sws_uops_aarch64$(EXESUF)

FATE_LIBSWSCALE += $(FATE_LIBSWSCALE-yes)
FATE_LIBSWSCALE_SAMPLES += $(FATE_LIBSWSCALE_SAMPLES-yes)
FATE-$(CONFIG_SWSCALE) += $(FATE_LIBSWSCALE)
FATE_FFMPEG += $(FATE_LIBSWSCALE_FFMPEG-yes)
FATE_EXTERN-$(CONFIG_SWSCALE) += $(FATE_LIBSWSCALE_SAMPLES)
fate-libswscale: $(FATE_LIBSWSCALE) $(FATE_LIBSWSCALE_SAMPLES) $(FATE_LIBSWSCALE_FFMPEG-yes)
